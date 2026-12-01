---
name: kirby-close-proposal
description: After a Kirby proposal or part of one is built, compare it with the implementation and patch its status, the roadmap and related proposals.
---

# Close A Proposal Or Part

Use with `kirby-proposal`, which has the writing rules and patch delivery.

## 1. Confirm what was built

Use the commit that holds the work. Run the proposal's planned tests and examples
against it, and read the changelog and new tests. List:

- built as proposed
- built differently
- not built
- built but not in the proposal

Ask the owner what happens to anything not built: it stays in this proposal,
moves to another, or is dropped. If the code disagrees with an answered question,
point it out instead of silently rewriting the answer.

## 2. Update the proposal

- Describe built behaviour as what Kirby does, with real code from the tree.
- Set `from_commit` to the commit checked.
- Set `status: Closed` only when nothing remains in it. If parts remain, keep
  `Draft` and say what is left.
- Record the outcome, following `PROPOSAL_TEMPLATE.md` and the most recently
  closed proposals.

## 3. Update everything that mentions it

- `ROADMAP.md`: mark built parts `Done` with the PR or commit link, change rows
  that were waiting on them to `Ready` when everything they need is done, and
  check the graph, current focus and closed list.
- `proposals/README.md`: move a closed proposal to the closed list.
- Search all proposals and decision records for its features, syntax and links.
  Statements such as "does not exist yet" are now wrong.
- Check relative links and anchors in changed files.

## 4. Deliver

One patch. Report what changed status, what differs from the proposal and what is
left.
