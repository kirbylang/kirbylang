---
name: kirby-add-native-function
description: Add or change a Kirby built-in native function (an @name function implemented in C), including its type signature, tests, docs, and hover text. Use when asked for a new @function or to change an existing one.
---

# Add A Native Function

Native functions are C functions the VM calls by name, such as `@str_trim(s)`.
Names always start with `@` and are `snake_case`, and `just unit` fails on any
other name. The example below adds `@str_reverse(s)`.

## Checklist

1. **Tests first** (see the `kirby-tdd` skill). In
   `tests/run/native_functions/` create, following the existing names (`just
   new-test <path>.krb` makes the program and its `.argv` file):
   - `native_fn_str_reverse_call.krb`: normal use, prints results
   - `native_fn_str_reverse_call_no_args.krb`
   - `native_fn_str_reverse_call_too_many_args.krb`
   - `native_fn_str_reverse_call_arg_type_mismatch.krb`
   - Edge cases: empty string, bounds, fractional indexes, and so on.

2. **Implement** in `src/native.c`:

   ```c
   static Value strReverseNative(VM *vm, int argCount, Value *args) {
     assertArgCount(vm, "@str_reverse", 1, argCount);
     assertArgIsString(vm, "@str_reverse", args, 0);
     ...
   }
   ```

   - Check every argument with the `assertArg*` helpers in `src/asserts.h`.
     `assertArgIsNumber` accepts any number kind, and `numberArg(value)` reads
     the number as a `double`.
   - Return `UNIT_VAL` for "no value". Build strings with
     `copyString(vm->gc, ...)` or `takeString`.
   - If you allocate a heap object and then allocate again, protect the
     first one with `pushOnStack(...)` and `popFromStack()` after
     (search `Protect from GC` in `native.c`).

3. **Register** it in the `nativeDefinitions[]` table at the end of
   `src/native.c`: `{"@str_reverse", strReverseNative},`

4. **Declare the type** (required: `just unit` fails without it) in
   `stdlib/stdlib.krb`:
   `native fun @str_reverse(text: string): string;`
   - The declarations are in alphabetical order.
   - Any Kirby type works, including type parameters such as
     `native fun @list_pop[T](list: [T]): T;`. An array length is a `const`
     parameter:
     `native fun @arr_copy[T, const N](array: [T; N]): [T; N];`
   - `number` (any number kind) and `integer` (any integer kind) can only be
     used in a native declaration.
   - If the type cannot be written yet, do not declare it. Instead add the
     name to a list at the top of `unit/native_signatures.c`:
     `awaitingAnyTypeSignature` (takes a value of any type) or
     `awaitingOptionType` (sometimes returns nothing). The unit test checks
     that every native is either declared or on a list, but not both.
   - With a declaration, wrong argument counts and types fail at compile time
     (exit `65`). Without one they fail at run time (exit `70`). The `.err`
     and `.exit` snapshots show which one happened.
   - A limit on a constant argument that the type can't express (such as
     "non-negative") goes in `nativeArgConstraints[]` in
     `src/native_signatures.c`.
   - To call it as a method, such as `text.reverse()`, also add a method to
     the type's `impl` block in `stdlib/stdlib.krb`, as in
     `pub fun len(self): i64 = @str_len(self);`.

5. **Docs**:
   - `book/src/reference/builtin-functions.md`: a ``### `@str_reverse` ``
     section in the right group, with a short description and a `kirby`
     example.
   - `docs/hovers/@str_reverse.md`, in the format of `docs/hovers/@now.md`:
     the same description, the example under `## Usage`, and the book link
     under `## Reference`. Do not write the signature: the language server
     shows it from the declaration. The file is built into `krb`, and
     `unit/hover_docs.c` fails when a declared native has no file.
   - If you added a method, list it in
     `book/src/reference/standard-library.md`, `book/src/basics.md` and
     `docs/TYPES.md`.
   - `vsc/snippets.json`: a `"Native: @str_reverse"` entry.
   - `docs/CHANGELOG.md`: a bullet under `## Next`.
   - Syntax highlighting needs no change (the grammar matches any `@name`).

6. **Verify**: `./scripts/tests.sh native_fn_str_reverse --update`, review the
   snapshots, then `just check` and `just unit`. Read every compiler warning in
   the build output. An undeclared function is only a warning on some
   compilers and an error on newer ones, so it can pass locally and fail in CI.
   A unit test that includes `src/native.c` to reach a `static` helper must
   start with `#define _POSIX_C_SOURCE` (see `unit/native_files.c`).

## Changing An Existing Native

Search for the name: `rg -n '@str_trim'`. Update every place it appears, then
the tests and docs. If the type of an argument changes, update both the
`assertArg*` call and the declaration in `stdlib/stdlib.krb`.
