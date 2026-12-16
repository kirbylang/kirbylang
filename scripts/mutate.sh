#!/usr/bin/env bash
# Checks that the tests notice a bug: applies each mutant (a deliberate bug) from
# a file, builds, runs the tests, and reports whether any test failed.

set -uo pipefail

TIMEOUT=60

usage() {
    cat <<'USAGE'
Usage: mutate.sh [options] MUTANTS_FILE

Applies each mutant in MUTANTS_FILE to the source, one at a time, builds, and
runs the E2E tests and the unit tests. A mutant is CAUGHT when a test fails and
SURVIVED when every test passes, which means the change is not tested (or does
nothing). The source is put back after each mutant, and when the script stops.

  --only NAME     run the mutants whose name contains NAME
  --timeout N     stop an E2E test after N seconds (default 60). A bug that
                  loops forever counts as caught
  -h, --help      show this help

The files it changes must have no uncommitted changes, so that
`git checkout FILE` always brings them back. The format of MUTANTS_FILE is in
scripts/mutants/README.md.
USAGE
}

ONLY=""
MUTANTS_FILE=""

while [[ $# -gt 0 ]]; do
    case "$1" in
        --only)
            [[ $# -lt 2 ]] && { echo "--only needs a name" >&2; exit 1; }
            ONLY="$2"
            shift
            ;;
        --timeout)
            [[ $# -lt 2 ]] && { echo "--timeout needs a number" >&2; exit 1; }
            TIMEOUT="$2"
            shift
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
            MUTANTS_FILE="$1"
            ;;
    esac
    shift
done

if [[ -z "$MUTANTS_FILE" || ! -f "$MUTANTS_FILE" ]]; then
    usage >&2
    exit 1
fi

if [[ ! "$TIMEOUT" =~ ^[1-9][0-9]*$ ]]; then
    echo "The timeout must be a number of seconds, not '$TIMEOUT'" >&2
    exit 1
fi

names=()
files=()
patterns=()
olds=()
news=()

# Reads MUTANTS_FILE. A mutant starts at `=== name`, then `file: path`, an
# optional `tests: pattern ...`, `--- old` with the text to replace and
# `--- new` with its replacement.
parse() {
    local line state="" name="" file="" tests="" old="" new="" have=0

    finish() {
        [[ $have -eq 0 ]] && return

        while [[ "$old" == *$'\n' ]]; do old=${old%$'\n'}; done
        while [[ "$new" == *$'\n' ]]; do new=${new%$'\n'}; done

        names+=("$name")
        files+=("$file")
        patterns+=("$tests")
        olds+=("$old")
        news+=("$new")
    }

    while IFS= read -r line || [[ -n "$line" ]]; do
        if [[ "$line" == "=== "* ]]; then
            finish
            name="${line#=== }"
            file="" tests="" old="" new="" state="" have=1
        elif [[ "$line" == "--- old" ]]; then
            state="old"
        elif [[ "$line" == "--- new" ]]; then
            state="new"
        elif [[ "$state" == "old" ]]; then
            old="${old:+$old$'\n'}$line"
        elif [[ "$state" == "new" ]]; then
            new="${new:+$new$'\n'}$line"
        elif [[ "$line" == "file: "* ]]; then
            file="${line#file: }"
        elif [[ "$line" == "tests: "* ]]; then
            tests="${line#tests: }"
        fi
    done <"$MUTANTS_FILE"

    finish
}

parse

BACKUP=""
CURRENT=""

# Puts the source back. Runs when the script ends, however it ends.
restore() {
    if [[ -n "$CURRENT" && -f "$BACKUP" ]]; then
        cp "$BACKUP" "$CURRENT"
        CURRENT=""
    fi
}

cleanup() {
    restore
    [[ -n "$BACKUP" ]] && rm -f "$BACKUP"
}

trap cleanup EXIT
trap 'exit 130' INT
trap 'exit 143' TERM

BACKUP=$(mktemp)

build() {
    ./scripts/build.sh >/dev/null 2>&1 && ./scripts/build-tests.sh >/dev/null 2>&1
}

# Runs the tests the mutant is checked by. Succeeds when they all pass.
run_tests() {
    local -a filter=()
    read -r -a filter <<<"$1"

    ./scripts/tests.sh --timeout "$TIMEOUT" ${filter[@]+"${filter[@]}"} >/dev/null 2>&1 &&
        ./scripts/unit.sh >/dev/null 2>&1
}

count_in() {
    local text="$1" part="$2" rest
    rest=${text//"$part"/}
    echo $(((${#text} - ${#rest}) / ${#part}))
}

echo "Checking that the tests pass without a mutant..."

if ! build || ! run_tests ""; then
    echo "The build or the tests fail before any change. Fix that first." >&2
    exit 1
fi

caught=0
survived=0
invalid=0
results=()

for i in "${!names[@]}"; do
    name="${names[$i]}"
    file="${files[$i]}"

    [[ -n "$ONLY" && "$name" != *"$ONLY"* ]] && continue

    if [[ -z "$file" || ! -f "$file" ]]; then
        status="INVALID (no such file: '$file')"
    elif [[ -n "$(git status --porcelain -- "$file")" ]]; then
        status="INVALID ($file has uncommitted changes)"
    elif [[ -z "${olds[$i]}" ]]; then
        status="INVALID (no old text)"
    elif [[ "${olds[$i]}" == "${news[$i]}" ]]; then
        status="INVALID (old and new text are the same)"
    else
        content=$(cat "$file"; printf x)
        content=${content%x}
        found=$(count_in "$content" "${olds[$i]}")

        if [[ $found -ne 1 ]]; then
            status="INVALID (the old text appears $found times, not once)"
        else
            cp "$file" "$BACKUP"
            CURRENT="$file"
            printf '%s' "${content/"${olds[$i]}"/"${news[$i]}"}" >"$file"

            if ! build; then
                status="INVALID (does not build)"
            elif run_tests "${patterns[$i]}"; then
                status="SURVIVED"
            else
                status="CAUGHT"
            fi

            restore
        fi
    fi

    case "$status" in
        CAUGHT) caught=$((caught + 1)) ;;
        SURVIVED) survived=$((survived + 1)) ;;
        *) invalid=$((invalid + 1)) ;;
    esac

    printf '%-9s %s\n' "${status%% *}" "$name${status#"${status%% *}"}"
    results+=("$status")
done

# Leave the build as it was before the mutants
build

echo
echo "Caught: $caught  Survived: $survived  Invalid: $invalid"

[[ $survived -eq 0 && $invalid -eq 0 ]]
