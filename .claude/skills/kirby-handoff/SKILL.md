---
name: kirby-handoff
description: Write a hand-off guide so a new session or developer can continue Kirby work, with the current state, next steps, decisions and checked claims.
---

# Write A Hand-Off Guide

The reader has none of this conversation. Write what they need to continue
without guessing.

## Gather

Check the current state instead of relying on memory:

- the branch and commit for each repo, and uncommitted changes
- patches delivered, in order, and which the owner has applied. Ask if unsure
- test results on that exact state

## Contents

1. **What this was checked against**: commits, patches and the date.
2. **Where things stand**: done, in progress and not started.
3. **What to do next**: ordered patches, each with tests, files, functions and
   risks (see `kirby-patch-series`).
4. **Decisions**: made, and open with what each blocks. Name each by its subject.
5. **How to work here**: only rules that are not already in `AGENTS.md` or a
   skill. Link to those. If a rule will keep applying, suggest adding it there.
6. **Code notes**: what the next change touches, and traps found.
7. **Not verified**: everything assumed or inferred.
8. **Sources**: links used.

Mark claims as **verified** (read or run), **inferred** or **open**. Refer to
code by function and file, since line numbers move. Define project terms once.

## Finish

Check commands and examples by running them. Save the guide as a Project doc when
a Project is attached; otherwise send it as a file. If it replaces an older
guide, say so, so nobody follows stale steps.
