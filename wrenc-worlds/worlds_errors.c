// Worlds: sends the compile errors in main.wren as
// "@error_raised<TAB>kind<TAB>line<TAB><TAB>message" with file, start_column and raw.
// wren_compiler.c includes this file. Events go to stderr after the
// character U+001E, and bin/run-program.sh passes them to the calls pipe.
//
// Wren keeps compiling after an error, and the errors after a syntax error
// are often caused by it. So the errors are held until the compile ends, and
// nothing after the first syntax error is sent.

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define WORLDS_MAX_COMPILE_ERRORS 32

typedef struct
{
  int line;
  int column;
  bool syntax;
  char* message;
  char* raw;
} WorldsCompileError;

static WorldsCompileError worldsCompileErrors[WORLDS_MAX_COMPILE_ERRORS];
static int worldsNumCompileErrors = 0;

// Where the token that caused the next error starts, set by error() and lexError().
static const char* worldsErrorStart = NULL;

static bool worldsIsMainModule(ObjModule* module)
{
  if (module == NULL || module->name == NULL) return false;
  const char* name = module->name->value;
  size_t length = strlen(name);
  return length >= 9 && strcmp(name + length - 9, "main.wren") == 0;
}

static bool worldsStartsWith(const char* text, const char* prefix)
{
  return strncmp(text, prefix, strlen(prefix)) == 0;
}

static void worldsRecordCompileError(Parser* parser, int line, const char* label,
                                     const char* message, const char* moduleName)
{
  if (!worldsIsMainModule(parser->module)) return;
  if (worldsNumCompileErrors == WORLDS_MAX_COMPILE_ERRORS) return;

  // The token's column, counted from 1, if it is in the source and on the
  // error's line. The token for "Variable is used but not defined" is made up
  // and points elsewhere, and an unterminated string starts on an earlier line.
  int column = 0;
  const char* start = worldsErrorStart;
  size_t sourceLength = strlen(parser->source);
  if (start != NULL && start >= parser->source && start <= parser->source + sourceLength)
  {
    int startLine = 1;
    const char* lineStart = parser->source;
    for (const char* c = parser->source; c < start; c++)
    {
      if (*c == '\n') { startLine++; lineStart = c + 1; }
    }
    if (startLine == line) column = (int)(start - lineStart) + 1;
  }

  // lexError() labels its errors "Error", and the parser's own messages start with these.
  bool syntax = strcmp(label, "Error") == 0 ||
                worldsStartsWith(message, "Expect") ||
                worldsStartsWith(message, "Invalid") ||
                worldsStartsWith(message, "Unterminated") ||
                worldsStartsWith(message, "Incomplete");

  int rawLength = snprintf(NULL, 0, "[%s line %d] %s: %s", moduleName, line, label, message);
  char* raw = malloc(rawLength + 1);
  snprintf(raw, rawLength + 1, "[%s line %d] %s: %s", moduleName, line, label, message);

  worldsCompileErrors[worldsNumCompileErrors++] =
    (WorldsCompileError){ line, column, syntax, strdup(message), raw };
}

static void worldsPutEscaped(const char* text)
{
  for (; *text; text++)
  {
    if (*text == '\t') fputs("\\t", stderr);
    else if (*text == '\n') fputs("\\n", stderr);
    else if (*text == '\r') fputs("\\r", stderr);
    else if (*text == '\\') fputs("\\\\", stderr);
    else fputc(*text, stderr);
  }
}

static void worldsSendCompileErrors(void)
{
  for (int i = 0; i < worldsNumCompileErrors; i++)
  {
    WorldsCompileError* e = &worldsCompileErrors[i];
    fprintf(stderr, "\x1e@error_raised\t%s\t%d\t\t", e->syntax ? "syntax" : "compile", e->line);
    worldsPutEscaped(e->message);
    fputs("\tfile\tmain.wren", stderr);
    if (e->column > 0) fprintf(stderr, "\tstart_column\t%d", e->column);
    fputs("\traw\t", stderr);
    worldsPutEscaped(e->raw);
    fputc('\n', stderr);
    if (e->syntax) break;
  }
  for (int i = 0; i < worldsNumCompileErrors; i++)
  {
    free(worldsCompileErrors[i].message);
    free(worldsCompileErrors[i].raw);
  }
  worldsNumCompileErrors = 0;
}
