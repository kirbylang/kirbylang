#!/usr/bin/env bash
# PostToolUse hook: format the changed lines of an edited C file. Never blocks.
input=$(cat)

if command -v jq >/dev/null 2>&1; then
    file=$(printf '%s' "$input" | jq -r '.tool_input.file_path // empty' 2>/dev/null)
else
    file=$(printf '%s' "$input" | grep -o '"file_path" *: *"[^"]*"' | head -1 |
        sed 's/.*"\([^"]*\)"$/\1/')
fi

case "$file" in
    *.c | *.h) ;;
    *) exit 0 ;;
esac

cd "${CLAUDE_PROJECT_DIR:-.}" || exit 0
[ -f "$file" ] && ./scripts/format.sh "$file" >/dev/null 2>&1
exit 0
