---
name: "writing-tests"
description: "Use when writing, reviewing or restructuring tests in any language: realistic names, one idea per test, each test a small story."
---

# Writing Tests

A test is read far more often than it is written. Someone who has never seen the
code should understand what behaviour it protects, and why a failure matters.

## One idea per test

Each test conveys a single idea. It may need one assertion or several: several
are fine when they all show that same idea.

- "A refused withdrawal changes nothing" is one idea. Checking the returned
  `false` and the unchanged balance both belong.
- "Withdrawals work" is several ideas: allowed, refused, exact balance. Write a
  test for each.

Check: can the idea be said in one sentence without "and also"? If a failure
could mean two unrelated things, split the test.

## Each test is a small story

1. **Setting**: only the things this story needs.
2. **Action**: the one thing that happens.
3. **Outcome**: what we can now observe.

Separate the three with blank lines. Remove anything that could be deleted
without changing the meaning. Keep the values that matter visible in the test,
not hidden in a distant helper. A reader should not have to compute the expected
result with loops or conditions.

Choose values that explain themselves and that tell right from wrong. A
withdrawal of 80 from a balance of 50 is clearly too large. A value that gives
the same result when the code is broken proves nothing.

## Names

Name things after what they are in the story.

| Avoid | Prefer |
| --- | --- |
| `A`, `B` | `OrderStatus`, `PaymentStatus` |
| `What`, `Foo`, `Thing` | `Invoice`, `Playlist` |
| `x`, `y`, `val2` | `balance`, `withdrawal` |
| `doIt`, `method1` | `withdraw`, `shuffle` |
| `test1`, `works` | `refused_withdrawal_keeps_balance` |

- The test name states the behaviour, not just the function being called.
- Pick one small domain per test and stay in it.
- Conventional short names are fine where any reader expects them: a loop index
  `i`, a type parameter `T`, coordinates `x` and `y`.

## Cover the behaviour

One idea per test means more tests, not less coverage. Cover success, each way of
failing, and the limits. If a rule applies to a family of cases, such as every
number type, cover all of them.

## Fit the project

Follow the project's layout, tooling and file naming. If nearby tests use
contrived names or mix ideas, don't copy that into new tests. Don't rewrite old
tests unless asked.

See a new test fail for the expected reason before trusting it to pass.

## Before finishing

- The idea fits in one sentence, and the test name says it.
- Every line serves the story.
- No placeholder names.
- A failure would point to one cause.
