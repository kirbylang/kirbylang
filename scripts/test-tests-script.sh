#!/usr/bin/env bash
# Tests ./scripts/tests.sh itself, with a fake program in place of kirby-test.
set -uo pipefail

SCRIPT="$(cd "$(dirname "$0")" && pwd)/tests.sh"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

mkdir "$WORK/tests"

cat >"$WORK/fake-bin" <<'FAKE'
#!/usr/bin/env bash
if [[ "$1" == "hang" ]]; then
    exec sleep 30
fi

echo "$1 done"
FAKE
chmod +x "$WORK/fake-bin"

echo "hang" >"$WORK/tests/hang.argv"
echo "quick" >"$WORK/tests/quick.argv"
echo "quick done" >"$WORK/tests/quick.out"
: >"$WORK/tests/quick.err"
echo 0 >"$WORK/tests/quick.exit"

failures=0

# Runs tests.sh on the fake tests and keeps its output and exit code
run_tests() {
    local started=$SECONDS
    output=$(TESTS_DIR="$WORK/tests" BIN="$WORK/fake-bin" \
        FAILURE_LOG="$WORK/failures.log" "$SCRIPT" "$@" 2>&1)
    code=$?
    elapsed=$((SECONDS - started))
}

check() {
    if ! eval "$2"; then
        echo "FAILED: $1"
        echo "  exit code: $code"
        echo "  output: $output"
        failures=$((failures + 1))
    fi
}

run_tests quick
check "a test that finishes passes without a timeout" '[[ $code -eq 0 ]]'

run_tests --timeout 5 quick
check "a test that finishes inside the timeout passes" '[[ $code -eq 0 ]]'

run_tests --timeout 1 hang
check "a test that hangs fails" '[[ $code -ne 0 ]]'
check "a test that hangs says it timed out" '[[ "$output" == *"TIMED OUT after 1s"* ]]'
check "a test that hangs is stopped at the timeout" '[[ $elapsed -lt 15 ]]'

run_tests --timeout 1 --update hang
check "--update fails a test that timed out" \
    '[[ $code -ne 0 && "$output" == *"TIMED OUT after 1s"* ]]'
check "--update does not save a test that timed out" \
    '[[ ! -e "$WORK/tests/hang.out" && ! -e "$WORK/tests/hang.err" && ! -e "$WORK/tests/hang.exit" ]]'

TEST_TIMEOUT=1 run_tests hang
check "TEST_TIMEOUT sets the timeout" \
    '[[ $code -ne 0 && "$output" == *"TIMED OUT after 1s"* && $elapsed -lt 15 ]]'

run_tests --timeout soon quick
check "a timeout that is not a number is refused" \
    '[[ $code -ne 0 && "$output" == *"must be a number of seconds"* ]]'

if [[ $failures -gt 0 ]]; then
    echo "$failures check(s) failed"
    exit 1
fi

echo "tests.sh: all checks passed"
