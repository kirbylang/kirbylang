# Modules

Modules are a tool for organizing Kirby code into addressable collections of declarations: variables, functions, structs, enums, traits, modules, etc.

## Using Modules

A module is addressed by it's path: `$root::segments::in::path::MyItem`, where `$root` is project's `name` in `kirby.project.toml`. See: `krb config name`

The `use` statement allows modules and their items to be imported and used.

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

### What is loaded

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

## Creating Modules

### Project Files

In a [project](./projects.md), the `*.krb` files in `src/` are treated as modules. File paths dictating the module paths.

| File                    | Module                         |
| :---------------------- | :----------------------------- |
| `src/cart.krb`          | `project_name::cart`           |
| `src/cart/discount.krb` | `project_name::cart::discount` |
| `src/lib.krb`           | `project_name`                 |

- `src/cart.krb` and `src/cart/discount.krb` can both exist, and `src/cart` needs
  no file of its own.
- The name of a file or folder in `src` starts with a lower case letter and has
  only lower case letters, digits and `_`. It can't be a reserved word.
- Files in `bin`, `examples` and `tests` are programs. No file can use their
  names.

### Blocks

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
