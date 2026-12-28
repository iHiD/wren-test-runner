// Worlds: sends what the program prints as "@stdout_written<TAB>line<TAB>text",
// with the line of main.wren that printed it. worlds_trace.c includes this
// file, and Wren Console's write function calls worldsWrite.
//
// System.print writes its text and its new line separately, so the text is
// held until the new line comes, or until main.wren runs its next instruction.

static char* worldsStdout = NULL;
static int worldsStdoutLength = 0;
static int worldsStdoutCapacity = 0;
static int worldsStdoutLine = 0;

static void worldsFlushStdout(void)
{
  if (worldsStdoutLength == 0) return;
  if (worldsStdoutLine > 0) fprintf(worldsOut, "\x1e@stdout_written\t%d\t", worldsStdoutLine);
  else fputs("\x1e@stdout_written\t\t", worldsOut);
  for (int i = 0; i < worldsStdoutLength; i++)
  {
    char c = worldsStdout[i];
    if (c == '\t') fputs("\\t", worldsOut);
    else if (c == '\n') fputs("\\n", worldsOut);
    else if (c == '\r') fputs("\\r", worldsOut);
    else if (c == '\\') fputs("\\\\", worldsOut);
    else fputc(c, worldsOut);
  }
  fputc('\n', worldsOut);
  worldsStdoutLength = 0;
}

// The line of the innermost call in main.wren. Wren has no tail calls, so
// `System.print(greet("bob"))` names its own line, and a print inside greet names greet's.
static int worldsPrintingLine(WrenVM* vm)
{
  ObjFiber* fiber = vm->fiber;
  for (int i = fiber->numFrames - 1; i >= 0; i--)
  {
    CallFrame* frame = &fiber->frames[i];
    ObjFn* fn = frame->closure->fn;
    if (fn->module != worldsMain) continue;
    return fn->debug->sourceLines.data[frame->ip - fn->code.data - 1];
  }
  return 0;
}

// Returns false if main.wren hasn't started, and the text should go to stdout.
bool worldsWrite(WrenVM* vm, const char* text)
{
  if (worldsMain == NULL || vm->fiber == NULL) return false;
  static bool registered = false;
  if (!registered)
  {
    // Process.exit and the end of the program both run this.
    atexit(worldsFlushStdout);
    registered = true;
  }

  int line = worldsPrintingLine(vm);
  if (line != worldsStdoutLine) worldsFlushStdout();
  worldsStdoutLine = line;

  int length = (int)strlen(text);
  if (worldsStdoutLength + length > worldsStdoutCapacity)
  {
    worldsStdoutCapacity = (worldsStdoutLength + length) * 2;
    worldsStdout = realloc(worldsStdout, worldsStdoutCapacity);
  }
  memcpy(worldsStdout + worldsStdoutLength, text, length);
  worldsStdoutLength += length;
  if (length > 0 && text[length - 1] == '\n') worldsFlushStdout();
  return true;
}
