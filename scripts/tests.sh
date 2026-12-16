#!/usr/bin/env bash

set -euo pipefail

BIN="${BIN:-./build/debug/kirby-test}"

# An absolute BIN lets a test's .env change directory and still run it. A bare
# command name, such as `echo`, is left for PATH to find. BIN is exported so a
# test's .env can use it.
if [[ "$BIN" == */* && -d "$(dirname "$BIN")" ]]; then
    BIN="$(cd "$(dirname "$BIN")" && pwd)/$(basename "$BIN")"
fi
export BIN

# The folder that holds the tests. Any .argv file under it is a test.
TESTS_DIR="${TESTS_DIR:-./tests}"
TESTS_DIR="${TESTS_DIR%/}"

# Rules, as sed expressions, for output that differs between runs or releases.
# They are applied to stdout and stderr before they are compared or updated.
NORMALIZE_FILE="$TESTS_DIR/.normalize.sed"

# Where the full diffs of a failed run are saved.
FAILURE_LOG="${FAILURE_LOG:-./build/test-failures.log}"

# The most lines of each diff shown in the terminal, where 0 is no limit. CI
# keeps the whole diff, as its log is all there is to read.
if [[ -z "${DIFF_LINES:-}" ]]; then
    DIFF_LINES=30
    [[ -n "${CI:-}" ]] && DIFF_LINES=0
fi

UPDATE=0
VERBOSE=0
JOBS="${JOBS:-}"
TEST_TIMEOUT="${TEST_TIMEOUT:-0}"
FILTERS=()

usage() {
    cat <<'USAGE'
Usage: tests.sh [options] [pattern...]

Runs the tests whose name contains any pattern, or all of them.

  -v, --verbose   list every test, passing ones too, and show whole diffs
  -j, --jobs N    run N tests at a time (default: one per CPU, or $JOBS)
      --timeout N fail a test that runs longer than N seconds (default: no
                  limit, or $TEST_TIMEOUT). Needs `timeout` or `gtimeout`
      --update    rewrite the snapshots and list the ones that changed
  -h, --help      show this help
USAGE
}

while [[ $# -gt 0 ]]; do
    case "$1" in
        --update)
            UPDATE=1
            ;;
        --verbose|-v)
            VERBOSE=1
            ;;
        --jobs|-j)
            if [[ $# -lt 2 ]]; then
                echo "$1 needs a number" >&2
                exit 1
            fi
            JOBS="$2"
            shift
            ;;
        --jobs=*)
            JOBS="${1#--jobs=}"
            ;;
        --timeout)
            if [[ $# -lt 2 ]]; then
                echo "$1 needs a number of seconds" >&2
                exit 1
            fi
            TEST_TIMEOUT="$2"
            shift
            ;;
        --timeout=*)
            TEST_TIMEOUT="${1#--timeout=}"
            ;;
        -j*)
            JOBS="${1#-j}"
            ;;
        --help|-h)
            usage
            exit 0
            ;;
        -*)
            echo "Unknown option: $1" >&2
            exit 1
            ;;
        *)
            FILTERS+=("$1")
            ;;
    esac
    shift
done

if [[ -z "$JOBS" ]]; then
    JOBS=$(getconf _NPROCESSORS_ONLN 2>/dev/null || echo 1)
fi

if [[ ! "$JOBS" =~ ^[1-9][0-9]*$ ]]; then
    echo "The number of jobs must be 1 or more, not '$JOBS'" >&2
    exit 1
fi

if [[ ! "$TEST_TIMEOUT" =~ ^[0-9]+$ ]]; then
    echo "The timeout must be a number of seconds, not '$TEST_TIMEOUT'" >&2
    exit 1
fi

TIMEOUT_BIN=""

if [[ $TEST_TIMEOUT -gt 0 ]]; then
    TIMEOUT_BIN=$(command -v timeout || command -v gtimeout || true)

    if [[ -z "$TIMEOUT_BIN" ]]; then
        echo "--timeout needs the 'timeout' command (or 'gtimeout' from coreutils)" >&2
        exit 1
    fi
fi

if [[ ! "$DIFF_LINES" =~ ^[0-9]+$ ]]; then
    echo "DIFF_LINES must be a number, not '$DIFF_LINES'" >&2
    exit 1
fi

[[ $VERBOSE -eq 1 ]] && DIFF_LINES=0

RED="" GREEN="" RESET=""
if [[ -t 1 && -z "${NO_COLOR:-}" ]]; then
    RED=$'\e[1;31m' GREEN=$'\e[1;32m' RESET=$'\e[0m'
fi

TMP_DIR=$(mktemp -d)
trap 'rm -rf "$TMP_DIR"' EXIT

# A test is a `<name>.argv` file in tests/. The files that belong to it are
# named after it:
#
#   <name>.argv  the arguments for BIN, one per line. $file is the path of <name>
#   <name>       the program or input the test uses, if any
#   <name>.out   expected stdout
#   <name>.err   expected stderr
#   <name>.exit  expected exit code
#   <name>.in    stdin, which is empty without this file
#   <name>.env   environment variables, sourced before BIN runs
SIDECARS=".out .err .exit .in .env"

# A test runs when its name contains any of the filters, or when there are none.
should_run() {
    local name="$1"
    local filter

    [[ ${#FILTERS[@]} -eq 0 ]] && return 0

    for filter in "${FILTERS[@]}"; do
        [[ "$name" == *"$filter"* ]] && return 0
    done

    return 1
}

# Every file in the tests folder must belong to a test. Dotfiles, dot folders,
# folders named fixtures and the README do not. A fixture is a file a test uses,
# such as a project it changes into.
check_every_file_is_claimed() {
    local all="$TMP_DIR/all-files.txt"
    local claimed="$TMP_DIR/claimed-files.txt"

    find "$TESTS_DIR" -mindepth 1 \( -name '.*' -o -name fixtures \) -prune -o \
        -type f ! -path "$TESTS_DIR/README.md" -print \
        | LC_ALL=C sort >"$all"

    find "$TESTS_DIR" -mindepth 1 \( -name '.*' -o -name fixtures \) -prune -o \
        -type f -name '*.argv' -print | while IFS= read -r argv_path; do
        stem="${argv_path%.argv}"
        echo "$argv_path"

        if [[ -e "$stem" ]]; then
            echo "$stem"
        fi

        for suffix in $SIDECARS; do
            if [[ -e "$stem$suffix" ]]; then
                echo "$stem$suffix"
            fi
        done
    done | LC_ALL=C sort >"$claimed"

    local unclaimed
    unclaimed=$(LC_ALL=C comm -23 "$all" "$claimed")

    if [[ -n "$unclaimed" ]]; then
        echo "These files are not part of a test. A test is a file ending in .argv:" >&2
        echo "$unclaimed" | sed 's/^/  /' >&2
        exit 1
    fi
}

check_every_file_is_claimed

# Collect first — don't pipe into the loop. A test can read stdin, and a
# while-read loop would let it swallow the list of tests.
argv_files=()
while IFS= read -r argv_path; do
    argv_files+=("$argv_path")
done < <(find "$TESTS_DIR" -mindepth 1 \( -name '.*' -o -name fixtures \) -prune -o \
    -type f -name '*.argv' -print | LC_ALL=C sort)

if [[ ${#argv_files[@]} -eq 0 ]]; then
    echo "No tests found" >&2
    exit 1
fi

# Every filter must match a test, so a mistyped name is reported and not
# silently ignored.
for filter in ${FILTERS[@]+"${FILTERS[@]}"}; do
    matched=0

    for argv_path in "${argv_files[@]}"; do
        name="${argv_path#"$TESTS_DIR"/}"

        if [[ "${name%.argv}" == *"$filter"* ]]; then
            matched=1
            break
        fi
    done

    if [[ $matched -eq 0 ]]; then
        echo "No test matches '$filter'" >&2
        exit 1
    fi
done

selected=()
for argv_path in "${argv_files[@]}"; do
    name="${argv_path#"$TESTS_DIR"/}"

    if should_run "${name%.argv}"; then
        selected+=("$argv_path")
    fi
done

COUNT=${#selected[@]}
[[ $JOBS -gt $COUNT ]] && JOBS=$COUNT

RESULTS="$TMP_DIR/results"
mkdir "$RESULTS"

# Adds a failed check of the current test to its report.
fail_check() {
    failed=$((failed + 1))
    reasons="${reasons:+$reasons, }$1"
}

check_output() {
    local label="$1"
    local expected="$2"
    local actual="$3"

    if [[ $UPDATE -eq 1 ]]; then
        if ! cmp -s "$expected" "$actual"; then
            cp "$actual" "$expected"
            echo "  🔄 $expected" >>"$report"
        fi

        passed=$((passed + 1))
    elif [[ ! -f "$expected" ]]; then
        skipped=$((skipped + 1))
        echo "  🟨 $expected is missing" >>"$report"
    elif cmp -s "$expected" "$actual"; then
        passed=$((passed + 1))
    else
        fail_check "$label"
        diff -u --label "$expected" --label "actual $label" \
            "$expected" "$actual" >"$work/diff" || true
        cat "$work/diff" >>"$report"
    fi
}

check_exit_code() {
    local expected="$1"
    local actual_code="$2"
    local expected_code message

    if [[ $UPDATE -eq 1 ]]; then
        if [[ ! -f "$expected" || "$(cat "$expected")" != "$actual_code" ]]; then
            echo "$actual_code" >"$expected"
            echo "  🔄 $expected" >>"$report"
        fi

        passed=$((passed + 1))
        return
    fi

    if [[ ! -f "$expected" ]]; then
        skipped=$((skipped + 1))
        echo "  🟨 $expected is missing" >>"$report"
        return
    fi

    expected_code=$(<"$expected")

    if [[ "$actual_code" == "$expected_code" ]]; then
        passed=$((passed + 1))
        return
    fi

    if [[ "$actual_code" == "139" ]]; then
        message="SEGFAULT"
    elif [[ "$actual_code" == "134" ]]; then
        message="ABORTED"
    else
        message="got $actual_code, expected $expected_code"
    fi

    fail_check "exit code: $message"
    echo "exit code: $message" >>"$report"
}

# Runs one test and writes its result as "passed failed skipped segfaulted
# reasons" to $RESULTS/<index>.status, and anything worth showing to
# $RESULTS/<index>.report.
run_one() {
    local index="$1"
    local argv_file="${selected[$index]}"
    local file="${argv_file%.argv}"
    local env_file="$file.env"
    local input_file="$file.in"
    local actual_out="$work/out"
    local actual_err="$work/err"
    local report="$RESULTS/$index.report"
    local passed=0 failed=0 skipped=0 segfaulted=0 reasons=""
    local args=() run_cmd line raw_line value exit_code output

    echo "$file" >"$work/current"

    # One argument per line, expanded like text inside double quotes: $file and
    # $(...) work and nothing is split, so an argument can hold spaces or be
    # empty. Each line is expanded in a subshell, so a mistake fails this test
    # and not the whole run. Reading from fd 3 keeps a $(...) from consuming
    # the rest of the file. A line with nothing to expand is used as it is.
    while IFS= read -r line <&3 || [[ -n "$line" ]]; do
        if [[ "$line" != *['$`\']* ]]; then
            args+=("$line")
            continue
        fi

        raw_line="$line"
        line=${line//\"/\\\"}

        if ! ( eval "value=\"$line\"" && printf '%s' "$value" ) >"$work/arg" 2>>"$report"; then
            fail_check "could not expand $(basename "$argv_file")"
            echo "$(basename "$argv_file") could not expand: $raw_line" >>"$report"
            echo "$passed $failed $skipped $segfaulted $reasons" >"$RESULTS/$index.status"
            return
        fi

        args+=("$(cat "$work/arg")")
    done 3<"$argv_file"

    run_cmd=( "$BIN" ${args[@]+"${args[@]}"} )

    if [[ $TEST_TIMEOUT -gt 0 ]]; then
        run_cmd=( "$TIMEOUT_BIN" "$TEST_TIMEOUT" "${run_cmd[@]}" )
    fi

    if [[ -f "$env_file" ]]; then
        run_cmd=( bash -c '
            set -a
            source "$1"
            set +a
            shift
            exec "$@"
        ' _ "$env_file" "${run_cmd[@]}" )
    fi

    set +e
    if [[ -f "$input_file" ]]; then
        cat "$input_file" | "${run_cmd[@]}" >"$actual_out" 2>"$actual_err"
    else
        "${run_cmd[@]}" >"$actual_out" 2>"$actual_err" </dev/null
    fi
    exit_code=$?
    set -e

    # `timeout` exits with 124 when it stops the program. Nothing is compared
    # or updated, so --update can't save the output of a program that was cut
    # short.
    if [[ $TEST_TIMEOUT -gt 0 && $exit_code -eq 124 ]]; then
        fail_check "TIMED OUT after ${TEST_TIMEOUT}s"
        echo "TIMED OUT after ${TEST_TIMEOUT}s" >>"$report"
        echo "$passed $failed $skipped $segfaulted $reasons" >"$RESULTS/$index.status"
        return
    fi

    if [[ -f "$NORMALIZE_FILE" ]]; then
        for output in "$actual_out" "$actual_err"; do
            sed -E -f "$NORMALIZE_FILE" "$output" >"$output.normalized"
            mv "$output.normalized" "$output"
        done
    fi

    check_output    "stdout" "$file.out" "$actual_out"
    check_output    "stderr" "$file.err" "$actual_err"
    check_exit_code "$file.exit" "$exit_code"

    if [[ $exit_code -eq 139 ]]; then
        segfaulted=1
        [[ $failed -eq 0 ]] && reasons="SEGFAULT"
        echo "TEST SEGFAULTED" >>"$report"
    fi

    echo "$passed $failed $skipped $segfaulted $reasons" >"$RESULTS/$index.status"
}

# Runs every JOBS-th test, starting with the one numbered by the worker.
worker() {
    local work="$TMP_DIR/worker-$1"
    local index

    mkdir "$work"

    for ((index = $1; index < COUNT; index += JOBS)); do
        run_one "$index"
    done

    rm -f "$work/current"
}

# Prints, in order, a line for each test that has finished since the last call.
next_to_list=0
list_finished() {
    local passed failed skipped segfaulted reasons mark

    while [[ $next_to_list -lt $COUNT ]] &&
        { read -r passed failed skipped segfaulted reasons \
            <"$RESULTS/$next_to_list.status"; } 2>/dev/null; do
        mark="✅"
        [[ $skipped -ne 0 ]] && mark="🟨"
        [[ $failed -ne 0 || $segfaulted -ne 0 ]] && mark="❌"

        echo "$mark ${selected[$next_to_list]%.argv}"
        next_to_list=$((next_to_list + 1))
    done
}

show_progress() {
    local finished=("$RESULTS"/*.status)
    local done_count=${#finished[@]}

    [[ -e "${finished[0]}" ]] || done_count=0
    printf '\r%d/%d tests' "$done_count" "$COUNT" >&2
}

pids=()

# Stops the workers and the tests they are running, and names those tests, so a
# test that hangs can be found.
interrupt() {
    local pid current

    printf '\nInterrupted while running:\n' >&2

    for current in "$TMP_DIR"/worker-*/current; do
        [[ -f "$current" ]] && sed 's/^/  /' "$current" >&2
    done

    for pid in ${pids[@]+"${pids[@]}"}; do
        kill -TERM -- "-$pid" 2>/dev/null || true
    done

    wait 2>/dev/null || true
    exit 130
}

trap interrupt INT TERM

SECONDS=0
rm -f "$FAILURE_LOG"

# Job control gives each worker its own process group, so it can be stopped
# along with the test it is running.
set -m
for ((job = 0; job < JOBS; job++)); do
    worker "$job" >"$TMP_DIR/worker-$job.log" 2>&1 </dev/null &
    pids+=($!)
done
set +m

if [[ $VERBOSE -eq 1 || -t 2 ]]; then
    running=1

    while [[ $running -eq 1 ]]; do
        running=0

        for pid in "${pids[@]}"; do
            if kill -0 "$pid" 2>/dev/null; then
                running=1
            fi
        done

        if [[ $VERBOSE -eq 1 ]]; then
            list_finished
        else
            show_progress
        fi

        [[ $running -eq 1 ]] && sleep 0.2
    done

    # Clear the progress line.
    [[ $VERBOSE -eq 0 ]] && printf '\r\033[K' >&2
fi

workers_failed=0
for pid in "${pids[@]}"; do
    wait "$pid" || workers_failed=1
done

PASS=0
FAIL=0
SKIP=0
SEGFAULTS=0
failures=()
skips=()
updates=()

for ((index = 0; index < COUNT; index++)); do
    name="${selected[$index]#"$TESTS_DIR"/}"
    name="${name%.argv}"

    if ! { read -r passed failed skipped segfaulted reasons \
        <"$RESULTS/$index.status"; } 2>/dev/null; then
        FAIL=$((FAIL + 1))
        failures+=("$index")
        echo "0 1 0 0 did not finish" >"$RESULTS/$index.status"
        continue
    fi

    PASS=$((PASS + passed))
    FAIL=$((FAIL + failed))
    SKIP=$((SKIP + skipped))
    SEGFAULTS=$((SEGFAULTS + segfaulted))

    if [[ $failed -ne 0 || $segfaulted -ne 0 ]]; then
        failures+=("$index")
    elif [[ $skipped -ne 0 ]]; then
        skips+=("$index")
    elif [[ $UPDATE -eq 1 && -s "$RESULTS/$index.report" ]]; then
        updates+=("$index")
    fi
done

if [[ $workers_failed -ne 0 ]]; then
    echo "The test runner stopped early:" >&2
    cat "$TMP_DIR"/worker-*.log >&2
fi

if [[ ${#updates[@]} -ne 0 ]]; then
    echo "Updated snapshots:"
    for index in "${updates[@]}"; do
        cat "$RESULTS/$index.report"
    done
    echo
fi

if [[ ${#skips[@]} -ne 0 ]]; then
    echo "Skipped checks:"
    for index in "${skips[@]}"; do
        cat "$RESULTS/$index.report"
    done
    echo
fi

if [[ ${#failures[@]} -ne 0 ]]; then
    mkdir -p "$(dirname "$FAILURE_LOG")"

    # The details of each failure first, then the list of names, so the list is
    # still on screen when the run ends.
    for index in "${failures[@]}"; do
        file="${selected[$index]%.argv}"
        report="$RESULTS/$index.report"
        touch "$report"

        { echo "❌ $file"; cat "$report"; echo; } >>"$FAILURE_LOG"

        echo "${RED}❌ $file${RESET}"

        if [[ $DIFF_LINES -eq 0 ]]; then
            cat "$report"
        else
            awk -v max="$DIFF_LINES" '
                NR <= max { print }
                END { if (NR > max) printf "  ... %d more lines\n", NR - max }
            ' "$report"
        fi

        echo
    done

    echo "Failed tests (${#failures[@]}):"
    rerun=""

    for index in "${failures[@]}"; do
        file="${selected[$index]%.argv}"
        read -r passed failed skipped segfaulted reasons <"$RESULTS/$index.status"
        echo "  ${RED}$file${RESET} ($reasons)"
        rerun="$rerun $(printf '%q' "${file#"$TESTS_DIR"/}")"
    done

    echo
    echo "Full diffs: $FAILURE_LOG"

    # A long list of names is no use as a command to copy.
    if [[ ${#failures[@]} -le 10 ]]; then
        echo "Run them again: $0$rerun"
    fi

    echo
fi

TOTAL=$((PASS + FAIL + SKIP))
echo "Total: $TOTAL | Passed: $PASS | Failed: $FAIL | Skipped: $SKIP | Suites: $COUNT | Time: ${SECONDS}s"

if [[ $SEGFAULTS -ne 0 ]]; then
    echo
    echo "${RED}FAILURE: ONE OR MORE TESTS SEGFAULTED!${RESET}"
fi

if [[ $FAIL -ne 0 || $SEGFAULTS -ne 0 || $workers_failed -ne 0 ]]; then
    exit 1
fi

if [[ $UPDATE -eq 0 && $SKIP -eq 0 ]]; then
    echo "${GREEN}All tests passed${RESET}"
fi
