---
name: debug-kirby
description: Diagnose Kirby failures such as wrong output, a failing snapshot, a crash, a segfault, a memory error, or GC bugs, by inspecting tokens, the AST, bytecode, the execution trace, and AddressSanitizer output.
---

# Debugging Kirby

Start from the smallest program that shows the problem. Put it in a file in
the scratch area or use `exec` with a one-liner.

## Find The Stage

Build first with `just build`.

Each command stops at a later stage. The first one that is wrong points to the
stage with the bug.

```shell
./build/debug/kirby-test lex file.krb      # tokens     -> scanner.c / lexer.c
./build/debug/kirby-test parse file.krb    # AST        -> parser.c / ast.c
./build/debug/kirby-test compile file.krb  # types + compile, no run (exit 65 = rejected)
./build/debug/kirby-test run file.krb      # bytecode on stderr, then output
./build/debug/kirby-test exec '@println(1 as u8);'
```

`kirby-test` prints the bytecode listing for every function to stderr. Compare
it with a similar working test's `.err` snapshot. Exit codes: `65` compile or
type error, `70` runtime error, `71` file/OS error, `64` usage error.

## Failing Snapshot Test

```shell
./scripts/tests.sh run/strings/str_trim --verbose
```

The output is a `diff -u`: `-` lines are the expected snapshot, `+` lines are
what the program printed now. Decide which side is right before you change
anything. Do not `--update` to make a failure go away.

## Crashes And Memory Errors

```shell
just build-memcheck    # build with AddressSanitizer, then run the E2E tests
./build/memcheck/kirby-test run file.krb    # ASan report on stderr
```

`just build-memcheck` builds into `build/memcheck/`, so the normal build is left
alone. It runs the whole E2E suite once. To run only some tests again under
ASan: `BIN=./build/memcheck/kirby-test ./scripts/tests.sh PATTERN`.

- ASan reports `heap-use-after-free` with two stacks: where the memory was
  freed and where it was used again. A free inside `gc.c` usually means an
  object was not reachable while something else allocated. Protect it with
  `pushOnStack()` / `popFromStack()`, or mark it from a root.
- The debug build already sets `DEBUG_STRESS_GC` (collects on every
  allocation), so GC bugs show up quickly but may look random.

## Trace Execution

To print every instruction and the stack as the VM runs, temporarily add
`DEBUG_TRACE_EXECUTION` to `target_compile_definitions(kirby_core_debug ...)`
in `CMakeLists.txt`, rebuild, and run one file. `DEBUG_LOG_GC` logs
collections the same way. Undo the change before finishing. It changes every
snapshot.

## gdb

```shell
gdb --args ./build/debug/kirby-test run file.krb
```

`run`, then `bt` after a crash. `runtimeError` and `exit` are good breakpoints.
