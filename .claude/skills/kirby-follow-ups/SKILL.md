---
name: "kirby-follow-ups"
description: "Probe a new or changed Kirby feature for gaps and bugs, then record each with a repro, cause, comparison, suggested fix and open decision."
---

# Probe A Feature And Record Follow-Ups

The aim is a report the owner can act on. Don't change the repo or write patches
unless asked.

## 1. Set up

Build the commit under test with `just build`. Record the commit and any patches
applied. Keep probe programs in a scratch folder, outside `tests/`.

Read the proposal, the changelog entry and the feature's tests, so you know what
is intended and what is already covered.

## 2. Probe

Write one small program per question, and run it. Try the feature against:

- type aliases, `Self` and generic type parameters and bounds
- structs, enums, tuples, lists, arrays and every primitive and number kind
- traits and impls, including name clashes with the standard library and user names
- closures, blocks, `if` values and top level declarations
- limits: empty, one, the maximum and one past it
- `run`, `repl` (redeclaring across inputs) and `build`
- memory safety, using the AddressSanitizer build (see `debug-kirby`)

Look for programs the type checker accepts that then fail at run time, and for
behaviour that changed. To check whether something is new, run it on the commit
before the feature.

Search the tests and docs before calling behaviour a bug. It may be a tested rule.

## 3. Record

Start with what this was checked against, then an overview table: number, item,
state, decision needed, whether a prototype fix passes. Suggest an order, noting
which items depend on others.

For each item:

- **Repro**: the smallest program, with its real output. Use realistic names.
- **Cause**: the function in `src/` responsible. Use names, not line numbers.
- **What others do**: usually Rust, with a link. Say if you ran it or only read it.
- **Suggested fix**: say whether it was tried in a throwaway copy and what passed.
- **Still to do**: tests and related places the fix doesn't cover.
- **Decision needed**: only if the choice is the owner's.

Never present a guess as checked. If an earlier claim was wrong, say so.

Use plain English. Name items by what they do.

## 4. Deliver

Save the report as a Project doc, such as `<feature>-follow-ups.md`, when a
Project is attached; otherwise send it as a file. Lead the reply with the most
serious items and the decisions needed.
