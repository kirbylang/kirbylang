# Basics

## Comments

A comment starts with `//` and runs to the end of the line. There are no block
comments.

```krb
// A comment on its own line
fun main(): unit {} // A comment after code
```

## Trailing Commas

Wherever commas separate items, a comma may also follow the last one. This includes arguments, parameters, literals, types and patterns.

```kirby
fun total_price(
    price: i64,
    quantity: i64,
): i64 = price * quantity;

fun main(): unit {
    let total = total_price(
        12,
        3,
    );

    @println(total); // 36
}
```

## Variables

A variable is either a mutable binding, using the `var` keyword, or an immutable binding, using the `let` keyword.

```krb
let limit = 10;
var count = 0;

while (count <= limit) {
    @println($"Count: {count}");

    count = count + 1;
}

limit = 100; // Error at 'limit': Cannot assign to immutable binding
```

A `let` needs a value when it's declared. A `var` can be given its value later,
and must have one on every path before it's read.

```krb
fun main(): unit {
    var size: string;

    if (@argc() > 1) {
        size = "has arguments";
    } else {
        size = "no arguments";
    }

    @println(size);
}
```

A `var` can be declared again, in the same block or an inner one, and the new one
hides it. A `let` inside a function can't be declared again in its block or in the
blocks inside it. At the top level a `let` can't be declared twice, but a function
can use its name for a variable of its own.

```krb
let limit = 10;

fun main(): unit {
    var size = 1;
    var size = "small"; // a new variable

    let limit = 20; // hides the top-level `limit`

    @println($"{size} {limit}"); // small 20
}
```

### Annotating types

Type annotations on variable declarations are optional when the value says what
the type is. They are needed when a `var` has no value yet, and for an empty list
or array literal.

```krb
let greeting: string = "Hello World";
var total: i64;
let names: [string] = [];
```

## Operators

