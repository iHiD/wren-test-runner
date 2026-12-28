// The Worlds line tracer. wren_vm.c includes this file and calls
// worldsOnInstruction before every instruction it runs.
//
// For each line of main.wren that starts, it sends "@line_started<TAB>line",
// and before the next line starts it sends "@variable_changed<TAB>line<TAB>name<TAB>value"
// for each variable that the line changed. Events go to stderr after the
// character U+001E, like the interop layer's calls, so bin/run-program.sh
// passes both to the calls pipe in the order they happened.

#include <limits.h>
#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WORLDS_MAX_DEPTH 512
#define WORLDS_MAX_FIBERS 16
#define WORLDS_VALUE_SIZE 1024

// The compiler calls these two to keep each local's name, slot and the
// bytecode range where it is in scope, which Wren would otherwise throw away.
void worldsRecordLocal(FnDebug* debug, const char* name, int length, int slot, int start)
{
  if (debug->numLocals == debug->capacityLocals)
  {
    debug->capacityLocals = debug->capacityLocals ? debug->capacityLocals * 2 : 8;
    debug->locals = realloc(debug->locals, sizeof(*debug->locals) * debug->capacityLocals);
  }
  char* copy = NULL;
  if (name != NULL)
  {
    copy = malloc(length + 1);
    memcpy(copy, name, length);
    copy[length] = '\0';
  }
  debug->locals[debug->numLocals++] = (struct WorldsLocal){ copy, slot, start, INT_MAX };
}

void worldsEndLocal(FnDebug* debug, int slot, int end)
{
  for (int i = debug->numLocals - 1; i >= 0; i--)
  {
    if (debug->locals[i].slot == slot && debug->locals[i].end == INT_MAX)
    {
      debug->locals[i].end = end;
      return;
    }
  }
}

// Text with the pipe's escapes, cut short if it gets too long.
typedef struct { char text[WORLDS_VALUE_SIZE]; int length; } WorldsText;

static void worldsAppend(WorldsText* out, const char* s, int length)
{
  for (int i = 0; i < length && out->length < WORLDS_VALUE_SIZE - 8; i++)
  {
    char c = s[i];
    if (c == '\t') { out->text[out->length++] = '\\'; c = 't'; }
    else if (c == '\n') { out->text[out->length++] = '\\'; c = 'n'; }
    else if (c == '\r') { out->text[out->length++] = '\\'; c = 'r'; }
    else if (c == '\\') { out->text[out->length++] = '\\'; }
    out->text[out->length++] = c;
  }
  out->text[out->length] = '\0';
}

static void worldsAppendString(WorldsText* out, const char* s)
{
  worldsAppend(out, s, (int)strlen(s));
}

static void worldsAppendNum(WorldsText* out, double d)
{
  char num[32];
  if (isnan(d)) strcpy(num, "nan");
  else if (isinf(d)) strcpy(num, d > 0 ? "infinity" : "-infinity");
  else snprintf(num, sizeof num, "%.14g", d);
  worldsAppendString(out, num);
}

// Formats a value as Wren's toString would, with strings in quotes. It runs
// in C, because Wren can't run Wren code from inside the interpreter loop.
static void worldsFormat(WorldsText* out, Value v, int depth)
{
  if (IS_NUM(v)) worldsAppendNum(out, AS_NUM(v));
  else if (IS_NULL(v)) worldsAppendString(out, "null");
  else if (IS_BOOL(v)) worldsAppendString(out, AS_BOOL(v) ? "true" : "false");
  else if (IS_STRING(v))
  {
    worldsAppendString(out, "\"");
    worldsAppend(out, AS_STRING(v)->value, AS_STRING(v)->length);
    worldsAppendString(out, "\"");
  }
  else if (IS_LIST(v))
  {
    ObjList* list = AS_LIST(v);
    if (depth > 3) { worldsAppendString(out, "[...]"); return; }
    worldsAppendString(out, "[");
    for (int i = 0; i < list->elements.count; i++)
    {
      if (i > 0) worldsAppendString(out, ", ");
      worldsFormat(out, list->elements.data[i], depth + 1);
    }
    worldsAppendString(out, "]");
  }
  else if (IS_MAP(v))
  {
    ObjMap* map = AS_MAP(v);
    if (depth > 3) { worldsAppendString(out, "{...}"); return; }
    worldsAppendString(out, "{");
    bool first = true;
    for (uint32_t i = 0; i < map->capacity; i++)
    {
      if (IS_UNDEFINED(map->entries[i].key)) continue;
      if (!first) worldsAppendString(out, ", ");
      first = false;
      worldsFormat(out, map->entries[i].key, depth + 1);
      worldsAppendString(out, ": ");
      worldsFormat(out, map->entries[i].value, depth + 1);
    }
    worldsAppendString(out, "}");
  }
  else if (IS_RANGE(v))
  {
    ObjRange* range = AS_RANGE(v);
    worldsAppendNum(out, range->from);
    worldsAppendString(out, range->isInclusive ? ".." : "...");
    worldsAppendNum(out, range->to);
  }
  else if (IS_CLASS(v)) worldsAppendString(out, AS_CLASS(v)->name->value);
  else if (IS_CLOSURE(v)) worldsAppendString(out, "<fn>");
  else if (IS_OBJ(v))
  {
    worldsAppendString(out, "instance of ");
    worldsAppendString(out, AS_OBJ(v)->classObj->name->value);
  }
}

