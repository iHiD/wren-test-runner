import "io" for Stdin, Stderr
import "mirror" for Mirror
import "os" for Process

class Interop {
  // The line of main.wren that is running, from the frame nearest to the call.
  static callerLine_ {
    var line = 0
    for (frame in Mirror.reflect(Fiber.current).stackTrace.frames) {
      if (frame.methodMirror.moduleMirror.name.endsWith("main.wren")) line = frame.line
    }
    return line
  }

  static exec(name) { exec(name, []) }

  // Wren's File can't read or write a named pipe, so bin/run-program.sh connects them.
  // A line written to stderr after the character U+001E goes to the calls pipe,
  // and the replies pipe is the program's stdin.
  static exec(name, args) {
    var fields = [name, callerLine_] + args
    Stderr.write("\x1e" + fields.join("\t") + "\n")

    var reply = Stdin.readLine()
    var tab = reply.indexOf("\t")
    var status = tab == -1 ? reply : reply[0...tab]
    if (status == "done") Process.exit(0)
    if (status != "ok") Process.exit(1)
    return tab == -1 ? "" : reply[tab + 1..-1]
  }
}

Interop.exec("program_started")