| Operators               | Work on                                                             |
| ----------------------- | ------------------------------------------------------------------- |
| `+` `-` `*` `/` `%`     | two numbers of one type, or a struct with the [trait](#operators-1) |
| `+`                     | two strings                                                         |
| `-` (negate)            | a signed number, or a struct with `Neg`                             |
| `<` `>` `<=` `>=`       | two numbers of one type, or a struct with `Ord`                     |
| `==` `!=`               | two values of one type. A struct or [tuple](#tuples) needs `Eq`     |
| `and` `&&`, `or` `\|\|` | two `bool`s                                                         |
| `!`                     | a `bool`                                                            |
| `??`                    | an [`Option`](enums.md#option): gives the right side when it holds no value |
| `as`                    | [casts a number](#casting-number-types)                             |

Dividing two integers drops the remainder.

## Blocks

A block can be used as a value. It is the value of its last expression, written
without a semicolon.

```krb
fun main(): unit {
    let area = {
        let side = 4;
        side * side
    };

    @println(area); // 16
}
```

## Flow Control

### `if`

```krb
fun main(): unit {
    let value = 123;
    var even_or_odd = "";

    if (value % 2 == 0) {
        even_or_odd = "Even";
    } else {
        even_or_odd = "Odd";
    }
}
```

#### `if` expressions

When in an expression position, `if` is treated as an expression. All branches must return the same type.

```krb
fun main(): unit {
    let value = 123;
    let even_or_odd = if (value % 2 == 0) "Even" else "Odd";
}
```

An `if` without an `else` has type `unit`, so its block has to be `unit` too. This
holds wherever it is written, also on the last line of a function. A `;` inside
the block discards a value:

```krb
fun record_visit(): i64 = 1;

fun main(): unit {
    let is_member = true;

    if (is_member) { @println("welcome back"); }
    if (is_member) { record_visit(); }

    if (is_member) { record_visit() } // Error: the block gives an i64
}
```

A branch without braces is a statement of its own, so `if (ready) total = 5;`
throws the value of the assignment away.

### `match`

`match` compares a value with each arm's pattern in order and runs the first
arm that fits. The value is in parentheses, and each arm is a pattern, `=>` and
an expression. Arms are separated by commas.

```krb
fun describe(n: i64): string {
    return match (n) {
        0 => "zero",
        -1 => "minus one",
        1 => "one",
        _ => "many",
    };
}
```

A pattern can be:

- A number, string, `true` or `false`, which fits a value that is equal to it. A
  plain number takes the number type of the matched value, so `200` can match a
  `u8`
- A variant of an enum, written in full such as `Color::Red`, which fits that
  variant. `Self::Red` works inside an `impl`. A variant with values lists a
  pattern for each, such as `Shape::Circle(radius)` or
  `Shape::Rect { width, height }`
- A name, which fits any value and holds it inside its arm
- `_`, which fits any value and holds nothing
- A tuple, struct, list or array pattern, which takes the value apart as in a
  `let`. A part of it can be any pattern in this list, and it fits when every
  literal and variant in it equals its part of the value

```krb
struct Parcel {
    pub kilos: i64;
    pub fragile: bool;
}

fun fee(parcel: Parcel): i64 {
    return match (parcel) {
        Parcel { fragile: true, kilos } => kilos * 2,
        Parcel { fragile: false, kilos } => kilos,
    };
}

fun shippingRate(country: string, kilos: i64): i64 {
    return match ((country, kilos)) {
        ("US", weight) => weight * 2,
        (_, weight) => weight * 5,
    };
}
```

The names in a pattern can only be used in the arm that has them.

Like `if`, a `match` is an expression, and every arm must produce the same
type. An arm may instead leave with `return`, `break` or `continue`, which ends
with a `;`, or stop the program with `@panic`.

```krb
fun main(): unit {
    let count = 12;

    let label = match (count) {
        0 => "none",
        n => {
            let doubled = n * 2;
            $"twice that is {doubled}"
        }
    };

    @println(label);
}
```

#### Every value needs an arm

A `match` has to have an arm for every value, or it doesn't compile. This holds
for a `match` used as a statement too. A `bool` has two values, so `true` and
`false` together are enough, and an enum needs an arm for each of its variants:

```krb
enum Color {
    Red,
    Green,
}

fun name(color: Color): string {
    return match (color) {
        Color::Red => "red",
        Color::Green => "green",
    };
}
```

A variant pattern fits the variant itself, so it doesn't use the enum's `==`,
and on an enum with numbers it fits by variant, not by number. A `let` or `var`
can't take a variant pattern, because it has to fit every value.

Numbers, floats and strings have too many values to list, so they need a name
or `_` arm to take the rest. A float fits a number pattern when it equals it, as
with `==`, so `0.5 => ...` is allowed, and so is `0 => ...`.

A tuple, struct or array pattern is checked part by part. A pair of bools is
covered by `(true, true)`, `(true, false)` and `(false, _)`. A value that is
left out is named in the error, with `_` for a part that no arm names:

```text
This match doesn't cover Color::Green. Add an arm for it or a '_' arm.
This match doesn't cover (false, false). Add an arm for it or a '_' arm.
This match doesn't cover every i64 value. Add a '_' arm.
```

#### Lists and arrays

A list pattern fits a list with exactly that many items, or at least that many
when it ends with `..`. A list of another length doesn't fit, and the next arm
is tried. `[..]` fits every list and array.

```krb
fun describe(words: [string]): string {
    return match (words) {
        [] => "nothing to do",
        ["add", item] => $"adding {item}",
        [command, ..] => $"unknown command {command}",
    };
}
```

A list has a length of its own, so a `match` on a list has to cover every
length. `[]` and `[first, ..]` together do, because a list is either empty or
has a first item. Leaving a length out is an error that gives one example, such
as `This match doesn't cover [_]. Add an arm for it or a '_' arm.`, and `[_,
..]` means any list with more items than the patterns name. The items are
checked too: `[]`, `[true, ..]` and `[false, ..]` cover a list of `bool`. An
array has a fixed length that is part of its type, so it is checked item by item
like a tuple, and an array pattern with the wrong number of items is an error,
such as `Expected an array with 2 items, got [i64; 3].` An array of more than 32
items needs a name, `_` or `[..]` arm, as a number does.

#### Arms that can never run

An arm that earlier arms already cover can never run, and that is an error:
`This arm can never run, because earlier arms already cover every value it
fits.` It covers an arm after a name or `_`, after a tuple, struct or array
pattern of only names, a repeated variant, number or string, a number that is
equal to an earlier one, such as `0.0` after `0`, and an arm whose values
earlier arms cover together, such as `(true, true)` after `(true, _)` and
`(false, _)`.

A pattern of the wrong kind of value is an error that names both sides: `This
pattern is a string, but the value it is matched against is an i64.`

### `while`

```krb
fun main(): unit {
    var count = 0;

    while (count <= 10) {
        count = count + 1;

        @println($"Count: {count}");
    }
}
```

### `for`

```krb
fun main(): unit {
    for (var i = 0; i < 10; i = i + 1) {
        @println($"Count: {i}");
    }
}
```

### `break`/`continue`

Available inside of `for` and `while` loops. `break` leaves the loop, and
`continue` starts its next turn.

```krb
fun main(): unit {
    for (var i = 0; i < 10; i = i + 1) {
        if (i == 1) {
            continue;
        }

        if (i == 3) {
            break;
        }

        @println(i); // 0, then 2
    }
}
```

## Type Aliases

`type` gives a type another name. The two names are the same type.

```krb
type Meters = f64;
type Callback[T] = fun (T) => T;

struct Box[T] {
    pub var value: T;
}

type Number = Box[i64];

fun main(): unit {
    let distance: Meters = 5;
    let same: Callback[i64] = fun (n) { n };

    let box = Number { value: 1 };        // an alias of a struct works in a literal

    @println(same(box.value));            // 1
    @println(Meters.default() + distance); // 5
}
```

An alias of a struct works wherever the struct's name does: in a literal and to
call a static method. An alias of a primitive type can call its static methods.
Type arguments that an alias fixes stay fixed, so `Number { value: "hi" }` is an
error.
