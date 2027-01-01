# Standard Library

The standard library is written in Kirby, in `stdlib/stdlib.krb`, and is part of
the `krb` binary. It is split into [modules](../modules.md#the-standard-library).
`Option`, `Result` and the traits are available in every file. The functions
written in C are listed under [builtin functions](./builtin-functions.md).

## Modules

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

## Traits

`Display`, `Eq`, `Ord`, `Default`, `Add`, `Sub`, `Mul`, `Div`, `Mod` and `Neg`.
See [builtin traits](../traits.md#builtin-traits).

## Methods On Primitive Types

| Type                      | Methods                                                                                                                     |
| ------------------------- | --------------------------------------------------------------------------------------------------------------------------- |
| `f64`, `f32`              | `abs`, `ceil`, `floor`, `max`, `min`, `pow`, `round`, `sqrt`, `trunc`                                                       |
| `i8`, `i16`, `i32`, `i64` | `abs`, `max`, `min`                                                                                                         |
| `u8`, `u16`, `u32`, `u64` | `max`, `min`                                                                                                                |
| `string`                  | `len`                                                                                                                       |
| `[T]`                     | `len`, `is_empty`, `push`, `pop`, `insert`, `remove`, `clear`, `contains`, `index_of`, `copy`, `reverse`, `slice`, `concat` |
| `[T; n]`                  | `len`, `contains`, `copy`, `reverse`, `slice`, `concat`, `to_list`                                                          |

## Methods On Option And Result

| Type           | Methods                                                                                                            |
| -------------- | ------------------------------------------------------------------------------------------------------------------ |
| `Option[T]`    | `expect`, `is_none`, `is_some`, `map`, `unwrap`, `unwrap_or`, `unwrap_or_else`                                     |
| `Result[T, E]` | `expect`, `expect_err`, `is_err`, `is_ok`, `map`, `map_err`, `unwrap`, `unwrap_err`, `unwrap_or`, `unwrap_or_else` |

Each method is described in [enums](../enums.md#option).

## Traits On Primitive Types

| Type                          | Traits                                                               |
| ----------------------------- | -------------------------------------------------------------------- |
| every number type             | `Display`, `Eq`, `Ord`, `Default`, `Add`, `Sub`, `Mul`, `Div`, `Mod` |
| signed integers, `f64`, `f32` | `Neg`                                                                |
| `string`                      | `Display`, `Eq`, `Default`, `Add`                                    |
| `bool`                        | `Display`, `Eq`, `Default`                                           |
| `unit`                        | `Display`, `Eq`, `Ord`, `Default`                                    |
| `[T]`, `[T; n]`               | `Display`, `Eq`, `Ord`, when the items implement them                |
| tuples of 1 to 8 items        | `Display`, `Eq`, `Ord`, when the items implement them                |

On a float, `cmp` sorts `NaN` below every number and level with `NaN`. Comparing
two floats directly, as in `a < b`, is `false` with `NaN`. In a generic function
bounded by `Ord`, `a < b` uses `cmp`.

You can implement
[traits you declare](../traits.md#traits-on-primitive-types) for every type in
this table, but not these builtin ones.

## Date

`Date` is a date and time in UTC. It is in `std::date`, so a file that uses it starts
with `use std::date::Date;`. It implements `Display`, `Eq` and `Ord`.

```kirby
use std::date::Date;

fun main(): unit {
    let date = Date.from_parts(2024, 3, 5, 1, 2, 3);

    @println(date); // 2024-03-05 01:02:03
    @println(date.get_year()); // 2024
    @println(date.get_timestamp()); // 1709600523
    @println(date > Date.new(0)); // true
}
```

| Static method                                       | Gives the date                                               |
| --------------------------------------------------- | ------------------------------------------------------------ |
| `Date.new(timestamp)`                               | of a number of seconds since 1970-01-01                      |
| `Date.now()`                                        | of the current time                                          |
| `Date.from_parts(year, month, day, hour, min, sec)` | made of these parts. A part that is out of range is an error |
| `Date.from(text)`                                   | written as `"2024-03-05 01:02:03"`                           |

The methods `get_timestamp`, `get_year`, `get_month`, `get_day`, `get_hour`,
`get_minute` and `get_second` each give an `i64`. The fields themselves are
private. `from_parts` accepts years from 1 to 9999.

`a.cmp(b)` on two dates gives the number of seconds from `b` to `a`.
