---
name: plain-technical-writing
description: Write technical prose that a reader can follow on the first pass. Use whenever writing or editing code comments, docstrings, READMEs, guides, API reference, design notes, commit or pull request descriptions, or error messages, and whenever explaining code, a bug, a design or a technology in conversation, even if the user does not ask about writing style.
---

# Plain technical writing

The reader is capable but cannot see inside your head. They did not watch you read the code, and they do not know the labels you made up while working. Even an expert gets lost when a term appears without introduction, when one thing has two names, or when several claims are packed into one phrase.

The goal is text that is understood on the first reading. It is not the shortest text, and it is not the most complete text.

## Before you write

Answer three questions. For conversation, answer them silently.

1. **Who reads this, and what do they know?** Experience with a technology does not mean knowledge of this codebase.
2. **What do they need to do or decide afterwards?** Leave out material that does not help with that.
3. **What is the main point?** Put it first.

If you cannot state the main point in one plain sentence, you do not understand the subject well enough yet. Read more of the code or the source before writing.

## Terms

- **One name per thing.** Pick a term and repeat it. If you call something a "job" and then a "task", the reader assumes there are two things. Repetition is fine.
- **Use the name the project already uses.** Search the code and docs before naming anything. Copy identifiers, commands and interface labels exactly.
- **Introduce a term before relying on it.** Define it in a few words at first use if this reader may not know it. This includes acronyms and names that exist only in this project.
- **Do not invent labels.** Names you coin during a task ("the fast path", "phase B", "the resolver issue") mean nothing to anyone else. Describe the thing instead.
- **Prefer the literal word to a metaphor.** Words such as "surface", "seam", "load-bearing", "plumbing" or "drift" make the reader guess what happens. Say what happens: "returns", "calls", "copies", "no longer matches".

## Sentences

- Name the actor and use a concrete verb: "The parser rejects the token", not "Token rejection occurs".
- Put one idea in each sentence. Split a sentence that makes two claims.
- Put the condition before the action: "If the cache is empty, the server reads from disk."
- Keep the small words. Write "the function that checks the type of each argument", not "the argument type check validation function". Do not use arrows or symbols in place of a sentence.
- Make sure "it", "this" and "that" can refer to only one thing. Otherwise repeat the noun.
- Cut words that carry no information, such as "robust", "comprehensive", "seamlessly" and "it's worth noting".

Short is not the same as clear. Remove whole points the reader does not need. Do not compress the points that remain.

## Explanations

Give context before detail: what the situation is, how it works, what goes wrong, and what follows from that. Skip any part the reader already has.

Show a small concrete example (an input, an output, a few lines of code) when behavior is hard to describe. State cause and effect with "because" and "so", rather than placing two facts side by side.

**Hard to follow:**

> Stale closure captures pre-hydration state, so the debounced persist clobbers the rehydrated store.

**Clear:**

> When the page loads, the app creates a save function. That function keeps a copy of the settings as they are at that moment, which is still the empty default. The app then loads the user's saved settings. Later, the save function runs and writes its old, empty copy over the saved settings.

The second version is longer. It is better because the reader does not have to reconstruct the order of events.

## Code comments

- Say what the code cannot say: why it exists, what it assumes, what the caller must do, and which obvious alternative fails.
- Do not restate the line below the comment.
- Describe the code as it is now. The history of changes belongs in version control, and notes about your task or conversation belong nowhere in the code.
- Write for someone who opened this file first. Do not refer to "the issue above" or "the new approach".
- Follow the comment style of the project.

```python
# Bad: Increment retry count.
# Bad: Fixed the race we discussed.
# Good: The server can report success before the file is visible,
#       so we retry the read instead of failing immediately.
```

## Documentation

Decide which kind of page you are writing. Mixing kinds makes each one harder to use.

| Kind | Reader's need | What it contains |
|---|---|---|
| Tutorial | Learn by doing | One path that works, with the result of each step |
| How-to guide | Finish a specific task | Prerequisites, numbered steps, how to confirm success, common failures |
| Reference | Look up a fact | Complete, consistently ordered entries |
| Explanation | Understand why | Context, mechanism, trade-offs |

- Start with the content, not with an announcement of what the page will cover.
- Use headings that tell the reader what they will find.
- Use a list for steps or parallel items and a table for comparisons. Use paragraphs for reasoning, because bullet points drop the "because".
- Mark placeholders clearly and say what replaces each one.
- Update existing pages instead of adding a second page on the same subject.

## Conversation

- Answer the question first.
- Match the length to the question. One good explanation is better than every related fact.
- Do not assume the reader saw your tool output, files or reasoning. Say what you found.
- If the reader did not understand, do not repeat the same text with more detail. Find the missing step or the undefined term and explain from there.

## Accuracy

Plain writing makes errors easy to see, so check claims before making them. Read the code you describe. Run commands and examples when you can. If you could not confirm something, say so.

## Final pass

Reread as someone who has only this text.

1. Is every term either familiar to this reader or defined before use?
2. Does each thing keep one name?
3. Can you say who or what performs each action?
4. Is there a sentence you would need to read twice? Rewrite it.
5. Is there a sentence the reader can do without? Delete it.

Project conventions and a requested style take priority over these rules.
