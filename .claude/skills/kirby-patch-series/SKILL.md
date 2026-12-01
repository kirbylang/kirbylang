---
name: "kirby-patch-series"
description: "Plan a Kirby proposal part or large change as an ordered series of patches, then build, verify and deliver them one at a time."
---

# Build A Change As A Series Of Patches

## Plan

Read the proposal and the code it touches. Check the branch has the work this
depends on. If a needed decision is open, ask (see `kirby-design-questions`).

For each patch, in order, write:

- a name saying what it does, such as `parse-enum-declarations`, never "patch A"
- the tests to write, covering success, errors and limits
- the files and functions to change
- decisions it is blocked on, and risks

Each patch must build, pass the tests and make sense alone. Mark claims about the
code as verified, inferred or open.

## Build one patch

- Use `kirby-tdd`, one test at a time, with `kirby-snapshot-tests` for the tests.
  Use the language feature or native function skill where it applies.
- Cover every case, not a sample. If there are ten number kinds, handle and test
  ten.
- Fix a limit or caveat you find, if it is within the patch, instead of only
  noting it.
- Update the changelog, book, `docs/TYPES.md` and editor support in the same
  patch as the behaviour.

## Verify

```shell
just fmt
just verify
just test-with-memcheck
```

Review every changed snapshot. Never run a bare `just test-update`.

## Deliver

- Never push in cloud or chat sessions (see `AGENTS.md`). Commit only in your
  own scratch clone, to separate one patch from the next.
- Make each patch with `git diff` between those commits, including new files.
- On a clean checkout of the base, run `git apply --check` and apply the patches
  in order.
- Never regenerate a patch the owner has applied. A fix is a new patch. If the
  branch has moved, re-check against it first.
- Report the base commit, the order, what each patch does, test results, choices
  you made and anything still open.
