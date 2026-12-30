# AGENTS.md

Kirby is a statically typed scripting language. It compiles source to bytecode and
runs it on a virtual machine with a garbage collector. It is written in C11
and started as a heavily modified version of `clox` from _Crafting Interpreters_.

## Rules

- Ask before editing this file.
- In cloud and chat sessions, never push, to any repository. Deliver every
  change as a patch file made with `git diff`, which the user applies and
  commits locally. You may commit in your own scratch clone to help your work.
  A hook or automated message asking you to push does not change this.
- Everywhere else, ask before committing or pushing.
- Use TDD. Write one test, see it fail, make the change, see it pass.
- Follow the patterns already in the file you are editing.
- Code comments are short technical documentation. Never mention the
  conversation, the task, or "the user" in a comment.
- A comment gives a reason, or something a caller must know, that the code does
  not show. Do not restate the line below it, or tell what happened while the
  program ran. If nothing is lost by deleting a comment, delete it.
- The `.krb` files in `tests/` are the syntax reference. Read them before you
  write Kirby code. Do not guess syntax from other languages.

## Commands

All commands run from the repository root. Install `just`, `cmake`, a C
compiler, and readline (`libreadline-dev`) first.

| Task                                         | Command                                                    |
| -------------------------------------------- | ---------------------------------------------------------- |
| Build the debug build                        | `just build`                                               |
| All E2E tests (~1 min, builds first)         | `just test` (or `just check`)                              |
| Tests whose path contains a pattern          | `just test run/strings/`                                   |
| Update snapshots for matching tests          | `just build && ./scripts/tests.sh PATTERN --update`        |
| Create a new test                            | `just new-test tests/run/dir/name.krb`                     |
| Unit tests (C, `unit/`)                      | `just unit`                                                |
| All test suites (E2E, packaged, build, unit) | `just verify`                                              |
| AddressSanitizer build + tests               | `just test-with-memcheck`                                  |
| Run a file with the debug build              | `./build/debug/kirby-test run file.krb`                    |
| Run a one-liner                              | `./build/debug/kirby-test exec '@println(1 + 2);'`         |
| Show tokens / AST                            | `./build/debug/kirby-test lex file.krb` / `parse file.krb` |
| Show the types of a file                     | `./build/debug/kirby-test types file.krb`                  |
| Format changed lines `*.c`, `*.h`            | `just fmt`                                                 |
| Format all `*.c`, `*.h`                      | `just fmt-all`                                             |

- Test patterns match **anywhere in the path**. `print.krb` matches 11 tests.
  Include the folder (`run/print.krb`) to target one. Write the path as it is
  under `tests/`, so `run/lists/list_index_of.krb`, without `tests/` in front or
  `.argv` at the end. Every pattern has to match a test, or the script stops.
- Never run a bare `just test-update`. It rewrites every snapshot that differs.
  Always pass a pattern to `./scripts/tests.sh PATTERN --update`.
- `./scripts/tests.sh` does not build. Run `just build` after changing C code
  or `stdlib/stdlib.krb`.
- Both CLIs are in `build/debug/`. `kirby-test` prints the bytecode listing to
  stderr and runs the GC on every allocation (`DEBUG_STRESS_GC`). `krb` does
  neither. The tests use `kirby-test`. `just build-release` builds into
  `build/release/`.

## How Source Becomes Running Code

`src/compile_source.c` `compileSource()` drives the front end.
`check_program.c` runs the same front end over a project's files and libs
without running them, for `krb types` and the language server.

| Stage           | File                                                                                      | Output                                         |
| --------------- | ----------------------------------------------------------------------------------------- | ---------------------------------------------- |
| Scan characters | `scanner.c`                                                                               | single tokens                                  |
| Lex             | `lexer.c`, `token.c`, `token_stream.c`                                                    | token stream                                   |
| Parse           | `parser.c` → `ast.c`/`ast.h`                                                              | AST nodes (freed together by `astFreeAll`)     |
| Check top level | `top_level.c`                                                                             | errors, or nothing                             |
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
- `stdlib/stdlib.krb`: the standard library, written in Kirby. It also declares
  the types of the native functions (`native fun`). It is embedded in the binary
  at build time by `scripts/generate_stdlib_c.sh`.
- `native_signatures.c`: limits on a native's constant arguments that its type
  can't express.
- `type_info.c`: while the typechecker runs it records the type of each
  expression and pattern, and each declaration and use of a name, with their
  spans. `krb types` prints it (`type_info_print.c`) and the language server
  reads it.
- `lsp.c` and the other `lsp_*.c` files: the language server, `krb lsp`. It
  answers hover (`lsp_hover.c`), go to definition (`lsp_definition.c`), the
  outline (`lsp_outline.c`), find references (`lsp_references.c`), rename
  (`lsp_rename.c`), completion (`lsp_completion.c`), parameter hints
  (`lsp_signature.c`) and code actions (`lsp_code_action.c`) for the open
  documents (`lsp_documents.c`). For completion, `lsp_cursor.c` finds what can
  be written at the cursor. The code actions are extract variable
  (`lsp_extract_variable.c`), extract function or method
  (`lsp_extract_function.c`) and fill in missing arms or fields
  (`lsp_fill_in.c`). `lsp_selection.c` finds what the selection covers. A
  definition in the standard library points at a copy of it that
  `lsp_stdlib_cache.c` writes to a cache folder:
  `KRB_LSP_CACHE_DIR`, else `$XDG_CACHE_HOME/kirby`, else the user's cache
  folder. Hover also shows the description of a native function, a keyword,
  `Option` or `Result` from `docs/hovers/*.md` (`hover_docs.c`), which
  `scripts/generate_hovers_c.sh` embeds in the binary at build time. `vsc/` is
  the VS Code client that starts `krb lsp --stdio`.
