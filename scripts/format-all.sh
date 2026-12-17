#!/usr/bin/env bash

# lib/ holds third party code, which keeps its own format
find . -path ./lib -prune -o \( -name '*.c' -o -name '*.h' \) -print |
    xargs clang-format -i
