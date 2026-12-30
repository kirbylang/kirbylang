# Modules

A module is a `.krb` file in the `src` folder of a [project](./projects.md). Other
files use its names with a `use` line.

```toml
# kirby.project.toml
name = "shop"
bin = "bin/main.krb"
```

```kirby
// src/money.krb
pub struct Money {
    pub cents: i64;
}

pub fun format(money: Money): string = $"${money.cents}";
```

```kirby
// bin/main.krb
use shop::money;
use shop::money::{Money, format};

fun main(): unit {
    @println(format(Money { cents: 250 }));
    @println(money::format(Money { cents: 100 }));
}
```

## Names

A module is named by its place in `src`, with the project's `name` first.

| File                    | Module                 |
| ----------------------- | ---------------------- |
| `src/cart.krb`          | `shop::cart`           |
| `src/cart/discount.krb` | `shop::cart::discount` |
| `src/lib.krb`           | `shop`                 |

- `src/cart.krb` and `src/cart/discount.krb` can both exist, and `src/cart` needs
  no file of its own.
- The name of a file or folder in `src` starts with a lower case letter and has
  only lower case letters, digits and `_`. It can't be a reserved word.
- Files in `bin`, `examples` and `tests` are programs. No file can use their
  names.

## Use

```kirby
use shop::cart;                      // cart::total()
use shop::money::Money;              // Money
use shop::money::{Money, format};    // Money, format
use shop::cart as basket;            // basket::total()
use shop::money::{format as show};   // show
```

- The lines go at the top of the file, before any declaration.
- A path is always written in full, so moving a file doesn't change the `use`
  lines in it.
- In code, a path starts with a name from a `use` line. `shop::cart::total()`
  needs `use shop::cart;` and is then written `cart::total()`.
- A file can't use one name twice, or use a name that it also declares. Give one
  of them another name with `as`.
- A trait's methods can be called without a `use` line for the trait.

## What is loaded

When a program has a `use` line for the project, `krb` loads every file in `src`.
A mistake in any of them is an error, also in a file that nothing uses, and an
`impl` works whichever file it is in. A program without such a line loads
nothing from `src`.

Two modules can use each other.

`krb compile` on a file in `src` checks it with the rest of `src`.

A program that uses modules doesn't load the [`libs`](./projects.md#libraries) of
its project.
