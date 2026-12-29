#!/usr/bin/env bash

# Synopsis:
# Test bin/run-program.sh by running the programs in program-tests/ with a
# stand-in for the caller on the other end of the two named pipes.

# Output:
# One line per test, and the differences for each test that fails.

# Example:
# ./bin/run-program-tests.sh

set -uo pipefail

program_dir="$(realpath program-tests/maze)"
# bin/run-program.sh sends this line before the program starts.
launched=$'@launched\ttests.results_per_test\tprograms.stdout\tprograms.executed_lines\tprograms.stdout_per_line\tprograms.structured_errors\n'
exit_code=0

# Runs the program, answers each call with the next argument (or "ok" once
# they run out), and compares the calls, stdout, stderr and the exit code.
function check {
  local name="${1}" expected_calls="${2}" expected_stdout="${3}" expected_stderr="${4}" expected_exit_code="${5}"
  shift 5
  local work_dir line calls="" actual_stdout actual_stderr actual_exit_code
  work_dir="$(mktemp -d)"
  mkfifo "${work_dir}/calls" "${work_dir}/replies"

  INTEROP_CALLS="${work_dir}/calls" INTEROP_REPLIES="${work_dir}/replies" \
    bin/run-program.sh "${program_dir}" > "${work_dir}/stdout" 2> "${work_dir}/stderr" &
  local pid=$!

  exec 3< "${work_dir}/calls" 4> "${work_dir}/replies"
  while IFS= read -r line <&3; do
    calls+="${line}"$'\n'
    [[ "${line}" == @* ]] && continue
    printf '%b\n' "${1:-ok}" >&4
    shift || true
  done
  exec 3<&- 4>&-

  wait "${pid}"
  actual_exit_code=$?
  actual_stdout="$(cat "${work_dir}/stdout")"
  actual_stderr="$(cat "${work_dir}/stderr")"

  if [[ "${calls}" == "${expected_calls}" && "${actual_stdout}" == "${expected_stdout}" && "${actual_stderr}" == "${expected_stderr}" && "${actual_exit_code}" == "${expected_exit_code}" ]]; then
    echo "${name}: passed"
  else
    echo "${name}: failed"
    echo "calls: expected $(printf '%q' "${expected_calls}"), got $(printf '%q' "${calls}")"
    echo "stdout: expected $(printf '%q' "${expected_stdout}"), got $(printf '%q' "${actual_stdout}")"
    echo "stderr: expected $(printf '%q' "${expected_stderr}"), got $(printf '%q' "${actual_stderr}")"
    echo "exit code: expected ${expected_exit_code}, got ${actual_exit_code}"
    exit_code=1
  fi
}

check "calls carry their lines and replies reach the program" \
  "${launched}"$'program_started\t3\n@line_started\t5\nmove\t5\n@line_started\t6\ncan_move\t6\n@line_started\t7\nturn_left\t7\n@line_started\t12\n@stdout_written\t12\tfinished\\n\n@line_started\t13\n@line_started\t14\n' "" "a note" 3 \
  'ok' 'ok' 'ok\ttrue' 'ok'

check "a false reply takes the other branch" \
  "${launched}"$'program_started\t3\n@line_started\t5\nmove\t5\n@line_started\t6\ncan_move\t6\n@line_started\t9\nturn_right\t9\n@line_started\t12\n@stdout_written\t12\tfinished\\n\n@line_started\t13\n@line_started\t14\n' "" "a note" 3 \
  'ok' 'ok' 'ok\tfalse' 'ok'

check "an error reply stops the program with exit code 1" \
  "${launched}"$'program_started\t3\n@line_started\t5\nmove\t5\n' "" "" 1 \
  'ok' 'error\tYou walked into a wall'

check "a done reply stops the program with exit code 0" \
  "${launched}"$'program_started\t3\n@line_started\t5\nmove\t5\n' "" "" 0 \
  'ok' 'done'

# The lines program sets a variable from a function's result, makes two calls
# on one line, and has a function whose last line returns.
program_dir="$(realpath program-tests/lines)"
lines_until_limit=$'program_started\t1\n@line_started\t3\n@variable_changed\t3\twalk\t<fn>\n@line_started\t10\n@variable_changed\t4\tsteps\t2\n@line_started\t4\n@variable_changed\t4\tstep\t1\n'

check "each line and each change is sent before the next line starts" \
  "${launched}${lines_until_limit}"$'@line_started\t5\nmove\t5\n@line_started\t4\n@variable_changed\t4\tstep\t2\n@line_started\t5\nmove\t5\n@line_started\t4\n@line_started\t7\n@variable_changed\t10\ttotal\t2\n@line_started\t11\ncan_move\t11\ncan_move\t11\n@variable_changed\t11\tclear\ttrue\n@line_started\t12\n@stdout_written\t12\t2\\n\n' "" "" 0 \
  'ok' 'ok' 'ok' 'ok\ttrue' 'ok\ttrue'

export WORLDS_LINE_LIMIT=3
check "lines stop being sent after the limit" \
  "${launched}${lines_until_limit}"$'@lines_stopped\t5\nmove\t5\nmove\t5\ncan_move\t11\ncan_move\t11\n@stdout_written\t12\t2\\n\n' "" "" 0 \
  'ok' 'ok' 'ok' 'ok\ttrue' 'ok\ttrue'
unset WORLDS_LINE_LIMIT

# Wren also reports total as undefined, because of the syntax error before it.
# Only the syntax error is sent.
program_dir="$(realpath program-tests/syntax-error)"
check "a syntax error is sent with its line and column" \
  "${launched}"$'@error_raised\tsyntax\t3\t\tExpect \')\' after expression.\tfile\tmain.wren\tstart_column\t11\traw\t[./main.wren line 3] Error at \',\': Expect \')\' after expression.\n' \
  "" "[./main.wren line 3] Error at ',': Expect ')' after expression."$'\n[./main.wren line 4] Error at \'total\': Variable is used but not defined.' 65

program_dir="$(realpath program-tests/runtime-error)"
check "a runtime error is sent with the frames in main.wren, innermost first" \
  "${launched}"$'program_started\t1\n@line_started\t3\n@line_started\t9\nmove\t9\n@line_started\t10\n@variable_changed\t5\tname\t"bob"\n@line_started\t5\n@error_raised\truntime\t5\t\tString does not implement \'shout\'.\tfile\tmain.wren\traw\tString does not implement \'shout\'.\n@error_frame_added\t5\tmain.wren\tgreet(_)\n@error_frame_added\t10\tmain.wren\t\n' \
  "" "String does not implement 'shout'."$'\nat (script) (./main.wren line 10)\nat greet(_) (./main.wren line 5)' 70

exit ${exit_code}
