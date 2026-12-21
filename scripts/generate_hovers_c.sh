#!/usr/bin/env bash
set -euo pipefail

if [ "$#" -lt 2 ]; then
    echo "usage: $0 <output.c> <hovers folder>" >&2
    exit 1
fi

OUT="$1"
DIR="$2"

mkdir -p "$(dirname "$OUT")"
export LC_ALL=C

FILES=()
for file in "$DIR"/*.md; do
    FILES+=("$file")
done

{
    echo "// This is a generated file. Do not edit!"
    echo "// Generated from docs/hovers/*.md"
    echo
    echo '#include "hover_docs.h"'
    echo
    echo "// Written as bytes, so any character in the text is safe."

    index=0
    for file in "${FILES[@]}"; do
        echo "static const char hoverText$index[] = {"
        od -An -v -tx1 "$file" | sed -e 's/  */ /g' -e 's/^ //' -e 's/ *$//' \
            -e '/^$/d' -e 's/\([0-9a-f][0-9a-f]\)/0x\1,/g' -e 's/^/    /'
        echo "    0x00,"
        echo "};"
        index=$((index + 1))
    done

    echo
    echo "const HoverDoc KIRBY_HOVER_DOCS[] = {"
    index=0
    for file in "${FILES[@]}"; do
        name=$(basename "$file" .md)
        printf '    {"%s", hoverText%s},\n' "$name" "$index"
        index=$((index + 1))
    done
    echo "};"
    printf 'const int KIRBY_HOVER_DOCS_count = %s;\n' "${#FILES[@]}"
} > "$OUT"
