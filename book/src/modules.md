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
    pub let cents: i64;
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
- The methods of a `pub` trait can be called without a `use` line for the trait.

## Public and private

A declaration can only be used in its own module, unless it is marked `pub`.

```kirby
// src/money.krb
pub fun format(cents: i64): string = $"{symbol()}{cents}";

fun symbol(): string = "$";
```

```kirby
// bin/main.krb
use shop::money;

fun main(): unit {
    @println(money::format(250));
    @println(money::symbol()); // Error: 'symbol' is private to src/money.krb.
}
```

- `pub` goes in front of `fun`, `struct`, `enum`, `trait`, `type`, `let`, `var`
  and `module`.
- The variants of a `pub` enum and the methods of a `pub` trait are public. Fields
  and methods have a `pub` of their own. Without it, any code in the module of the
  struct can use them, and no other module can.
- A `pub` declaration can't have a private type in its signature, as other modules
  could not name it.
- The methods of a private trait can only be called in its own module. Two modules
  can each have a private trait that gives the same type a method of one name.

## Modules inside a file

A `module` block is a module of its own, inside the file or block it is written
in.

```kirby
// src/cart.krb, the module shop::cart
pub module discount {
    pub struct Coupon { pub let percent: i64; }

    pub fun apply(total: i64, coupon: Coupon): i64 =
        super::round(total - total * coupon.percent / 100);
}

fun round(cents: i64): i64 = cents / 10 * 10;

pub fun half_price(total: i64): i64 =
    discount::apply(total, discount::Coupon { percent: 50 });
```

```kirby
// bin/main.krb
use shop::cart::discount::{Coupon, apply};
```

- It holds what a file can hold: `use` lines first, then declarations and other
  `module` blocks. It can't be in a function.
- The file around it reaches it by its name, with no `use` line, and sees only what
  is `pub` in it.
- The block sees the private names around it. To use a name in it from another
  file, every `module` on the way has to be `pub`.
- `super` is the module around the block. It can be repeated, as in
  `super::super::round`, and can't go up past the top of the file.
- `self` is the module the code is in, as in `self::round`.
- Both can start a path in code or in a `use` line, such as
  `use super::{Money, round};`.
- A name around the block is only found with `super`.
- Two modules can't have one name, also when one of them is a file. A type and a
  module can't either.

A program can have `module` blocks too. Only its own file can use them.

## Who can write an impl

- `impl Trait for Type` needs a trait or a type that the project declares. Any file
  of the project can hold it.
- `impl Type` needs a type that the project declares.
- An `impl` in another module than its type can use only the `pub` fields and methods
  of the type, and what it declares itself.

To implement a standard trait for a standard type, put the value in a struct of your
own.

## The standard library

The standard library is the project `std`.

| Module             | Holds                                            |
| ------------------ | ------------------------------------------------ |
| `std::option`      | `Option`                                         |
| `std::result`      | `Result`                                         |
| `std::ops`         | `Add`, `Sub`, `Mul`, `Div`, `Mod`, `Neg`         |
| `std::cmp`         | `Eq`, `Ord`                                      |
| `std::display`     | `Display`                                        |
| `std::default`     | `Default`                                        |
| `std::date`        | `Date`                                           |
| `std::collections` | `ReducerFn`, and the methods of lists and arrays |

`Option`, `Result` and the traits are in every file, without a `use` line. They are
the names of the module `std::prelude`. The others need one:

```kirby
use std::date::Date;

fun main(): unit {
    @println(Date.new(0)); // 1970-01-01 00:00:00
}
```

A file can declare any of these names itself. Its own then wins in that file, and
the standard one still has its full name, such as `use std::option::Option as Maybe;`.

Native functions such as `@println` belong to no module.

## What is loaded

When a program has a `use` line for the project, `krb` loads every file in `src`.
A mistake in any of them is an error, also in a file that nothing uses, and an
`impl` works whichever file it is in. A program without such a line loads
nothing from `src`.

Two modules can use each other. A top-level `let` or `var` can't use a value from
another file.

`krb compile` on a file in `src` checks it with the rest of `src`.

A program that `krb build` makes carries the modules with it, so it doesn't need the
files to run.

`krb check` checks the files of the project: `src`, and each program in `bin` and
`examples`.

## Moving from libs

`libs` in `kirby.project.toml` and the `-p` option shared code before modules.
Setting `libs` is now an error. To move a project:

1. Give the project a `name` in `kirby.project.toml`, and remove `libs`.
2. Move each file from `libs` into `src`, if it isn't there.
3. Mark the declarations that other files use with `pub`.
4. Add `use` lines. A file that had the prefix `logger` is used with
   `use shop::logger;`, and the rest of the code stays the same. The names of a file
   that had no prefix are brought in with `use shop::money::{Money, format};`.
5. Run `krb check`.

`src/lib.krb` is not loaded by itself any more. It is the module with the name of the
project: `use shop;`.