// One call of a function in main.wren that is running.
typedef struct
{
  int numFrames;  // the fiber's frame count while this function runs
  int line;       // the last line announced with @line_started, or 0
  int rawLine;    // the line of the last instruction run, skipped lines included
  char** seen;    // the last value sent for each of the function's locals
  int numSeen;
} WorldsFrame;

typedef struct
{
  ObjFiber* fiber;
  int depth;
  WorldsFrame frames[WORLDS_MAX_DEPTH];
} WorldsFiber;

static ObjModule* worldsMain = NULL;
static FILE* worldsOut = NULL;
static WorldsFiber worldsFibers[WORLDS_MAX_FIBERS];
static int worldsNumFibers = 0;
static WorldsFiber* worldsLastFiber = NULL;
static char** worldsModuleSeen = NULL;
static int worldsNumModuleSeen = 0;
static long worldsLines = 0;
static long worldsLimit = 10000;
static bool worldsStopped = false;

// Lines that hold only braces, brackets, parentheses or `else`, and `import`
// lines. Wren gives a class's method-binding code the line of the method's
// closing `}`, and a block's closing `}` pops its locals, so these lines would
// show as steps that the student didn't write.
static bool* worldsSkippedLines = NULL;
// Lines that hold a `}`, where a jump is the jump over an `else` or a loop's
// jump back to its start.
static bool* worldsBraceLines = NULL;
static int worldsNumLines = 0;

static bool worldsIsWordChar(char c)
{
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_';
}

static bool worldsSkipsLine(const char* s, int length)
{
  int i = 0;
  while (i < length && (s[i] == ' ' || s[i] == '\t' || s[i] == '\r')) i++;
  if (length - i > 6 && memcmp(s + i, "import", 6) == 0 && !worldsIsWordChar(s[i + 6])) return true;
  for (; i < length; i++)
  {
    char c = s[i];
    if (c == '/' && i + 1 < length && s[i + 1] == '/') return true;
    if (c == ' ' || c == '\t' || c == '\r' || c == '{' || c == '}' ||
        c == '(' || c == ')' || c == '[' || c == ']') continue;
    if (length - i >= 4 && memcmp(s + i, "else", 4) == 0 &&
        (length - i == 4 || !worldsIsWordChar(s[i + 4])))
    {
      i += 3;
      continue;
    }
    return false;
  }
  return true;
}

static void worldsFindSkippedLines(const char* path)
{
  FILE* file = fopen(path, "rb");
  if (file == NULL) return;
  fseek(file, 0, SEEK_END);
  long size = ftell(file);
  rewind(file);
  char* source = malloc(size + 1);
  size = (long)fread(source, 1, size, file);
  fclose(file);
  source[size] = '\0';

  int lines = 2;
  for (long i = 0; i < size; i++) if (source[i] == '\n') lines++;
  worldsSkippedLines = calloc(lines, sizeof(bool));
  worldsBraceLines = calloc(lines, sizeof(bool));
  worldsNumLines = lines;
  int line = 1;
  long start = 0;
  for (long i = 0; i <= size; i++)
  {
    if (i == size || source[i] == '\n')
    {
      worldsSkippedLines[line] = worldsSkipsLine(source + start, (int)(i - start));
      worldsBraceLines[line++] = memchr(source + start, '}', i - start) != NULL;
      start = i + 1;
    }
  }
  free(source);
}

static bool worldsIsSkipped(int line, Code op)
{
  if (line <= 0 || line >= worldsNumLines) return false;
  if (worldsSkippedLines[line]) return true;
  return (op == CODE_JUMP || op == CODE_LOOP) && worldsBraceLines[line];
}

static void worldsReport(int line, const char* name, Value v, char** seen)
{
  WorldsText text = { .length = 0 };
  text.text[0] = '\0';
  worldsFormat(&text, v, 0);
  if (*seen != NULL && strcmp(*seen, text.text) == 0) return;
  free(*seen);
  *seen = strdup(text.text);
  fprintf(worldsOut, "\x1e@variable_changed\t%d\t%s\t%s\n", line, name, text.text);
}

// Sends the locals in scope at [offset] whose value has changed since they were last sent.
static void worldsDiffLocals(ObjFn* fn, Value* stackStart, int offset, WorldsFrame* frame, int line)
{
  for (int i = 0; i < fn->debug->numLocals && i < frame->numSeen; i++)
  {
    struct WorldsLocal* local = &fn->debug->locals[i];
    if (local->name == NULL || strchr(local->name, ' ') || strcmp(local->name, "this") == 0) continue;
    if (offset < local->start || offset > local->end) continue;
    worldsReport(line, local->name, stackStart[local->slot], &frame->seen[i]);
  }
}

