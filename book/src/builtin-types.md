# Builtin Types

| Type     |                          Examples | Notes                                                   |
| :------- | --------------------------------: | ------------------------------------------------------- |
| `unit`   |                              `()` |                                                         |
| `never`  |                              none | Never finishes. See [Never](#never)                     |
| `bool`   |                   `true`, `false` |                                                         |
| `nil`    |                             `nil` | This will be deprecated in the future.                  |
| `string` |                   `"Hello World"` | Strings are immutable                                   |
| `i64`    |                   `123`, `123i64` | Signed 64-bit integer. The default for whole numbers    |
| `i32`    |                  `123i32`, `7I32` | Signed 32-bit integer                                   |
| `i16`    |                          `123i16` | Signed 16-bit integer                                   |
| `i8`     |                           `123i8` | Signed 8-bit integer                                    |
| `u64`    |                          `123u64` | Unsigned 64-bit integer                                 |
| `u32`    |                          `123u32` | Unsigned 32-bit integer                                 |
| `u16`    |                          `123u16` | Unsigned 16-bit integer                                 |
| `u8`     |                  `123u8`, `255U8` | Unsigned 8-bit integer                                  |
| `f64`    |               `123f64`, `123.456` | 64-bit float. The default for decimal literals          |
| `f32`    |                `123f32`, `1.5f32` | 32-bit float. A decimal literal needs the suffix        |
| `[T]`    | `[1, 2, 3]`, `["Hello", "World"]` | A list of one type that can grow, such as `[i64]`       |
| `[T; n]` |                       `[1, 2, 3]` | An array of one type with `n` items, such as `[i64; 3]` |

## Booleans

### Truthiness

Kirby doesn't support coercion to booleans. A condition has to be a `bool`.

```kirby
fun main(): unit {
    let values: [bool] = [];

    @println(if (values) $"Has {@list_len(values)} items" else "List is empty!");
}
```

This is invalid.

> Error: Expected bool, got [bool].

## Strings

Strings are written using double quotes.

```kirby
fun main(): unit {
    @println("Hello World");
}
```

### String Methods

`len` gives the length of a string in bytes. Other work on strings is done by the
`@str` [builtin functions](./reference/builtin-functions.md#strings).

```kirby
fun main(): unit {
    @println("Hello".len()); // 5
    @println("Hello " + "World"); // Hello World
    @println(@str_to_upper("Hello")); // HELLO
}
```

A string can't be indexed, and strings can't be ordered with `<`.

The escapes are `\n`, `\r`, `\t`, `\"` and `\\`.

### Multiline Strings

Multiline strings are supported.

```kirby
fun main(): unit {
    @println("Hello

    World");
}
```

### String Interpolation

Interpolated strings are prefixed with `$` and use `{expr}` for interpolated values.

```kirby
fun main(): unit {
    let name: string = @prompt("Name? ") ?? "";

    @println($"Hello {name}");
}
```

A placeholder can hold a `string`, a number, a `bool`, or a value whose type
implements [`Display`](#traits). Anything else, such as a list or `()`, is an
error. Write `{{` and `}}` for a literal brace.

## Numbers

Numbers are either signed/unsigned integers (`i64`, `u32`, `u8`) or floats (`f64`, `f32`).

### Casting Number Types

Number types can be explicitly converted to another number type with the `as` keyword.

```krb
fun main(): unit {
    let value: f64 = 42.0;
    let byte: u8 = value as u8;

    let widened: f64 = byte as f64;
    let int: i32 = value as i32;
}
```

| From          | To         | Result                                                             |
| ------------- | ---------- | ------------------------------------------------------------------ |
| a float       | an integer | Must be a whole number in the integer's range. Checked at runtime  |
| an integer    | an integer | Must fit in the target. Checked at runtime                         |
| an integer    | a float    | Rounded to the nearest float. Exact when it fits the float         |
| `f64`         | `f32`      | Rounded to the nearest `f32`. A value out of its range is an error |
| `f32`         | `f64`      | Unchanged                                                          |
| the same type | itself     | Unchanged                                                          |

```krb
fun main(): unit {
    let too_big: f64 = 300.0;
    let byte: u8 = too_big as u8; // Error: can't convert f64 300 to u8
}
```

Use parentheses to cast just a part of an expression.

```krb
fun main(): unit {
    let a: u8 = 1;
    let b: i64 = 2;

    let sum: u8 = 2 * 3 as u8;      // (2 * 3) as u8
    let total: u8 = a + (b as u8);  // cast only `b`
}
```

### Number Literals

Number literals are digits + an optional decimal point and suffix indicating the number's kind.

- `123`
- `128u8`
- `146.48290f32`
- `105725.278123567f64`

A suffix can be written in upper case, such as `255U8`.

A whole number literal is an `i64`, and a decimal literal is an `f64`. A whole
number literal without a suffix takes the type that is expected where it's used,
when the value fits.

```krb
fun main(): unit {
    let byte: u8 = 200 + 55;   // u8
    let half: f64 = 7 / 2;     // 3.5
    let whole = 7 / 2;         // i64, which is 3
    let mixed = [1, 2.5];      // [f64; 2]
}
```

Both sides of an operator have to be the same number type. Cast one with `as` to
mix them. Integer math that doesn't fit its type, and dividing any number by
zero, stop the program with an error.

### Number Methods

Numbers have methods.

| Type                      | Methods                                                               |
| ------------------------- | --------------------------------------------------------------------- |
| `f64`, `f32`              | `abs`, `ceil`, `floor`, `max`, `min`, `pow`, `round`, `sqrt`, `trunc` |
| `i8`, `i16`, `i32`, `i64` | `abs`, `max`, `min`                                                   |
| `u8`, `u16`, `u32`, `u64` | `max`, `min`                                                          |

The float methods do what the builtin functions of the same name do.

A number literal that a method is called on takes the type of an argument that
has to be the same type, so `5.max(x)` is a `u8` when `x` is one.

```kirby
fun main(): unit {
    let x: f64 = -2.5;
    @println(x.abs()); // 2.5
    @println(x.round()); // -3
    @println((16.0).sqrt()); // 4

    let n: i32 = -7;
    @println(n.abs()); // 7
    @println(n.max(3)); // 3

    let byte: u8 = 200;
    @println(byte.min(100)); // 100
}
```

The `abs` of the smallest integer, such as `-128` for an `i8`, is an overflow error, because the result doesn't fit.

Numbers, strings, bools and `()` also have the methods of the standard traits, which can be called like any method:

| Type                          | Methods                                                         |
| ----------------------------- | --------------------------------------------------------------- |
| every number type             | `to_string`, `equals`, `cmp`, `add`, `sub`, `mul`, `div`, `mod` |
| signed integers, `f64`, `f32` | `neg`                                                           |
| `string`                      | `to_string`, `equals`, `add`                                    |
| `bool`                        | `to_string`, `equals`                                           |
| `unit`                        | `to_string`, `equals`, `cmp`                                    |

`cmp` gives `-1`, `0` or `1`.

```kirby
fun main(): unit {
    let a: u8 = 7;
    @println(a.to_string()); // 7
    @println(a.cmp(3)); // 1
    @println(a.add(3)); // 10
    @println("ab".add("cd")); // abcd
}
```

The `Default` trait's static method is called on the type's name.

```kirby
fun main(): unit {
    @println(f64.default()); // 0
    @println(bool.default()); // false
}
```

These methods come from the standard library. A plain `impl i64 { ... }` block
is an error, but you can give a primitive type the methods of a
[trait you declare](#traits-on-primitive-types).

## Arrays

Arrays, `[T; n]`, are fixed size collections of homogeneous types. The length is
part of the type, so `[i64; 3]` and `[i64; 4]` are different types.

```kirby
fun main(): unit {
    let grid: [[bool; 3]; 3] = [[true, false, false], [true, true, true], [false, true, false]];

    @println(grid[0][1]); // false
}
```

A literal such as `[1, 2, 3]` makes an array, unless a [list](#lists) type is
expected. An empty literal `[]` is only allowed where a list or array type is
expected. An array's items can be changed, but its length can't.

```krb
fun main(): unit {
    let a = [1, 2, 3];           // [i64; 3]
    let b: [i64] = [1, 2, 3];    // [i64]

    a[0] = 9;
    @println(a); // [9, 2, 3]
}
```

An index written as a number that is past the end, such as `a[3]`, is reported
before the program runs. Any other bad index stops the program with an error.

### [T; N].concat

Concatenates two lists into a new list.

> fun concat([T], [T]): [T];

```kirby
fun main(): unit {
    var a: [i64] = [1, 2, 3];
    var b: [i64] = [4, 5, 6];
    var c = a.concat(b);

    @println(a); // [1, 2, 3]
    @println(b); // [4, 5, 6]
    @println(c); // [1, 2, 3, 4, 5, 6]
}
```

### [T: Eq; N].contains

Returns if the array contains a value, compared with the item's `Eq`. The item
type has to implement `Eq`.

> fun contains([T; const N], T): bool;

```kirby
fun main(): unit {
    var array: [i64; 3] = [1, 2, 3];

    @println(array.contains(2)); // true
    @println(array.contains(99)); // false
}
```

### [T; N].copy

Copy the array as a new array.

> fun copy([T; const N]): [T];

```kirby
fun main(): unit {
    var a: [i64; 3] = [1, 2, 3];
    var b = a;
    var c = c.copy();

    a[0] = 100;

    @println(a); // [100, 2, 3]
    @println(b); // [100, 2, 3]
    @println(c); // [1, 2, 3]
}
```

### [T: Display; N].join

Join the items in an array where `T` implements `Display`.

> fun join([T; const N], string): string;

```kirby
fun main(): unit {
    let scores: [i64; 3] = [90, 85, 70];

    @println(scores.join(", ")); // 90, 85, 70
}
```

### [T; N].len

Get the number of items in the array.

> fun len([T; const N]): i64;

```kirby
fun main(): unit {
    let a: [u8; 3] = [1, 2, 3];
    let b: [u8; 0] = [];

    @println(a.len()); // 3
    @println(b.len()); // 0
}
```

### [T; N].reverse

Reverse the order of the array. Returns a new array.

> fun reverse([T; const N]): [T];

```kirby
fun main(): unit {
    let list: [i64; 3] = [1, 2, 3];

    let reversed = list.reverse();

    @println(reversed); // [3, 2, 1]
    @println(list); // [1, 2, 3]
}
```

### [T; N].slice

Copy the items from start up to, but not including, end into a new list. start can't be after end. When they are equal, the result is empty.

> fun slice([T; const N], start: i64, end: i64): [T];

```kirby
fun main(): unit {
    let list: [i64; 5] = [10, 20, 30, 40, 50];

    let slice = list.slice(1, 4);

    @println(slice); // [20, 30, 40]
}
```

### [T; N].to_list

Copy the items into a new list.

> fun to_list([T; const N]): [T];

```kirby
fun main(): unit {
    let list: [i64; 5] = [10, 20, 30, 40, 50];

    let slice: [i64] = list.to_list();

    @println(slice); // [20, 30, 40]
}
```

## Lists

Lists, `[T]`, are growable collections of homogeneous types.

```krb
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];

    scores.push(87);

    @println(scores); // [100, 53, 77, 41, 87]
}
```

### [T].clear

Clear a list of all values. This is done in place.

> fun clear([T]) => unit;

```kirby
fun main(): unit {
    let list: [u8] = [1, 2, 3];

    list.clear();

    @println(list); // []
}
```

### [T: Eq].contains

Returns if the list contains a value, compared with the item's `Eq`. The item
type has to implement `Eq`.

> fun contains([T], T): bool;

```kirby
fun main(): unit {
    var list: [i64] = [1, 2, 3];

    @println(list.contains(2)); // true
    @println(list.contains(99)); // false
}
```

### [T].concat

Concatenates two lists into a new list.

> fun concat([T], [T]): [T];

```kirby
fun main(): unit {
    var a: [i64] = [1, 2, 3];
    var b: [i64] = [4, 5, 6];
    var c = a.concat(b);

    @println(a); // [1, 2, 3]
    @println(b); // [4, 5, 6]
    @println(c); // [1, 2, 3, 4, 5, 6]
}
```

### [T].copy

Copy the list as a new list.

> fun copy([T]): [T];

```kirby
fun main(): unit {
    var a: [i64] = [1, 2, 3];
    var b = a;
    var c = c.copy();

    a[0] = 100;

    @println(a); // [100, 2, 3]
    @println(b); // [100, 2, 3]
    @println(c); // [1, 2, 3]
}
```

### [T].filter

Filter the list using a function. Returns a new list.

> fun filter([T], fun (T) => bool) => [T];

```kirby
fun main(): unit {
    let list: [u8] = [1, 2, 3];

    let filtered = list.filter(fun (n) { n % 2 == 0 });

    @println(filtered); // [2]
}
```

### [T].find

Return the first item in a list that meets condition.

> fun find([T], fun (T) => bool): T;

```kirby
fun main(): unit {
    let list: [u8] = [1, 2, 3];

    let found = list.find(fun (n) { n % 2 == 0 });

    @println(found); // 2
}
```

### [T: Eq].index_of

Return the index of the first item equal to a value, compared with the item's
`Eq`. It returns an `Option[i64]`: `Some` with the index, or `None` if the list
doesn't contain the value.

> fun index_of([T], T): Option[i64];

```kirby
fun main(): unit {
    let values: [string] = ["Hello", "World"];

    @println(values.index_of("World")); // Some(1)
    @println(values.index_of("Not Found")); // None
}
```

### [T].insert

Insert a value into a list at a specific index.

> fun insert([T], i64, T): unit;

```kirby
fun main(): unit {
    var list: [string] = [];

    list.insert(0, "Hello");
    list.insert(1, "World");

    @println(list); // [Hello, World]
}
```

### [T].is_empty

Returns if a list is empty or not.

> fun is_empty([T]): bool;

```kirby
fun main(): unit {
    let a: [u8] = [];
    let b: [u8] = [1, 2, 3];

    @println(a.is_empty()); // true
    @println(b.is_empty()); // false
}
```

### [T: Display].join

Join the items in a list where `T` implements `Display`.

> fun join([T], string): string;

```kirby
fun main(): unit {
    let scores: [i64] = [90, 85, 70];

    @println(scores.join(", ")); // 90, 85, 70
}
```

### [T].len

Get the number of items in the list.

> fun len([T]): i64;

```kirby
fun main(): unit {
    let a: [u8] = [1, 2, 3];
    let b: [u8] = [];

    @println(a.len()); // 3
    @println(b.len()); // 0
}
```

### [T].map

Apply function to each item in the list. Returns a new list.

> fun map[U]([T], fun (T) => U): [U];

```kirby
fun main(): unit {
    let list: [u8] = [1, 2, 3];

    let mapped = list
        .map(fun (n) { n * n })
        .map(fun (n) { n * 2 });

    @println(mapped); // 2, 8, 18
}
```

### [T].push

Push a value onto the end of a list.

> fun push([T], T): unit;

```kirby
fun main(): unit {
    let list: [string] = [];

    list.push("Hello");
    list.push("World");

    @println(list); // [Hello, World]
}
```

### [T].pop

Remove and return the last value in a list. It returns an `Option[T]`: `Some`
with the value, or `None` if the list is empty.

> fun pop([T]): Option[T];

```kirby
fun main(): unit {
    let list: [string] = ["Hello", "World"];

    let popped_value = list.pop();

    @println(list); // [Hello]
    @println(popped_value); // Some(World)
    @println(list.pop().unwrap_or("nothing")); // Hello
    @println(list.pop().unwrap_or("nothing")); // nothing
}
```

### [T].reduce

Run a reduce function on each item in a list to return a reduced value.

> type ReducerFn[T, Acc] = fun (Acc, T, i64, [T]) => Acc;
> fun reduce[Acc]([T], ReducerFn[T, Acc], Acc): Acc;

```kirby
fun main(): unit {
    let values: [i64] = [1, 2, 3, 4, 5];

    let reduced = values
        .reduce(fun (acc, item, _, _) { acc + item }, 0);

    @println(reduced);
}
```

### [T].remove

Remove and return the value at a specific index. It is an error if the index is outside the list.

> fun remove([T], i64): T;

```kirby
fun main(): unit {
    let list: [i64] = [1, 2, 3];
    var removed = list.remove(0);

    @println(list); // [2, 3]
    @println(removed); // 1
}
```

### [T].reverse

Reverse the order of the list. Returns a new list.

> fun reverse([T]): [T];

```kirby
fun main(): unit {
    let list: [i64] = [1, 2, 3];

    let reversed = list.reverse();

    @println(reversed); // [3, 2, 1]
    @println(list); // [1, 2, 3]
}
```

### [T].slice

Copy the items from start up to, but not including, end into a new list. start can't be after end. When they are equal, the result is empty.

> fun slice([T], start: i64, end: i64): [T];

```kirby
fun main(): unit {
    var list: [i64] = [10, 20, 30, 40, 50];

    var slice = list.slice(1, 4);

    @println(slice); // [20, 30, 40]
}
```

---

A list has `len`, `is_empty`, `push`, `pop`, `insert`, `remove`, `clear`,
`contains`, `index_of`, `copy`, `reverse`, `slice` and `concat`.

```kirby
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];

    scores.push(87);
    @println(scores.len()); // 5
    @println(scores.pop()); // Some(87)
    @println(scores.contains(77)); // true
}
```

`==` on two lists, or two arrays, is only `true` when both sides are the same
object. To compare the items use `@list_equal` or `@arr_equal`.

A list can be taken apart with a pattern, such as `let [a, b] = names;`. See
[list patterns](#list-patterns).

## Tuples

A tuple groups a few values into one, and each value can have its own type. The
type `(A, B)` is a pair. Use a tuple when a function returns more than one thing,
or when a group is too small to need a struct.

A robot walks across a grid. Its position is a pair of numbers, and each step
makes a new pair:

```kirby
fun step(position: (i64, i64), direction: (i64, i64)): (i64, i64) =
    (position.0 + direction.0, position.1 + direction.1);

fun main(): unit {
    let start = (2, 3);
    let moved = step(start, (1, 0));

    @println(moved); // (3, 3)
}
```

### Reading Items

An item is read by its position, starting at 0. Tuples can hold tuples, and the
positions chain.

```kirby
fun main(): unit {
    let result = ("Ada", 90, true);
    let route = ((0, 0), (4, 2));

    @println(result.0); // Ada
    @println(result.2); // true
    @println(route.1.0); // 4
}
```

A tuple of one item needs a trailing comma, `(7,)`, so it isn't mistaken for
parentheses.

A tuple can't be changed. `position.0 = 5` is the error `Tuple items can't be
assigned.`, and `position[0]` is `Tuples can not be indexed.` Make a new tuple
instead, as `step` does. A position the tuple doesn't have, such as `.2` on a
pair, is an error before the program runs.

### Comparing Tuples

`==` is `true` when every item is equal, and != when any item differs. `<` finds the first pair of items that differ, and that pair decides. The items after it aren't looked at. `>`, `<=` and `>=` work the same way.

```kirby
fun main(): unit {
    let pair = (3, 3);

    @println(pair == (3, 3)); // true
    @println(pair != (0, 0)); // true
    @println(pair < (3, 4)); // true, the first items match and 3 < 4
    @println(pair > (2, 9)); // true, 3 > 2 decides
}
```

Comparing requires the tuples' items to implement `Eq` for `==` and `!=`, `Ord` for `<`, `>`, `<=`, and `>=`.

### Printing Tuples

A tuple prints as its items in parentheses. `to_string()` and string
interpolation write the same text. Each item is written with its own
[`Display`](#builtin-traits).

```kirby
fun main(): unit {
    let best = ("Ada", 90);

    @println(best); // (Ada, 90)
    @println($"Top score: {best}"); // Top score: (Ada, 90)
}
```

### Tuples In Lists

A list of tuples can use the methods that need `Eq` and `Display`. The robot
keeps the cells it has visited:

```kirby
fun main(): unit {
    var visited: [(i64, i64)] = [(0, 0)];

    visited.push((1, 0));
    visited.push((1, 1));

    @println(visited.contains((1, 1))); // true
    @println(visited.index_of((1, 0))); // Some(1)
    @println(visited.join(" -> ")); // (0, 0) -> (1, 0) -> (1, 1)
}
```

### Taking A Tuple Apart

A pattern gives each item a name, as in `let (x, y) = moved;`. See
[tuple patterns](#tuple-patterns).

### Tuples And Traits

A tuple of up to 8 items implements `Display`, `Eq` and `Ord` when its items do.
A tuple of 9 or more items has no methods, though it can still be printed. A
program can implement its own trait for a tuple of one size. See
[Traits On Tuples](#traits-on-tuples).

## Unit

Kirby has a unit type `unit` using the literal `()`, which only has a single value that represents a function that doesn't return a value. Printing it writes `nil`.

### nil

`nil` is a holdover from Kirby's origins from the language [clox](./getting-started.md#special-thanks). It will be replaced by `Result[T, E]` when that's implemented.

## Never

Some functions never come back. A function that ends the program, such as one
that calls `@panic`, has the return type `never`. No value has this type, so the
compiler knows that nothing is left to do after the call.

```krb
fun fail(message: string): never {
    @panic(message);
}

fun main(): unit {
    let ready = true;
    let label: string = if (ready) { "go" } else { fail("not ready") };

    @println(label);
}
```

A `never` expression fits wherever a value of another type is expected. The
`else` branch above never gives back a value, so it doesn't stop `label` from
being a `string`. `@panic` and `@exit` both return `never`.

### Where `never` can be written

`never` can be written as a return type, or as a type argument such as
`[never]`. It can't be written as the type of a variable, parameter, struct
field, tuple item or type alias:

```text
'never' can only be a return type or a type argument.
```

A variable whose type isn't written can still get the type `never`, as in
`let v = fail("x");`. Nothing can be stored in such a variable, because no value
has its type.

`never` is only a type name, so `var never = 3;` is allowed. A struct, enum,
trait or type alias can't be called `never`.

### Writing a function that returns `never`

A function that returns `never` can't use `return`. Every path through it has to
end by calling a function that returns `never`, such as `@panic`, `@exit` or
another function like `fail`. Otherwise the function doesn't compile:

```text
'fail' returns never, so every path has to stop the program.
```

`fun main(): never` is not allowed, because `main` has to return `unit`.

### A call that ends a path

A call to a function or method that returns `never` ends the path it is on, so
no value is needed after it:

```krb
fun describe(n: i64): string {
    if (n == 0) {
        return "zero";
    } else {
        fail("not zero");
    }
}
```

Both branches of the `if` end, one with `return` and one with a call to `fail`,
so `describe` returns a `string` on every path.

### Using a `never` value

A `never` value can be used as an operand, a cast, an index, a `{}` placeholder
in an interpolated string, a condition, and the value of a `match` with number,
string, bool or enum variant patterns. The program stops before the value is
used, so each of these compiles.

An operator still checks its other operand. Arithmetic and `-` give `never`, and
a comparison gives a `bool`:

```krb
let total: string = 1 + fail("no total"); // 1 + never is never
let small: bool = fail("no total") < 2;
let ratio: f64 = fail("no total") as f64;
let wrong = true + fail("no total");      // error
```

```text
'+' needs two numbers of the same type or two strings, got bool and never.
```

A `never` value has nothing to take apart, so these are errors: a field, a
method, a call, an index into it, `.0` on it, and a tuple, list or struct
pattern.

```text
Can't access '.len' on a never.
never isn't callable.
Can't index into a never.
```

### Lists, arrays and structs

The rule that `never` fits anywhere stops at the item type of a list, array or
generic struct. A `[never]` list can't be used where a `[i64]` list is expected,
because the second name could add a number to it:

```text
Expected [i64], got [never].
```

A `[never]` list does fit a `[never]` parameter, and a parameter such as
`items: [T]` in a function with a type parameter `T`.

A literal that can't be made, because a value in it is `never`, is `never` too,
so it fits wherever another type is expected. This holds for an array literal
whose values are all `never`, a tuple literal with a `never` item, a generic
struct literal such as `Box { item: fail("x") }` and a generic call such as
`wrap(fail("x"))`:

```krb
let nested = [[fail("x")], [1]];                           // an array of [i64; 1] items
let items: [i64; 1] = if (ready) { [fail("x")] } else { [1] };
```

### `never` and functions that take types

A `never` value doesn't decide a type that a later value can decide. With
`fun pick[T](first: T, second: T): T`, the call `pick(fail("x"), 7)` is an
`i64`, and `[fail("x"), 1]` is an array of `i64`. When every value is `never`,
the type is `never`.

A `never` argument meets any trait bound, so `show(fail("x"))` compiles for
`fun show[T: Display](value: T)`.

A function that returns `never` fits where a function with the same parameters
returns another type, such as in the two branches of an `if`.

### `never` and traits

A method that returns `never` can implement a trait method that returns another
type, because a call to it never gives back a value:

```krb
trait Source {
    fun next(self): i64;
}

struct Exhausted {}

impl Source for Exhausted {
    fun next(self): never {
        @panic("no more numbers");
    }
}
```

The parameters still have to match. The other way round is an error: a method
that returns `i64` can't implement a trait method that returns `never`.
