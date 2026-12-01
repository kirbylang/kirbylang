# AGENTS.md

Kirby is a statically typed scripting language. It compiles source to bytecode and
runs it on a virtual machine with a garbage collector. It is written in C11
and started as a heavily modified version of `clox` from _Crafting Interpreters_.

## Rules

- Ask before editing this file.
- Ask before committing or pushing.
- Use TDD. Write one test, see it fail, make the change, see it pass.
- Follow the patterns already in the file you are editing.
- Code comments are short technical documentation. Never mention the
  conversation, the task, or "the user" in a comment.
- The `.krb` files in `tests/` are the syntax reference. Read them before you
  write Kirby code. Do not guess syntax from other languages.

## Commands

All commands run from the repository root. Install `just`, `cmake`, a C
compiler, and readline (`libreadline-dev`) first.

| Task                                | Command                                              |
| ----------------------------------- | ---------------------------------------------------- |
| Build                               | `just build`                                         |
| All E2E tests (~30s, builds first)  | `just test`                                          |
| E2E tests, only failures shown      | `just check`                                         |
| Tests whose path contains a pattern | `just test run/strings/`                             |
| Update snapshots for matching tests | `./scripts/tests.sh PATTERN --update`                |
| Create a new test                   | `just new-test tests/run/dir/name.krb`               |
| Unit tests (C, `unit/`)             | `just unit`                                          |
| Everything CI-equivalent            | `just verify`                                        |
| AddressSanitizer build + tests      | `just test-with-memcheck`                            |
| Run a file with the debug build     | `./build/kirby-test run file.krb`                    |
| Run a one-liner                     | `./build/kirby-test exec '@println(1 + 2);'`         |
| Show tokens / AST                   | `./build/kirby-test lex file.krb` / `parse file.krb` |
| Format changed lines `*.c`, `*.h`   | `just fmt`                                           |
| Format all `*.c`, `*.h`             | `just fmt-all`                                       |

- Test patterns match **anywhere in the path**. `print.krb` matches 10 tests.
  Include the folder (`run/print.krb`) to target one.
- Never run a bare `just test-update`. It rewrites every snapshot that differs.
  Always pass a pattern to `./scripts/tests.sh PATTERN --update`.
- `build/kirby-test` is the debug build. It prints the bytecode listing to
  stderr and runs the GC on every allocation (`DEBUG_STRESS_GC`). `build/krb`
  is the release CLI and prints neither. The tests use `kirby-test`.

## How Source Becomes Running Code

`src/main.c` `compileSource()` drives the front end. Each stage is one file.

| Stage           | File                                                                                      | Output                                         |
| --------------- | ----------------------------------------------------------------------------------------- | ---------------------------------------------- |
| Scan characters | `scanner.c`                                                                               | single tokens                                  |
| Lex             | `lexer.c`, `token.c`, `token_stream.c`                                                    | token stream                                   |
| Parse           | `parser.c` → `ast.c`/`ast.h`                                                              | AST nodes (freed together by `astFreeAll`)     |
| Typecheck       | `typecheck.c`, `types.c`, `definite_assignment.c`, `native_signatures.c`, `number_kind.c` | errors, or nothing                             |
| Compile         | `compiler.c` → `compiled_unit.c`                                                          | `CompiledUnit`: plain C data, no GC objects    |
| Load            | `loader.c`                                                                                | `ObjFunction` and other heap objects in the VM |
| Run             | `vm.c`, `number_ops.c`, `native.c`, `asserts.c`                                           | program output                                 |

Other important files:

- `opcode.h` / `opcode.c`: the instruction set and the `opInfo` table (operand
  bytes, stack effect). `debug.c` prints the bytecode listing.
- `object.c`, `value.c`, `gc.c`: runtime values, heap objects, and the
  collector.
- `unit_bytes.c`, `packaged_program.c`, `runtime.c`: the byte form of compiled
  code and `krb build`. `krb-runtime` is the VM without the compiler.
- `stdlib/stdlib.krb`: the standard library, written in Kirby. It is embedded
  in the binary at build time by `scripts/generate_stdlib_c.sh`.
- `VERSION.txt`: the version. `build/generated/version.c` is generated from it.
- `CMakeLists.txt`: a new `src/*.c` file must be added to `KIRBY_SOURCES` (and
  to `KIRBY_RUNTIME_SOURCES` if the VM needs it at run time). A new `unit/*.c`
  file needs its own `add_executable` + `add_test` block under `BUILD_TESTS`.

## Tests

E2E tests are file based snapshots. Full details are in `tests/README.md`.

- A test is a `name.krb.argv` file (arguments for `krb`, one per line). It
  usually sits next to `name.krb`, the program it runs (`$file`).
- Snapshots: `.out` (stdout), `.err` (stderr, which holds the bytecode listing
  for successful runs), `.exit` (exit code).
- Optional: `.in` (stdin), `.env` (environment, can `cd`).
- Error tests go in `tests/run/errors/` or next to the feature
  (`native_fn_<name>_call_too_many_args.krb`).
- After `--update`, run `git status` and confirm that only the snapshots you
  expect changed. Read every new snapshot. A snapshot is only correct if you
  would have written the same output by hand.
- Unit tests in `unit/` use plain `assert()` and are run by `ctest`. Use them
  for C helpers that E2E tests cannot reach directly.

Exit codes: `0` ok, `64` usage error, `65` compile or type error, `70` runtime
error, `71` OS/file error (`src/common.h`).

## C Conventions

- Format: LLVM clang-format style (`.clang-format`). Use `just fmt` to format
  only the lines you changed. Do not reformat whole files.
- Two space indentation, `PascalCase` types, `UPPER_CASE` macros and enum
  values. Functions are mostly `camelCase` with a module prefix (`typchk*`,
  `cu*`, `daa*`, `sb_*`), but `parser.c` uses `snake_case`. Match the file.
- Anything allocated on the GC heap is unsafe until it is reachable. If you
  allocate again while holding a new object, push it with `pushOnStack()` first
  and pop it after (see `src/native.c`). The debug build stresses the GC, so
  missing protection shows up as random crashes in tests.
- Report errors with the helper for that stage so the `[line N] Error at '...'`
  format stays the same: `parse_error*` (parser), `typchkErrorAtToken*`
  (typechecker), `compilerErrorAt*` (compiler), `runtimeError(vm, ...)` (VM and
  natives).

## Docs To Update With A Change

- `docs/CHANGELOG.md`: add a bullet under `## Next` for every user visible
  change.
- `book/src/`: the user guide. `reference/` holds `builtin-functions.md`,
  `opcodes.md`, `tokens.md`, `ast.md`. Update the page that describes what you
  changed.
- `docs/TYPES.md` for type system changes.
- `vsc/`: VS Code extension (`hovers/@name.md`, `snippets.json`).

## Workflows

Step by step guides are in `.claude/skills/`. Each `SKILL.md` is plain markdown
and works as a checklist for any agent:

- `kirby-tdd`: write a snapshot test first, then implement.
- `add-native-function`: every file a new `@native` touches.
- `add-language-feature`: syntax, types, opcodes, through the whole pipeline.
- `debug-kirby`: inspect tokens, AST, bytecode, traces, and memory errors.
- `kirby-proposal`: edit the design proposals in `kirbylang/proposals`.

## Related Repository

Design proposals live in `https://github.com/kirbylang/proposals`
(`proposals/<name>/PROPOSAL.md`). Read the matching proposal before you
implement a planned feature. The implementation, not the proposal, is the
source of truth for current behavior.
