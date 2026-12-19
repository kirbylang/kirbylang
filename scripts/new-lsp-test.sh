#!/usr/bin/env bash
# Writes the input of a `krb lsp` test. Each line of <name>.jsonl is one message
# the client sends. <name>.jsonl.in holds the messages with their headers, and
# <name>.jsonl.argv is created if missing. Run again after editing the messages.
set -euo pipefail

# Content-Length counts bytes, not characters
export LC_ALL=C

if [ "$#" -lt 1 ]; then
    echo "usage: $0 tests/lsp/<name>.jsonl [more.jsonl...]" >&2
    exit 64
fi

for path in "$@"; do
    case "$path" in
        *.jsonl) ;;
        *)
            echo "error: '$path' must end in .jsonl" >&2
            exit 64
            ;;
    esac

    if [ ! -f "$path" ]; then
        echo "error: '$path' does not exist" >&2
        exit 1
    fi

    while IFS= read -r message || [ -n "$message" ]; do
        [ -n "$message" ] || continue
        printf 'Content-Length: %d\r\n\r\n%s' "${#message}" "$message"
    done <"$path" >"$path.in"

    [ -e "$path.argv" ] || printf 'lsp\n' >"$path.argv"

    echo "wrote $path.in"
done
