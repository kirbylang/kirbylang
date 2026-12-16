# Mutants

A mutant is a deliberate bug. `./scripts/mutate.sh FILE` applies each mutant in
`FILE`, builds, and runs the tests. If no test fails, the changed code is not
tested, or the change does nothing.

```shell
./scripts/mutate.sh scripts/mutants/natives.txt
./scripts/mutate.sh --only "pop" scripts/mutants/natives.txt
```

The files a mutant changes must have no uncommitted changes. The script puts
each file back after its mutant, and also when it is stopped.

## Format

```text
# A comment, before the first mutant

=== pop does not remove
file: src/native.c
tests: list_pop native_fn_list_pop
--- old
  list->count--;

  return optionSome(vm, value);
--- new
  return optionSome(vm, value);
```

- `=== name` starts a mutant and names it.
- `file:` is the file to change, from the repository root.
- `tests:` is optional. The `./scripts/tests.sh` patterns to run. Without it
  every E2E test runs. The unit tests always run.
- `--- old` is the exact text to replace, and `--- new` what replaces it. They
  run to the next marker, and blank lines at their end are ignored. The old text
  has to appear in the file exactly once.

## Results

| Result   | Meaning                                                              |
| -------- | -------------------------------------------------------------------- |
| CAUGHT   | A test failed, or a test ran past the timeout. The code is tested    |
| SURVIVED | Every test passed. Add a test, or find out why the change is a no-op |
| INVALID  | The mutant could not be applied or did not build. Fix the mutant     |

The script fails if a mutant survived or was invalid.

A bug that makes a program loop forever is CAUGHT when the test goes past the
timeout (`--timeout N`, 60 seconds by default).

A mutants file goes out of date as the code changes. A mutant whose old text is
gone shows as INVALID, so update or delete it.

## What Makes A Good Mutant

- A change a person could make by mistake: a wrong comparison, a missing step,
  an off-by-one, a check that is skipped, a result that is not used.
- One change at a time.
- A code path that a test is meant to cover. If a mutant survives, look at the
  code before writing a test: a change that cannot be seen by any program is not
  worth a test, and the code may not need to be there.
