---
name: kirby-tdd
description: Write a failing Kirby snapshot test first, then implement and update only that test's snapshots. Use for any change to Kirby's behavior, syntax, errors, or output.
---

# Test-Driven Changes In Kirby

Kirby's E2E tests compare a program's stdout, stderr, and exit code with saved
snapshot files. Follow these steps in order. Do not write implementation code
before step 3.

## 1. Find Where The Test Belongs

- Look in `tests/run/<feature>/` for a folder that matches (`strings/`,
  `structs/`, `native_functions/`, `u8/` ...). Error cases go in
  `tests/run/errors/` or next to the feature.
- Read two or three nearby tests to copy their naming and style.
- CLI behavior (`exec`, `repl`, `build`, `config`, `example`) has its own
  folders in `tests/`.

## 2. Create The Test

See the `kirby-snapshot-tests` skill for what goes inside it.

```shell
just new-test tests/run/strings/str_reverse.krb
```

This creates `str_reverse.krb` and `str_reverse.krb.argv` (`run` / `$file`).
Write the smallest program that shows the behavior. Print results with
`@println(...)` so they land in `.out`.

Other inputs, when needed: `.in` (stdin), `.env` (environment variables; can
`cd tests/fixtures/project`). Change `.argv` to test other subcommands. See
`tests/README.md`.

## 3. See It Fail

```shell
just build
./scripts/tests.sh run/strings/str_reverse.krb --update
cat tests/run/strings/str_reverse.krb.{out,err,exit}
```

The first `--update` records the **current** behavior. It should show the bug
or the missing feature (for example, a compile error and exit `65`). If it
already shows the behavior you want, the test does not test your change.
Rewrite it.

## 4. Implement

Make the smallest change that makes the test pass. For multi-stage changes, see
the `kirby-add-language-feature` or `kirby-add-native-function` skills.

## 5. Update And Review The Snapshots

```shell
just build
./scripts/tests.sh run/strings/str_reverse.krb --update
git status --short tests/
git diff tests/
```

- Use a pattern that matches only your test(s). Patterns match any part of
  the path. Never run `just test-update` with no pattern.
- Read `.out`, `.err`, and `.exit`. For a successful run, `.err` holds the
  bytecode listing. Check that the instructions make sense, not just that the
  file exists.
- Only the snapshots you meant to change should appear in `git status`. If a
  change to the compiler legitimately changes the bytecode of other tests,
  look at a few of those diffs and say why they changed.

## 6. Run Everything

```shell
just test       # all E2E tests
just unit       # if you touched a C helper with unit tests
```

Read every compiler warning in the build output as well, not only the errors.

Before you call the work done, also add a `docs/CHANGELOG.md` entry under
`## Next` if users can see the change.