// Sends main.wren's top-level variables that have changed. Classes are left out.
static void worldsDiffModule(int line)
{
  ObjModule* module = worldsMain;
  if (worldsNumModuleSeen < module->variables.count)
  {
    worldsModuleSeen = realloc(worldsModuleSeen, sizeof(char*) * module->variables.count);
    for (int i = worldsNumModuleSeen; i < module->variables.count; i++) worldsModuleSeen[i] = NULL;
    worldsNumModuleSeen = module->variables.count;
  }
  for (int i = 0; i < module->variables.count; i++)
  {
    Value v = module->variables.data[i];
    if (IS_CLASS(v)) continue;
    if (IS_NULL(v) && worldsModuleSeen[i] == NULL) continue;
    worldsReport(line, module->variableNames.data[i]->value, v, &worldsModuleSeen[i]);
  }
}

static WorldsFiber* worldsFiberFor(ObjFiber* fiber)
{
  if (worldsLastFiber != NULL && worldsLastFiber->fiber == fiber) return worldsLastFiber;
  for (int i = 0; i < worldsNumFibers; i++)
  {
    if (worldsFibers[i].fiber == fiber) return worldsLastFiber = &worldsFibers[i];
  }
  if (worldsNumFibers == WORLDS_MAX_FIBERS) return NULL;
  worldsLastFiber = &worldsFibers[worldsNumFibers++];
  worldsLastFiber->fiber = fiber;
  worldsLastFiber->depth = 0;
  return worldsLastFiber;
}

static void worldsPopFrame(WorldsFiber* state)
{
  WorldsFrame* frame = &state->frames[--state->depth];
  for (int i = 0; i < frame->numSeen; i++) free(frame->seen[i]);
  free(frame->seen);
  frame->seen = NULL;
}

static void worldsStart(ObjModule* module)
{
  worldsMain = module;
  worldsOut = stderr;
  const char* limit = getenv("WORLDS_LINE_LIMIT");
  if (limit != NULL) worldsLimit = atol(limit);
  worldsFindSkippedLines(module->name->value);
}

#include "worlds_stdout.c"

static void worldsOnInstruction(WrenVM* vm, ObjFiber* fiber, ObjFn* fn, Value* stackStart, int offset)
{
  if (worldsStdoutLength > 0 && fn->module == worldsMain) worldsFlushStdout();
  if (worldsStopped) return;
  if (worldsMain == NULL)
  {
    if (fn->module == NULL || fn->module->name == NULL) return;
    const char* name = fn->module->name->value;
    size_t length = strlen(name);
    if (length < 9 || strcmp(name + length - 9, "main.wren") != 0) return;
    worldsStart(fn->module);
  }
  if (fn->module != worldsMain) return;

  WorldsFiber* state = worldsFiberFor(fiber);
  if (state == NULL) return;
  while (state->depth > 0 && state->frames[state->depth - 1].numFrames > fiber->numFrames)
  {
    worldsPopFrame(state);
  }

  int line = fn->debug->sourceLines.data[offset];
  WorldsFrame* frame;
  if (state->depth == 0 || state->frames[state->depth - 1].numFrames < fiber->numFrames)
  {
    if (state->depth == WORLDS_MAX_DEPTH) return;
    // What the caller's line changed before the call is the caller's.
    if (state->depth > 0 && state->frames[state->depth - 1].line != 0)
    {
      worldsDiffModule(state->frames[state->depth - 1].line);
    }
    frame = &state->frames[state->depth++];
    frame->numFrames = fiber->numFrames;
    frame->line = 0;
    frame->rawLine = 0;
    frame->numSeen = fn->debug->numLocals;
    frame->seen = calloc(frame->numSeen > 0 ? frame->numSeen : 1, sizeof(char*));
    // A function's parameters are reported on its first line, before it starts.
    worldsDiffLocals(fn, stackStart, offset, frame, line);
  }
  else frame = &state->frames[state->depth - 1];

  Code op = (Code)fn->code.data[offset];
  if (line != frame->rawLine)
  {
    // The changes are the last announced line's, even if they were made on
    // lines that are skipped.
    if (frame->line != 0)
    {
      worldsDiffLocals(fn, stackStart, offset, frame, frame->line);
      worldsDiffModule(frame->line);
    }
    frame->rawLine = line;
    if (worldsIsSkipped(line, op)) return;
    frame->line = line;
    if (++worldsLines > worldsLimit)
    {
      fprintf(worldsOut, "\x1e@lines_stopped\t%d\n", line);
      worldsStopped = true;
      return;
    }
    fprintf(worldsOut, "\x1e@line_started\t%d\n", line);
  }
  else if ((op == CODE_RETURN || op == CODE_END_MODULE) && frame->line != 0)
  {
    worldsDiffLocals(fn, stackStart, offset, frame, frame->line);
    worldsDiffModule(frame->line);
  }
}
