---
name: kirby-decision
description: Record a Kirby design decision in the proposals repo's decisions/ folder, or supersede one, delivered as a git patch. Use when a choice affects more than one proposal or settles a proposal's question.
---

# Kirby Decisions

Decision records live in `https://github.com/kirbylang/proposals` under
`decisions/`. Each is `decisions/NNNN-short-name.md`, started from
`decisions/TEMPLATE.md`. The index is the table in `decisions/README.md`.
Read that README first: it has the rules, and they win over this skill if the
two disagree.

## When a decision is warranted

Write one when a choice affects more than one proposal, answers a proposal's
question in a way other proposals must follow, or is likely to be asked about
again. A choice that matters inside one proposal stays in that proposal's
Questions section. A choice about an `experimental` proposal stays inside it.
If unsure, ask the user.

Another situation a decision is warrented is if the user wants to backfill decisions for documentation purposes.

Only record a choice the user has made. Do not record a recommendation of
yours as a decision.

## Rules

- Never push, to any repository. Commits are allowed only in your local
  clone. Deliver the change as a plain patch file made with `git diff`, which
  the user applies with `git apply`. If it is unclear which commit the patch
  applies to, ask.
- One choice per file, about a screen long. Sections: Context, Decision,
  Options not chosen, Consequences, Affects, Link References.
- Title states the decision as a fact: "Generics are compiled by
  monomorphization", not "How to compile generics".
- "Options not chosen" lists every serious alternative with the reason it
  lost. This is the part people come back for, so never leave it thin.
- Set `from_commit` to the kirbylang commit (`git -C kirbylang rev-parse
--short HEAD`) when Context describes how Kirby works today. Check those
  claims in `src/` first. Do not invent C or Kirby code.
- Never rewrite a record's choice. Small fixes are fine (typo, broken link, a
  proposal added to Affects). To change the choice, write a new record and set
  the old one's status to `Superseded by NNNN`. Keep the old file.
- Numbers go up by one and are never reused.
- Plain, simple English, as in the proposals.

## Workflow

1. Clone the proposals repo (and kirbylang, if Context needs checking).
2. Pick the next number from `decisions/README.md`.
3. Write the record from `decisions/TEMPLATE.md`.
4. Link both ways:
   - every proposal under Affects gets a link to the record where the choice
     is described, plus a `[Decision NNNN]: ../../decisions/NNNN-name.md`
     link reference;
   - a question the record settles gets `**Status:** Answered`, and its
     Answer links to the record;
   - `rg -n '<feature or term>' proposals/ ROADMAP.md` to find mentions that
     need the link too.
5. If the decision changes what must be built before what, update
   `ROADMAP.md` (stage tables, graph, and "Unsettled order") in the same
   patch.
6. Add the record to the index table in `decisions/README.md`. When
   superseding, update the old row's status too.
7. Check every relative link and `#anchor` in changed files resolves. GitHub
   anchors are the heading lower-cased, punctuation except `-` and `_`
   dropped, spaces turned into `-`.
8. `git diff > ../decision-NNNN.patch`, run `git apply --check` on a fresh
   clone, and report: the record, which proposals changed, and which
   questions it answered.
