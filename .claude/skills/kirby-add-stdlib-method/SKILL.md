---
name: kirby-add-stdlib-method
description: Add or change a standard library method written in Kirby in stdlib/stdlib.krb, with its tests and docs. Use for methods on primitives, lists, arrays or stdlib structs.
---

# Add A Standard Library Method

For a new `@function` written in C, use `kirby-add-native-function`.

## Before writing

- Read the matching `impl` block in `stdlib/stdlib.krb`, such as `impl string`,
  `impl[T] [T]` or `impl[T, const N] [T; N]`, and follow its style.
- Settle what happens at the edges: empty, one item, not found, out of range. If
  the choice affects what callers see and nothing decides it, ask.
- Check which types need the method. Number kinds and lists versus arrays are
  separate blocks: add and test every one the method belongs on.
- Check the language can express it. A method that calls a trait method on an
  item type needs a bound, which may not work for every type yet. Try it.

## Steps

1. **Tests first** (`kirby-tdd`, `kirby-snapshot-tests`), in the folder for the
   type, such as `tests/run/lists/` or `tests/run/primitive_methods/`. Cover
   normal use, each edge, each error, and each type that gets the method.
2. **Write the method** with `pub` and a one line comment saying what it returns.
3. **Build** with `just build`. The standard library is embedded in the binary,
   so edits do nothing until you rebuild.
4. **Check snapshots.** Run all tests. Run time errors raised inside the standard
   library print its line numbers, and new methods can change bytecode listings.
   Added lines shift everything below them. Explain each changed snapshot before
   updating it.
5. **Docs:**
   - `book/src/reference/standard-library.md`
   - `book/src/basics.md` and `docs/TYPES.md`, where they list the type's methods
   - `docs/CHANGELOG.md` under `## Next`
   - `vsc/`, if it lists or completes the method
6. **Verify** with `just verify`.

If the script reports `Too many constants in one chunk.`, the standard library
has outgrown a compiler limit. Tell the user before working around it.
