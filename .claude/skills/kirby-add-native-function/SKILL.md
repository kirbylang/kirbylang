---
name: add-native-function
description: Add or change a Kirby built-in native function (an @name function implemented in C), including its type signature, tests, docs, and VS Code hover. Use when asked for a new @function or to change an existing one.
---

# Add A Native Function

Native functions are C functions the VM calls by name, such as `@strTrim(s)`.
Names always start with `@`. The example below adds `@strReverse(s)`.

## Checklist

1. **Tests first** (see the `kirby-tdd` skill). In
   `tests/run/native_functions/` create, following the existing names:
   - `native_fn_str_reverse_call.krb`: normal use, prints results
   - `native_fn_str_reverse_call_no_args.krb`
   - `native_fn_str_reverse_call_too_many_args.krb`
   - `native_fn_str_reverse_call_arg_type_mismatch.krb`
   - Edge cases: empty string, bounds, fractional indexes, and so on.

2. **Implement** in `src/native.c`:

   ```c
   static Value strReverseNative(VM *vm, int argCount, Value *args) {
     assertArgCount(vm, "@strReverse", 1, argCount);
     assertArgIsString(vm, "@strReverse", args, 0);
     ...
   }
   ```

   - Check every argument with the `assertArg*` helpers in `src/asserts.h`.
     Use `assertArgIsAnyNumber` unless the function only makes sense for one
     number kind.
   - Return `NIL_VAL` for "no value". Build strings with
     `copyString(vm->gc, ...)` or `takeString`.
   - If you allocate a heap object and then allocate again, protect the
     first one with `pushOnStack(...)` and `popFromStack()` after
     (search `Protect from GC` in `native.c`).

3. **Register** it in the `nativeDefinitions[]` table at the end of
   `src/native.c`: `{"@strReverse", strReverseNative},`

4. **Type signature** (required: `just unit` fails without one) in
   `src/native_signatures.c` `nativeSignatures[]`:
   `{"@strReverse", {NATIVE_STRING}, 1, NATIVE_STRING},`
   - Types available: `NATIVE_UNIT`, `NATIVE_BOOL`, `NATIVE_STRING`,
     `NATIVE_F64`, `NATIVE_NUMBER` (any number kind), `NATIVE_LIST`.
   - At most `NATIVE_SIGNATURE_MAX_PARAMS` (2) parameters.
   - If the type cannot be written yet, do not add a signature. Instead add
     the name to the matching list at the top of `unit/native_signatures.c`:
     `awaitingGenerics` (needs generic types), `awaitingOptionType` (sometimes
     returns nothing), or `awaitingMoreParams` (more than 2 params). The unit
     test checks that every native is either signed or on a list, but not
     both. Unsigned natives are only checked at run time.
   - With a signature, wrong argument counts and types fail at compile time
     (exit `65`). Without one they fail at run time (exit `70`). The `.err`
     and `.exit` snapshots show which one happened.
   - Value constraints the typechecker can check on literals (such as
     "non-negative") go in `nativeArgConstraints[]`.

5. **Docs**:
   - `book/src/reference/builtin-functions.md`: a `### \`@strReverse\``section in the right group, with one sentence and a`kirby` example.
   - `vsc/hovers/@strReverse.md`: the same text and example, ending with a
     link to the book anchor (copy the format of `vsc/hovers/@now.md`).
   - `vsc/snippets.json`: a `"Native: @strReverse"` entry.
   - `docs/CHANGELOG.md`: a bullet under `## Next`.
   - Syntax highlighting needs no change (the grammar matches any `@name`).

6. **Verify**: `./scripts/tests.sh native_fn_str_reverse --update`, review the
   snapshots, then `just check` and `just unit`.

## Changing An Existing Native

Search the name in the files above: `rg -n '"@strTrim"'`. Update every
table it appears in, then the tests and docs. If the type of an argument
changes, update both the `assertArg*` call and the signature.