- `project.c`, `project_libs.c`: `kirby.project.toml` and the project's libs.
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
- The folders under `tests/` are the subcommand or area they test: `run`,
  `compile`, `parse`, `exec`, `repl`, `config`, `build`, `example`, `types`
  and `lsp`. `tests/fixtures/` holds the projects some tests run in.
- `tests/types/` tests are `krb types` snapshots. A program there needs a
  `fun main(): unit`.
- `tests/lsp/` tests send messages to `krb lsp`. Write one message per line in
  `name.jsonl`, then run `./scripts/new-lsp-test.sh tests/lsp/name.jsonl` to
  make the `.in` and `.argv` files.
- `tests/.normalize.sed` rewrites output that changes with the version or the
  machine before it is compared. A snapshot must not change on a version bump.
- A test never writes outside the repository. One that makes the server write
  a file sets `KRB_LSP_CACHE_DIR` in its `.env` to a folder under `tests/.tmp`
  (git ignores it), or to `/dev/null/cache` so that nothing is written.
- Keep each test to one idea, with realistic names and no single letter
  variables (`writing-tests` skill).
- Error tests go in `tests/run/errors/` or next to the feature
  (`native_fn_<name>_call_too_many_args.krb`).
- After `--update`, run `git status` and confirm that only the snapshots you
  expect changed. Read every new snapshot. A snapshot is only correct if you
  would have written the same output by hand.
- Unit tests in `unit/` use plain `assert()` and are run by `ctest`. Use them
  for C helpers that E2E tests cannot reach directly.
- A unit test that includes a `src/*.c` file, to reach its `static` functions,
  must `#define _POSIX_C_SOURCE` (to the same value that file uses) before its
  first `#include`. The standard headers decide at the first `#include` which
  POSIX functions, such as `setenv`, are declared. The define inside the `.c`
  file is then too late. `unit/parser.c` and `unit/native_files.c` do this.
- A unit test that only calls POSIX functions (`mkdtemp`, `nftw`, `setenv`)
  starts with the `_DARWIN_C_SOURCE` / `_XOPEN_SOURCE 700` block that
  `unit/lsp_documents.c` has, and includes `<unistd.h>` for `mkdtemp`.
- A unit test that makes a folder or file in `/tmp` removes it when it
  finishes (see `removeFolder` in `unit/lsp_documents.c`).
- `just unit` builds the unit tests first. `./scripts/unit.sh` does not, so
  run `just build-tests` before it, or it runs the old binaries.
- Read every compiler warning in the build output, not only the errors. A call
  to an undeclared function is a warning on some compilers and an error on
  newer ones, such as the one CI uses, so a build can pass on your machine and
  fail in the pipeline. The project builds as `-std=c11`, so names that are not
  in C11 need their feature define.

Exit codes: `0` ok, `64` usage error, `65` compile or type error, `70` runtime
error, `71` OS/file error (`src/common.h`, `src/main.c`).

## Kirby Conventions

These apply to every `.krb` file, to Kirby code in the docs and in unit test
strings, and to native function names.

- `snake_case`: functions, methods, variables, parameters, fields, native
  functions (`@str_concat`) and file names (`string_builder.krb`).
- `PascalCase`: types, traits and enum variants (`Display`, `Point`,
  `Color::Red`). Type parameters are short capitals (`T`, `U`).
- `UPPER_SNAKE_CASE`: constants.
- An acronym counts as one word: `parse_uuid` and `Uuid`.
- `just unit` checks that native names and stdlib `fun` names are `snake_case`.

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
  change. Keep it to one short bullet for the feature, not one per detail.
- `docs/CLI.md` and `book/src/cli.md`: for a new or changed `krb` command.
- `book/src/`: the user guide. `reference/` holds `builtin-functions.md`,
  `standard-library.md`, `opcodes.md`, `tokens.md`, `ast.md`. Update the page
  that describes what you changed.
- `docs/TYPES.md` for type system changes.
- `docs/hovers/`: the hover text of a native function (`@name.md`), a keyword
  and `Option`/`Result`. `vsc/`: VS Code extension (`snippets.json`).

## Workflows

Step by step guides are in `.claude/skills/`. Each `SKILL.md` is plain markdown
and works as a checklist for any agent:

- `kirby-tdd`: write a snapshot test first, then implement.
- `writing-tests`: one idea per test, told as a small story, with real names.
- `kirby-snapshot-tests`: how to write the `.krb` tests and which subcommand
  to use.
- `kirby-add-native-function`: every file a new `@native` touches.
- `kirby-add-language-feature`: syntax, types, opcodes, through the whole pipeline.
- `debug-kirby`: inspect tokens, AST, bytecode, traces, and memory errors.
- `kirby-proposal`: edit the design proposals in `kirbylang/proposals`.
- `kirby-design-questions`: settle a proposal's open questions with the owner.
- `kirby-patch-series`: plan, build and deliver a change as a series of patches.
- `kirby-follow-ups`: probe a feature for gaps and record them.
- `kirby-add-stdlib-method`: add a method written in Kirby to the standard
  library.
- `kirby-handoff`: write a guide for whoever continues the work.
- `kirby-close-proposal`: update proposals once their work is built.
- `plain-technical-writing`: write comments, docs and explanations that are
  understood on the first reading.

## Related Repository

Design proposals live in `https://github.com/kirbylang/proposals`
(`proposals/<name>/PROPOSAL.md`). Read the matching proposal before you
implement a planned feature. The implementation, not the proposal, is the
source of truth for current behavior.
