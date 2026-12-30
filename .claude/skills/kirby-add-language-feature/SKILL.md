---
name: kirby-add-language-feature
description: Implement Kirby syntax or semantics through the whole pipeline (token, scanner, parser, AST, typechecker, compiler, opcode, VM) plus docs. Use for new keywords, operators, expressions, statements, types, or opcodes.
---

# Add A Language Feature

A feature usually passes through every stage in order. Work stage by stage. Run
the new test after each one, so a failure points at one stage. The `as` cast
(commit `47a4cc0`, "Implement u8 number type + casting") is a complete example
to copy: run `git show 47a4cc0 --stat`.

Before starting:

- Read the matching proposal in `kirbylang/proposals`, if there is one.
- Read nearby `tests/run/**/*.krb` for the current syntax.
- Write the tests first (`kirby-tdd` skill). Include at least one success
  case and one error case for each new error message.

## Stages

Do only the stages your feature needs.

1. **Token** – `src/token.h` (add `TOKEN_*`) and `src/token.c`
   (`tokenTypeToString` case). Keywords are matched in `src/scanner.c`
   (`checkKeyword` trie). Check with `./build/debug/kirby-test lex file.krb`.
   Document it in `book/src/reference/tokens.md`.

2. **AST** – `src/ast.h` (add `NODE_*` and its struct to the node union),
   `src/ast.c` (allocation and the `printNode` case used by `krb parse`).
   Document it in `book/src/reference/ast.md`.

3. **Parser** – `src/parser.c`. Expressions go in the Pratt `rules[]` table
   (`[TOKEN_AS] = {NULL, cast_, PREC_TERM}`). Statements go in the statement
   functions. Use `parse_error*` for errors. Check with
   `./build/debug/kirby-test parse file.krb`.

4. **Typechecker** – `src/typecheck.c`: a case in `typchkInfer` (expressions)
   or `typchkCheckStmt` (statements). New types go in `src/types.c`/`types.h`.
   Use `typchkErrorAtToken*`. Type errors exit `65`. Update `docs/TYPES.md`
   if the type rules change.

5. **Compiler** – `src/compiler.c` `compileExpr` / statement compile functions.
   The compiler writes a `CompiledUnit` (plain C data). It does not create
   GC objects. New constant kinds also need `src/loader.c` (turns constants
   into runtime values) and `src/unit_bytes.c` (byte form; bump
   `UNIT_BYTES_FORMAT_VERSION` in `unit_bytes.h` when the layout changes).

6. **Opcode** (only if no existing instruction fits; prefer reusing one).
   Add all of these together:
   - `src/opcode.h`: append before `OP_COUNT` with a `// N` comment. Never
     renumber existing opcodes.
   - `src/opcode.c` `opInfos[]`: `{isKnownOp, operandBytes, stackEffect,
countOperand, perCount}`. The compiler uses it to track stack height, so
     a wrong `stackEffect` breaks locals later in the function.
     `unit/opcode.c` fails if the entry is missing.
   - `src/debug.c`: a disassembly case. Tests snapshot this output.
   - `src/vm.c`: the `case OP_*` in the run loop.
   - `book/src/reference/opcodes.md`.

   Give an instruction a fixed length if you can. `opInfos` can't describe one
   whose length varies, such as `OP_CLOSURE`. That needs its own case in
   `countEmittedCode` in `src/compiler.c`, which finds where the next
   instruction starts, as well as in `src/debug.c` and `src/vm.c`.

7. **Runtime** – `src/vm.c`, `src/number_ops.c`, `src/object.c`, `src/value.c`.
   Use `runtimeError(vm, ...)` for errors (exit `70`). Protect new heap objects
   from the GC while you allocate again.

8. **Editor support** – `vsc/syntaxes/kirby.tmLanguage.json` for new keywords
   or operators. `vsc/snippets.json` if useful.

   The language server needs more when the feature names things:
   - Record each new declaration and each use of a name in `src/typecheck.c`,
     with the span of the name as written. Hover, go to definition, find
     references and rename all read these records.
   - Give a new kind of declaration an outline entry in `src/lsp_outline.c`.
   - For completion, open a scope with `typchkBeginScopeAt` where new syntax
     declares names, and walk a new kind of node in `src/lsp_cursor.c`, which
     says what can be written in each place. A new keyword is added there too.
     Add a test to `unit/lsp_completion.c`.
   - For code actions, walk a new kind of node in `src/lsp_selection.c`, which
     finds the expression, statements or braces that a selection covers. Add a
     test to `unit/lsp_code_action.c` that extracts code written with the new
     syntax.
   - Add a `tests/lsp/` test that renames a name written with the new syntax.
     The expected edits must cover every place.
   - If one written name can mean two declarations, as in `Point { x }`, check
     how `src/lsp_rename.c` writes it out.

9. **Docs** – `book/src/basics.md` (or the right book page) for users, and
   `docs/CHANGELOG.md` under `## Next`. List new tokens, AST nodes, and opcodes
   in the changelog the way earlier entries do.

## Verify

```shell
just test           # all E2E tests
just unit           # unit tests (opcode table, typecheck, parser ...)
just test-with-memcheck   # AddressSanitizer build + E2E tests
```

A new instruction changes the `.err` bytecode listing of any test that now
compiles differently. Look at those diffs and make sure each one is expected
before updating them.
