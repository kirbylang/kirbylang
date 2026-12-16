#!/usr/bin/env bash
# Tests ./scripts/mutate.sh in a throwaway git repository, with fake build and
# test scripts, so it takes a second and changes nothing here.
set -uo pipefail

MUTATE="$(cd "$(dirname "$0")" && pwd)/mutate.sh"
WORK="$(mktemp -d)"
trap 'rm -rf "$WORK"' EXIT

cd "$WORK" || exit 1
mkdir scripts
git init -q .
git config user.email test@example.com
git config user.name test

cat >scripts/build.sh <<'FAKE'
#!/usr/bin/env bash
! grep -q BROKEN value.txt
FAKE

echo '#!/usr/bin/env bash' >scripts/build-tests.sh

# The tests fail when the value is 2, and take their time when it is 9
cat >scripts/tests.sh <<'FAKE'
#!/usr/bin/env bash
if grep -q "value=9" value.txt; then sleep 5; fi
! grep -q "value=2" value.txt
FAKE

echo '#!/usr/bin/env bash' >scripts/unit.sh
chmod +x scripts/*.sh

printf 'value=1\nnote=hello\nvalue=1 again\n' >value.txt
git add -A
git commit -q -m start

cat >mutants.txt <<'MUTANTS'
# A comment before the first mutant
=== changes the value
file: value.txt
--- old
value=1
note=hello
--- new
value=2
note=hello

=== changes the note
file: value.txt
--- old
note=hello
--- new
note=goodbye

=== does not build
file: value.txt
--- old
note=hello
--- new
BROKEN

=== old text is gone
file: value.txt
--- old
nothing like this
--- new
anything

=== old text is in two places
file: value.txt
--- old
value=1
--- new
value=3
MUTANTS

failures=0

check() {
    if ! eval "$2"; then
        echo "FAILED: $1"
        echo "  output: $output"
        failures=$((failures + 1))
    fi
}

output=$("$MUTATE" mutants.txt 2>&1)
code=$?

check "a change that fails a test is caught" '[[ "$output" == *"CAUGHT    changes the value"* ]]'
check "a change that no test notices survives" '[[ "$output" == *"SURVIVED  changes the note"* ]]'
check "a change that does not build is invalid" '[[ "$output" == *"INVALID   does not build (does not build)"* ]]'
check "old text that is not in the file is invalid" '[[ "$output" == *"INVALID   old text is gone"* ]]'
check "old text that is in the file twice is invalid" '[[ "$output" == *"INVALID   old text is in two places (the old text appears 2 times"* ]]'
check "the summary counts each kind" '[[ "$output" == *"Caught: 1  Survived: 1  Invalid: 3"* ]]'
check "it fails when a mutant survives" '[[ $code -ne 0 ]]'
check "the source is put back" '[[ "$(cat value.txt)" == "$(git show HEAD:value.txt)" ]]'

output=$("$MUTATE" --only "changes the value" mutants.txt 2>&1)
code=$?
check "--only runs one mutant" '[[ "$output" == *"Caught: 1  Survived: 0  Invalid: 0"* && $code -eq 0 ]]'

echo "value=1 edited" >>value.txt
output=$("$MUTATE" --only "changes the value" mutants.txt 2>&1)
check "a file with uncommitted changes is refused" '[[ "$output" == *"INVALID   changes the value (value.txt has uncommitted changes)"* ]]'
git checkout -q value.txt

# Stop the script while a mutant is being tested: the source must come back
cat >stop.txt <<'MUTANTS'
=== slow
file: value.txt
--- old
value=1
note=hello
--- new
value=9
note=hello
MUTANTS

"$MUTATE" stop.txt >/dev/null 2>&1 &
pid=$!
sleep 2
kill -TERM "$pid" 2>/dev/null
wait "$pid" 2>/dev/null
output="$(cat value.txt)"
check "the source is put back when the script is stopped" '[[ "$output" == "$(git show HEAD:value.txt)" ]]'

if [[ $failures -gt 0 ]]; then
    echo "$failures check(s) failed"
    exit 1
fi

echo "mutate.sh: all checks passed"
