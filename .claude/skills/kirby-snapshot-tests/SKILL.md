---
name: "kirby-snapshot-tests"
description: "Use when writing or reviewing Kirby end-to-end snapshot tests (.krb and .argv files): structure, naming, and which krb subcommand to use."
---

# Kirby Snapshot Tests

This skill covers what goes inside a Kirby E2E test. Use it with the
`writing-tests` skill (realistic names, one idea per test, each test a small
story). The `kirby-tdd` skill covers the order of work: create, see it fail,
implement, update and review snapshots.

Read `tests/README.md` and two or three nearby tests first. The `.krb` tests are
the syntax reference. Don't guess syntax.

## One file, one idea

Start the program with a one line comment stating the idea.

```kirby
// A withdrawal larger than the balance is refused and leaves the balance alone
struct Account {
    pub var balance: i64;
}

impl Account {
    pub fun withdraw(self, amount: i64): bool {
        if (amount > self.balance) {
            return false;
        }

        self.balance = self.balance - amount;
        return true;
    }
}

fun main(): unit {
    let savings = Account { balance: 50 };

    @println(savings.withdraw(80));
    @println(savings.balance);
}
```

- Declarations set the scene. `main` tells the story.
- A `run` program holds only declarations at the top level and needs
  `fun main(): unit`.
- Print what proves the idea with `@println`, in story order, so `.out` can be
  checked by hand. Remove prints that prove nothing.
- Keep programs small: for a successful run, `.err` is a bytecode listing that
  has to be reviewed.
- Names follow the Kirby conventions in `AGENTS.md`: `PascalCase` types and
  variants, `snake_case` functions, variables and fields.

## Errors

Keep successful behaviour and errors in separate files. Error files end in
`_errors.krb`.

- **Run time errors** stop the program, so each file holds exactly one.
- **Compile and type errors** are reported together. A file may hold several
  only when they show one rule from different angles. Different rules get
  different files.

```kirby
// An order status can't be compared with a payment status
enum OrderStatus { Pending, Shipped }

enum PaymentStatus { Pending, Paid }

fun main(): unit {
    OrderStatus::Pending == PaymentStatus::Pending;
    OrderStatus::Pending != PaymentStatus::Pending;
}
```

Check that `.err` holds the intended errors and no others. Exit codes: `65`
compile or type error, `70` run time error. A parse error can hide later checks,
so test parse errors apart from type errors.

## File names

`tests/run/<feature>/<feature>_<behaviour>.krb`, for example
`account_overdraw_refused.krb` or `enum_comparison_errors.krb`. Follow the
folder's existing pattern (native functions use `native_fn_<name>_...`). Name the
file after the idea, never `test1` or `enum_misc`.

Test filters match anywhere in the path, so check that a new name doesn't make
an existing filter ambiguous.

## Which subcommand

Use `run` unless it can't show the behaviour. Most tests are `run` tests.

| Subcommand | Use it only to test | Folder |
| --- | --- | --- |
| `run` | Language behaviour, type errors, run time errors | `tests/run/` |
| `compile` | Rules for a file without `main` (a library file), or checking without running | `tests/compile/` |
| `lex` | The tokens produced | `tests/parse/` |
| `parse` | The syntax tree produced | `tests/parse/` |
| `exec` | Source passed as an argument; snippets need no `main` | `tests/exec/` |
| `repl` | Behaviour across several inputs (`.argv` plus `.in`) | `tests/repl/` |
| `build` | Building an executable | `tests/build/` |
| `config`, `example` | Project settings and examples | `tests/config/`, `tests/example/` |

New syntax usually gets `lex` and `parse` tests in addition to its `run` tests,
not instead of them. Copy the `.argv` file from a neighbouring test of the same
subcommand. `just new-test` writes a `run` one.

## Independence

Tests run in parallel. A test must not depend on another, or share a file that
either writes.
