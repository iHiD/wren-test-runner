#!/usr/bin/env bash

# Synopsis:
# Run a program once, connected to a caller on the other end of two named pipes.

# Arguments:
# $1: path to the folder that holds main.wren

# Environment:
# INTEROP_CALLS: path of the pipe that takes the program's calls
# INTEROP_REPLIES: path of the pipe that the replies come back on
# WORLDS_LINE_LIMIT: how many lines to report before sending @lines_stopped (10,000 if unset)

# Wren's File reads and writes at an offset, which a named pipe refuses,
# so this script connects the pipes to the program:
# - The program's stdin is INTEROP_REPLIES. It reads one reply with Stdin.readLine().
# - A line that the program writes to stderr after the character U+001E goes to
#   INTEROP_CALLS, without that character. Everything else on stderr stays on stderr.
#
# wrenc-worlds is Wren Console built from source with the patches in wrenc-worlds/.
# It writes @line_started and @variable_changed for main.wren to stderr after
# U+001E too, so they reach INTEROP_CALLS in order with the calls. It sends each
# print as @stdout_written with its line in the same way, in place of stdout,
# and compile and runtime errors in main.wren as @error_raised, which it also
# prints to stderr.

# Output:
# The program's stdout and stderr. Exits with the program's exit code.

# Example:
# INTEROP_CALLS=calls INTEROP_REPLIES=replies ./bin/run-program.sh path/to/program/folder/

if [[ -z "$1" ]]; then
    echo "usage: ./bin/run-program.sh path/to/program/folder/" >&2
    exit 1
fi

# The program inherits this open end of the calls pipe, so a caller that reads
# the pipe until it closes also reads the program's calls.
if [ -n "${INTEROP_CALLS:-}" ]; then
    exec 9> "${INTEROP_CALLS}"
    printf '@launched\ttests.results_per_test\tprograms.stdout\tprograms.executed_lines\tprograms.stdout_per_line\tprograms.structured_errors\n' >&9
fi

: "${INTEROP_CALLS:?}" "${INTEROP_REPLIES:?}"

cd "$1" || exit 1

# awk passes the lines on about ten times faster than a Bash loop, which
# matters once every line of the program sends an event.
forward_calls() {
    awk -v marker=$'\x1e' '
        index($0, marker) == 1 { print substr($0, 2); fflush(); next }
        { print > "/dev/stderr"; fflush("/dev/stderr") }' >&3
}

{
    wrenc-worlds main.wren 2>&1 >&4 3>&- 4>&- < "${INTEROP_REPLIES}" | forward_calls 4>&-
    exit "${PIPESTATUS[0]}"
} 3> "${INTEROP_CALLS}" 4>&1
