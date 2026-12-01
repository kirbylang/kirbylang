---
name: "kirby-design-questions"
description: "Work through the open questions of a Kirby proposal with the owner, using researched examples, then record the answers as proposal patches."
---

# Settle Design Questions

The owner makes the decisions. Your job is to make each one easy to make well.

## 1. Prepare

- Read the proposal, `ROADMAP.md`, related proposals and any decision records.
- Check what Kirby does today by running programs. Search tests and docs before
  saying the language has no rule for something.
- List the open questions, plus any the proposal misses. Order them so that
  questions which settle others come first.
- Say which must be answered now and which can wait.

## 2. Research before offering options

Look at how other languages handle it, and link the sources. Mark what you ran or
read yourself and what you inferred. Don't offer a menu on something you haven't
researched.

## 3. Ask

Ask a few related questions at a time. For each:

- the question in plain words, and why it matters now
- a short Kirby example for each option, saying that proposed syntax doesn't run
  yet
- what each option costs, breaks or rules out later
- your recommendation and the reason

Describe options by what they do. Don't label them with letters or numbers.

Decide small implementation matters yourself and say what you decided.

## 4. Record

Keep a dated list of answers, plus what is still open and what was deliberately
left out. A recommendation is not a decision: record only what the owner chose.
If an answer conflicts with an earlier one, point it out before recording it.

## 5. Update the proposals

Use the `kirby-proposal` skill. Mark questions answered, update the design and
test list to match, and update every affected proposal and the roadmap. If a
choice affects more than one proposal and the repo keeps decision records, offer
to write one. Deliver the changes as a patch.
