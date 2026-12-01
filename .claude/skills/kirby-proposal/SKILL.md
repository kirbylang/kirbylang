---
name: kirby-proposal
description: Create or update a Kirby design proposal in the kirbylang/proposals repo, delivered as a git patch. Use when asked to draft, revise, or reconcile language proposals or check one against the implementation.
---

# Kirby Proposals

Design proposals live in a separate repository:
`https://github.com/kirbylang/proposals`. Each one is
`proposals/<kebab-name>/PROPOSAL.md`. The index is `proposals/README.md`,
grouped by category.

Two other documents sit beside the proposals:

- `ROADMAP.md`: what each category means, and the order proposals have to be
  built in.
- `decisions/`: decision records, why a choice that affects more than one
  proposal was made. Use the `kirby-decision` skill to write one.

## Categories

Every draft proposal has `category` in its frontmatter:

- `epic`: must do. Large language or toolchain changes.
- `feature`: nice to have. Syntax and built-in types.
- `tooling`: standalone tools. May need other proposals; nothing needs them.
- `experimental`: exploring an idea. Its effects stay inside it.

The table in `ROADMAP.md` says which category may need which. Two rules to
enforce:

- Nothing may need an `experimental` proposal. Do not edit other proposals
  to account for an experimental one; note the interaction inside the
  experimental proposal only. If something comes to need it, ask the user to
  move it to another category first.
- Nothing may need a `tooling` proposal.

Ask the user for the category of a new proposal. Do not guess it.

## Rules

- Never push, to any repository. Commits are allowed only in your local
  clone. Deliver every change as a plain patch file made with `git diff`,
  which the user applies with `git apply`. If it is unclear which commit the
  patch applies to, ask. If you deliver several patches, say the order and
  check they apply in that order to a fresh clone.
- Proposals depend on each other (for example `generic-types`, `tuples`,
  `tuple-structs`, `destructuring`, `pattern-matching`, `enums`). When you
  change one, search the others for the same feature names, syntax, and links,
  and update every proposal that is affected in the same patch.
- Read `ROADMAP.md` before changing a proposal, to see what it touches.
- Do not contradict a decision record. Read the records a proposal links to
  before changing that part. If a change would go against one, stop and tell
  the user: changing the decision needs a new record that supersedes it.
- Follow `PROPOSAL_TEMPLATE.md`: frontmatter (`status`, `category`,
  `created`, `from_commit`), "does" means current behavior and "should/will"
  means proposed behavior, `c`/`kirby`/`diff` code blocks, link references,
  and numbered questions.
- Set `from_commit` to the kirbylang commit you checked the proposal against
  (`git -C kirbylang rev-parse --short HEAD`).
- Use plain, simple English and define any term that is not obvious in the
  Glossary.

## Workflow

1. Clone both repos side by side if needed:
   `git clone https://github.com/kirbylang/proposals.git`
2. Check the current behavior in the implementation before describing it:
   read `tests/run/**/*.krb`, `docs/CHANGELOG.md`, and the relevant `src/`
   files. Quote real C or Kirby code. Do not invent it.
3. Make the edit. Then `rg -n '<feature or syntax>' proposals/ ROADMAP.md
decisions/` to find everything else that is affected.
4. If a dependency was added, dropped, or changed, update `ROADMAP.md` in the
   same patch: the stage tables for the proposal's category, the graph, and
   "Unsettled order". Recompute stages: a proposal's stage is one more than
   the highest stage of what it needs.
5. If the edit settles a choice that affects more than one proposal, suggest
   recording it with the `kirby-decision` skill. Only record it if the user
   agrees.
6. A proposal added, closed, or moved to another category changes
   `proposals/README.md` and `ROADMAP.md` (its tables, and "Closed").
7. Check every relative link and `#anchor` in changed files resolves.
8. `git diff > ../proposal-<name>.patch`, run `git apply --check` on a fresh
   clone, and report which proposals changed and why.
