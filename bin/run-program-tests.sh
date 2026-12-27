#!/usr/bin/env bash

# Synopsis:
# Test bin/run-program.sh by running the program in program-tests/maze with a
# stand-in for the caller on the other end of the two named pipes.

# Output:
# One line per test, and the differences for each test that fails.

# Example:
# ./bin/run-program-tests.sh

set -uo pipefail

program_dir="$(realpath program-tests/maze)"
# bin/run-program.sh sends this line before the program starts.
launched=$'@launched\ttests.results_per_test\tprograms.stdout\n'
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
  "${launched}"$'program_started\t3\nmove\t5\ncan_move\t6\nturn_left\t7\n' "finished" "a note" 3 \
  'ok' 'ok' 'ok\ttrue' 'ok'

check "a false reply takes the other branch" \
  "${launched}"$'program_started\t3\nmove\t5\ncan_move\t6\nturn_right\t9\n' "finished" "a note" 3 \
  'ok' 'ok' 'ok\tfalse' 'ok'

check "an error reply stops the program with exit code 1" \
  "${launched}"$'program_started\t3\nmove\t5\n' "" "" 1 \
  'ok' 'error\tYou walked into a wall'

check "a done reply stops the program with exit code 0" \
  "${launched}"$'program_started\t3\nmove\t5\n' "" "" 0 \
  'ok' 'done'

exit ${exit_code}
