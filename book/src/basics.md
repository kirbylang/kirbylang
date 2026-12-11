# Basics

## Programs

A file holds declarations: `fun`, `struct`, `impl`, `trait`, `type`, and `let` /
`var` bindings. Loading a file runs none of your code. To run a file, it needs a
`main` function. Kirby calls it after the file has loaded.

```krb
fun main(): unit {
    @println("Hello, World!");
}
```

A top-level `let` or `var` must be given a _comptime value_: a value fixed by the
source text alone. These are literals, operators over comptime values, array and
struct literals of comptime values, lambdas, the name of a top-level `fun`, and
the name of an earlier comptime `let`. A call, field access, indexing, or the name
of a `var` is not a comptime value.

```krb
let seconds_per_day = 24 * 60 * 60;
var count = 0;

var start = @clock(); // Error: A top-level 'var' can only be assigned a comptime value.

fun main(): unit {
    count = count + 1;
}
```

Calls and other statements at the top level are an error. Put them in a function.

```krb
@println("loaded"); // Error: Only declarations can appear at the top level of a file.
```

The REPL and `krb exec` take snippets, which can hold statements and need no
`main`.

The examples on the rest of this page are snippets. To run one from a file, put its
statements inside `main`.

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

## Builtin Types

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

### Unit

Kirby has a unit type `unit` using the literal `()`, which only has a single value that represents a function that doesn't return a value. Printing it writes `nil`.

### Never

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

#### Where `never` can be written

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

#### Writing a function that returns `never`

A function that returns `never` can't use `return`. Every path through it has to
end by calling a function that returns `never`, such as `@panic`, `@exit` or
another function like `fail`. Otherwise the function doesn't compile:

```text
'fail' returns never, so every path has to stop the program.
```

`fun main(): never` is not allowed, because `main` has to return `unit`.

#### A call that ends a path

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

#### Using a `never` value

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

#### Lists, arrays and structs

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

#### `never` and functions that take types

A `never` value doesn't decide a type that a later value can decide. With
`fun pick[T](first: T, second: T): T`, the call `pick(fail("x"), 7)` is an
`i64`, and `[fail("x"), 1]` is an array of `i64`. When every value is `never`,
the type is `never`.

A `never` argument meets any trait bound, so `show(fail("x"))` compiles for
`fun show[T: Display](value: T)`.

A function that returns `never` fits where a function with the same parameters
returns another type, such as in the two branches of an `if`.

#### `never` and traits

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

### Booleans

#### Truthiness

Kirby doesn't support coercion to booleans. A condition has to be a `bool`.

```kirby
fun main(): unit {
    let values: [bool] = [];

    @println(if (values) $"Has {@list_len(values)} items" else "List is empty!");
}
```

This is invalid.

> Error: Expected bool, got [bool].

### nil

`nil` is a holdover from Kirby's origins from the language [clox](./getting-started.md#special-thanks). It will be replaced by `Result[T, E]` when that's implemented.

### Strings

Strings are written using double quotes.

```kirby
fun main(): unit {
    @println("Hello World");
}
```

#### String Methods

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

#### Multiline Strings

Multiline strings are supported.

```kirby
fun main(): unit {
    @println("Hello

    World");
}
```

#### String Interpolation

Interpolated strings are prefixed with `$` and use `{expr}` for interpolated values.

```kirby
fun main(): unit {
    let name: string = @prompt("Name? ");

    @println($"Hello {name}");
}
```

A placeholder can hold a `string`, a number, a `bool`, or a value whose type
implements [`Display`](#traits). Anything else, such as a list or `()`, is an
error. Write `{{` and `}}` for a literal brace.

### Numbers

Numbers are either signed/unsigned integers (`i64`, `u32`, `u8`) or floats (`f64`, `f32`).

#### Casting Number Types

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

#### Number Literals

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

#### Number Methods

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

### Arrays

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

#### Array Methods

An array has `len`, `contains`, `copy`, `reverse`, `slice`, `concat` and
`to_list`. `copy` and `reverse` give an array of the same length, and `slice`,
`concat` and `to_list` give a list.

```kirby
fun main(): unit {
    let scores = [100, 53, 77];

    @println(scores.len()); // 3
    @println(scores.contains(53)); // true
    @println(scores.reverse()[0]); // 77
}
```

#### Array Lengths

The standard library's array methods and builtins work for an array of any length.
They declare the length as a parameter with `const`, in the same way `T` stands
for any item type:

```
impl[T, const N] [T; N] {
    pub fun copy(self): [T; N] = @arr_copy(self);
    pub fun concat[const M](self, other: [T; M]): [T] = @arr_concat(self, other);
}
```

So `copy` of a `[i64; 3]` is a `[i64; 3]`, and `concat` accepts an array of any
other length and gives a list.

Only the standard library can declare `const` parameters, and `const` is a
reserved word. A function of your own names one length, such as `[i64; 3]`. To
accept any number of items, take a list and pass `a.to_list()`.

```krb
fun total(numbers: [i64]): i64 {
    var sum = 0;

    for (var i = 0; i < numbers.len(); i = i + 1) {
        sum = sum + numbers[i];
    }

    return sum;
}

fun main(): unit {
    let three = [1, 2, 3];

    @println(total(three.to_list())); // 6
}
```

An array can be taken apart with a pattern, such as `let [a, b] = pair;`. See
[array patterns](#array-patterns).

### Lists

Lists, `[T]`, are growable collections of homogeneous types.

```krb
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];

    scores.push(87);

    @println(scores); // [100, 53, 77, 41, 87]
}
```

#### [T].clear

Clear a list of all values. This is done in place.

> fun clear([T]) => unit;

```kirby
fun main(): unit {
    let list: [u8] = [1, 2, 3];

    list.clear();

    @println(list); // []
}
```

#### [T].contains

Returns if the list contains a value.

> fun contains([T], T): bool;

```kirby
fun main(): unit {
    var list: [i64] = [1, 2, 3];

    @println(list.contains(2)); // true
    @println(list.contains(99)); // false
}
```

#### [T].concat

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

#### [T].copy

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

#### [T].filter

Filter the list using a function. Returns a new list.

> fun filter([T], fun (T) => bool) => [T];

```kirby
fun main(): unit {
    let list: [u8] = [1, 2, 3];

    let filtered = list.filter(fun (n) { n % 2 == 0 });

    @println(filtered); // [2]
}
```

#### [T].find

Return the first item in a list that meets condition.

> fun find([T], fun (T) => bool): T;

```kirby
fun main(): unit {
    let list: [u8] = [1, 2, 3];

    let found = list.find(fun (n) { n % 2 == 0 });

    @println(found); // 2
}
```

#### [T].index_of

Return index of a value in the list, if the list contains it. Otherwise it returns `-1`.

> fun index_of([T], T): i64;

```kirby
fun main(): unit {
    let values: [string] = ["Hello", "World"];

    @println(values.index_of("World"));
}
```

#### [T].insert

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

#### [T].is_empty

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

#### [T].len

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

#### [T].map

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

#### [T].push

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

#### [T].pop

Remove and return the last value in a list. It is an error if the list is empty.

> fun pop([T]): T;

```kirby
fun main(): unit {
    let list: [string] = ["Hello", "World"];

    let popped_value = list.pop();

    @println(list); // [Hello]
    @println(popped_value); // World
}
```

#### [T].reduce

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

#### [T].remove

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

#### [T].reverse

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

#### [T].slice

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
`contains`, `copy`, `reverse`, `slice` and `concat`.

```kirby
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];

    scores.push(87);
    @println(scores.len()); // 5
    @println(scores.pop()); // 87
    @println(scores.contains(77)); // true
}
```

`==` on two lists, or two arrays, is only `true` when both sides are the same
object. To compare the items use `@list_equal` or `@arr_equal`.

A list can be taken apart with a pattern, such as `let [a, b] = names;`. See
[list patterns](#list-patterns).

### Tuples

Tuples, `(A, B)`, are fixed size groups of values where each value can have its
own type. A tuple of one item is written with a trailing comma, `(1,)`.

An item is read by its position, starting at 0.

```kirby
fun min_max(a: i64, b: i64): (i64, i64) =
    if (a < b) { (a, b) } else { (b, a) };

fun main(): unit {
    let range = min_max(9, 2);

    @println(range.0); // 2
    @println(range.1); // 9
    @println(range); // (2, 9)

    let nested = (range, "scores");
    @println(nested.0.1); // 9
}
```

`==` and `!=` compare two tuples item by item. Every item's type has to
implement [`Eq`](#builtin-traits), so a tuple holding a list or an array can't
be compared.

Numbers in a tuple literal take the other side's types, so with
`let p: (u8, i64) = (1, 2);` the comparison `p == (1, 2)` needs no suffix.

```kirby
fun main(): unit {
    @println((1, "a") == (1, "a")); // true
    @println((1, "a") != (2, "a")); // true
}
```

A tuple's items can't be assigned, and `[]` doesn't work on a tuple. Reading a
position the tuple doesn't have is reported before the program runs.

A tuple can be taken apart with a pattern, such as `let (a, b) = pair;`. See
[tuple patterns](#tuple-patterns).

## Operators

| Operators               | Work on                                                             |
| ----------------------- | ------------------------------------------------------------------- |
| `+` `-` `*` `/` `%`     | two numbers of one type, or a struct with the [trait](#operators-1) |
| `+`                     | two strings                                                         |
| `-` (negate)            | a signed number, or a struct with `Neg`                             |
| `<` `>` `<=` `>=`       | two numbers of one type, or a struct with `Ord`                     |
| `==` `!=`               | two values of one type. A struct or [tuple](#tuples) needs `Eq`     |
| `and` `&&`, `or` `\|\|` | two `bool`s                                                         |
| `!`                     | any value. `!false` and `!nil` are `true`                           |
| `??`                    | gives the right side when the left side is `nil`                    |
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

## Functions

Functions must have parameter types and a return type.

```krb
fun sum(a: f64, b: f64): f64 {
    return a + b;
}
```

### Lambdas

Excluding the function name creates a lambda instead.

```krb
let sum = fun (a: f64, b: f64): f64 {
    return a + b;
};
```

The type of a function is written `fun (f64, f64) => f64`. When that type is
already known, a lambda can leave off its parameter and return types. Types
that it does write have to match.

```krb
fun main(): unit {
    let double: fun (i64) => i64 = fun (n) { n * 2 };

    @println(double(21)); // 42
}
```

A lambda can read and change the variables around it.

```krb
fun main(): unit {
    var count = 0;
    let increment = fun () { count = count + 1; };

    increment();
    increment();

    @println(count); // 2
}
```

### Implicit Returns

Functions and lambdas can implicitly return if the last line of the body is a bare expression (no semicolon).

```krb
fun sum(a: f64, b: f64): f64 {
    a + b
}
```

```krb
let sum = fun (a: f64, b: f64): f64 {
    a + b
};
```

### Expression Bodies

Functions even support expressions as a body.

```krb
fun sum(a: f64, b: f64): f64 = a + b;
```

This isn't supported for lambdas at this time.

### Generic Functions

A function can take a type that is chosen by each call. Declare it in brackets after the name. The call works out the type from its arguments.

```krb
fun first[T](items: [T]): T {
    return items[0];
}

fun main(): unit {
    @println(first([10, 20, 30]));   // 10
    @println(first(["a", "b"]));     // a
}
```

Inside the function, nothing is known about `T`, so a `T` can be passed around, returned and stored, but not added, compared or called. Every argument that uses the same `T` has to be the same type. A [trait bound](#trait-bounds) lets the function call a trait's methods on a `T`.

A type parameter hides any type of the same name inside its declaration, so in
`fun id[string](x: string): string` the function takes any type. `Self` can't be
the name of a type parameter.

### Builtin Functions

Kirby has a number of [builtin functions](./reference/builtin-functions.md).
These are prefixed with `@`.

```krb
fun main(): unit {
    @assert(1 + 1 == 2, "math is broken");

    @println(@parse_int("42") + 1); // 43

    @panic("stop here"); // panic: stop here
}
```

There are no exceptions to catch. `@assert`, `@panic` and other runtime errors
stop the program.

A call to `@panic` ends the path it is on, as `return` does. A function can end
with it instead of a value, and a variable that one branch assigns is assigned
after the `if` when the other branch panics. A branch that panics also has no
effect on the type of an `if` or `match`:

```krb
enum Color {
    Red,
    Green,
}

impl Color {
    pub fun name(self): string {
        if (self == Color::Red) {
            return "red";
        } else if (self == Color::Green) {
            return "green";
        }

        @panic("unknown color");
    }
}
```

Only a call to `@panic` itself counts. A function that you write that calls
`@panic` does not end the path of the code that calls it.

## Custom Types

### Structs

Structs are custom data types that group together a set of [variables](#variables) (fields) and [functions](#functions) (methods) that operate on those fields.

A struct, trait or type alias can't use the name of a built-in type, such as
`string` or `i64`.

#### Fields

Fields are defined in the struct's declaration body.

```krb
struct Counter {
    // Immutable
    initial: f64;
    let limit: f64;

    // Mutable
    var count: f64;
}
```

Fields are private and immutable by default.

- Use the `var` keyword to make fields mutable. This only controls whether the field can be reassigned, not whether its value can change.
- Use the `pub` keyword to make fields public.

Every field needs a type. Fields can't have default values.

#### Creating A Struct

To create a struct, write its name, then give every field a value inside `{ }`.

```krb
struct Size {
    pub width: i64;
    pub var height: i64;
}

fun main(): unit {
    let size = Size { width: 2, height: 3 };

    size.height = 4;

    @println(size.width * size.height); // 8
}
```

When a variable has the same name as the field, write the name once. `Size {
width, height }` is the same as `Size { width: width, height: height }`, and
the two forms can be mixed.

```krb
struct Size {
    pub width: i64;
    pub height: i64;
}

fun main(): unit {
    let width = 2;
    let size = Size { width, height: 3 };

    @println(size.width * size.height); // 6
}
```

A struct can be taken apart with a pattern, such as `let Size { width, height } = size;`.
See [struct patterns](#struct-patterns).

#### Private Fields

Fields without `pub` are private. Only the code in the struct's
[`impl` block](#methods) can use them, including to give them their first value.
This means other code can't create the struct by writing out its fields. The
struct needs to provide a function that does it.

```krb
struct Account {
    pub owner: string;
    balance: i64;
}

impl Account {
    pub fun open(owner: string): Self {
        Self { owner: owner, balance: 0 }
    }

    pub fun get_balance(self): i64 {
        self.balance
    }
}

fun main(): unit {
    let account = Account.open("Sam");

    @println(account.owner); // Sam
    @println(account.get_balance()); // 0
}
```

`open` is inside `impl Account`, so it can set `balance`. Inside that block,
`Self` means `Account`. You call `open` on the struct's name,
`Account.open("Sam")`, because you don't have an account yet.

#### Methods

Methods are defined in the struct's implementation body.

```krb
impl Counter {
    pub fun increment(self): unit {
        self.count = self.count + 1;
    }

    pub fun get_count(self): f64 = self.count;

    pub fun run(self): unit {
        while (self.count <= self.limit) {
            @println($"Count: {self.count}");

            self.increment();
        }
    }
}
```

Methods are private by default. Use the `pub` keyword to make methods public.

A method whose first parameter is `self` is called on a value. A method without
`self` is a static method, called on the struct's name. Inside an `impl`, `Self`
is the struct.

```krb
struct Account {
    var balance: i64;
}

impl Account {
    pub fun open(): Self = Self { balance: 0 };

    pub fun deposit(self, amount: i64): unit {
        self.balance = self.balance + amount;
    }

    pub fun total(self): i64 = self.balance;
}

fun main(): unit {
    let account = Account.open();

    account.deposit(5);

    @println(account.total()); // 5
}
```

A method can also be used as a value. This works for the methods of built-in
types too. The method keeps the value it was taken from.

```kirby
struct Account {
    pub var balance: i64;
}

impl Account {
    pub fun total(self): i64 = self.balance;
}

fun main(): unit {
    let account = Account { balance: 5 };
    let total = account.total;
    @println(total()); // 5

    let length = "hello".len;
    @println(length()); // 5
}
```

#### Generic Structs

A struct can take types too. Write them in brackets after the name, and give them when you use the type.

```krb
struct Box[T] {
    pub var value: T;
}

impl Box[T] {
    pub fun new(value: T): Self[T] = Self { value: value };

    pub fun get(self): T = self.value;

    pub fun map[U](self, f: fun (T) => U): Self[U] = Self.new(f(self.value));
}

fun main(): unit {
    let number = Box.new(5);           // Box[i64]
    let text: Box[string] = Box { value: "hi" };

    @println(number.get());            // 5
}
```

`Box[i64]` and `Box[string]` are different types. The `impl` repeats the struct's types, and a method can add more, like `U` in `map`.

### Enums

An enum is a custom type with a fixed set of variants. A variant is written with `::`.

```krb
enum Color {
    Red,
    Green,
}

impl Color {
    pub fun is_red(self): bool = self == Color::Red;
}

impl Display for Color {
    fun to_string(self): string = if (self.is_red()) "red" else "green";
}

fun main(): unit {
    let color = Color::Red;

    @println(color);                  // red
    @println(color == Color::Green);  // false
    @println(color.is_red());          // true
}
```

`==` and `!=` work on an enum when every value its variants hold can be
compared (see [Variants With Values](#variants-with-values)). An `impl Eq`
replaces how they compare. An enum takes the same `impl` blocks as a struct,
but a static method can't have the name of a variant.

Printing or interpolating an enum needs `impl Display`.

#### Variant Numbers

Writing a number type, or any variant's value, gives the variants numbers. A
variant without a value is one more than the one before it, starting at 0. The
type is `i64` unless the enum or a value says otherwise.

```krb
enum(u16) Status {
    Ok = 200,
    Created,
}

fun main(): unit {
    @println(Status::Created as u16);  // 201
}
```

`as` casts a variant to a whole number type that holds every variant's number.
Any other cast of an enum is a compile error.

#### Variants With Values

A variant can hold values. Write them in brackets after the name, either by
position or by name. A variant with no brackets holds nothing.

```krb
enum Shape {
    Circle(f64),
    Rect { width: f64, height: f64 },
    Empty,
}
```

Build one with the same brackets. A value of a variant with values is made fresh
each time it is built. `Shape::Empty` is one shared value.

```krb
let circle = Shape::Circle(2.0);
let rect = Shape::Rect { width: 3.0, height: 4.0 };
```

Inside an `impl` block, `Self::Circle(2.0)` builds one too. A variant with values
is built where it is written. It can't be stored or passed on as a function, so
`let make = Shape::Circle;` is a compile error.

The values are only readable in a `match`, and can't be changed once the variant
is built. A variant pattern takes the same brackets, and names the values it
wants:

```krb
fun area(shape: Shape): f64 {
    return match (shape) {
        Shape::Circle(radius) => radius * radius * 3.0,
        Shape::Rect { width, height } => width * height,
        Shape::Empty => 0.0,
    };
}
```

A pattern lists every value of the variant, and each one can be a name, `_` or
any other pattern. `Shape::Rect { width: w, height: _ }` renames a value. Like
every `match`, it needs an arm for each variant, and the error for a missing one
shows the shape, as in `Shape::Circle(_)`.

To ask which variant a value is, without reading its values, write `_` for each
value and a `_` arm for the rest:

```krb
fun is_circle(shape: Shape): bool {
    return match (shape) {
        Shape::Circle(_) => true,
        _ => false,
    };
}
```

A variant can hold its own enum, so an enum can describe a tree:

```krb
enum Expr {
    Number(i64),
    Add(Expr, Expr),
    Neg(Expr),
}

fun eval(expr: Expr): i64 {
    return match (expr) {
        Expr::Number(n) => n,
        Expr::Add(left, right) => eval(left) + eval(right),
        Expr::Neg(inner) => 0 - eval(inner),
    };
}
```

An enum can have explicit numbers (`A = 1`) or variants with values, never both.
`enum E { A = 1, B(i64) }` is a compile error, and so is `as` on an enum with
values.

Printing or interpolating an enum with values needs `impl Display`, as for any
enum. Write it with a `match`:

```krb
impl Display for Shape {
    fun to_string(self): string {
        return match (self) {
            Shape::Circle(radius) => $"circle of radius {radius}",
            Shape::Rect { width, height } => $"{width} by {height} rectangle",
            Shape::Empty => "empty",
        };
    }
}
```

A list of enums prints each one with its `impl Display`, so
`[Shape::Empty, Shape::Circle(2.0)]` prints as `[empty, circle of radius 2]`.

`==` and `!=` compare two enums with values: they are equal when they are the
same variant and every value is equal. This works when each value is a number,
`bool`, `string`, `unit`, a tuple of those, or a struct or enum that
implements `Eq`. A list, an array, a function, or a struct without `impl Eq`
can't be compared, and the error names the variant and the type that stopped
it. Write `impl Eq` for the enum to compare it your own way.

Whether an enum gets this comparison is decided where it is declared. In a file
the order of declarations doesn't matter. In the REPL, enter the `impl Eq` for a
value's type before the enum that holds it.

## Destructuring

A `let` or `var` can take a value apart with a pattern. One statement then
declares a variable for each name in the pattern. This is called destructuring.
A pattern is written where the variable name would go, and it has the same
shape as the value it takes apart. There are patterns for
[structs](#struct-patterns), [tuples](#tuple-patterns),
[arrays](#array-patterns) and [lists](#list-patterns), and they nest.

`let` makes every variable immutable, and `var` makes every variable assignable.
Changing one doesn't change the value it came from. A pattern can't have a type,
and it needs a value to take apart. The value is evaluated once, and it can't use
the names the pattern declares.

### Struct Patterns

Write the struct's name and the fields in `{ }`.

```krb
struct Size {
    pub width: i64;
    pub height: i64;
}

fun main(): unit {
    let size = Size { width: 2, height: 3 };
    let Size { width, height } = size;

    @println(width * height); // 6
}
```

Each field becomes a variable with the field's name and type.

To use another name, write the new name after a colon: `Size { width: w }`.
A field can hold a pattern too, which destructures a struct, a tuple, an array or
a list inside a struct:

```krb
struct Point {
    pub x: i64;
    pub y: i64;
}

struct Rect {
    pub corner: Point;
    pub size: i64;
}

fun main(): unit {
    let rect = Rect { corner: Point { x: 1, y: 2 }, size: 5 };
    let Rect { corner: Point { x, y: top }, size } = rect;

    @println(x + top + size); // 8
}
```

The pattern has to list every field of the struct, and the value has to be that
struct. Reading a private field with a pattern follows the same rules as reading
it with `.`.

### Tuple Patterns

Write the names in `( )`, in the same shape as the tuple. Each name takes the
item in its place, and the pattern has to have as many items as the tuple. A pattern for one item needs the trailing comma, `(a,)`.

```krb
fun main(): unit {
    let (low, high) = (2, 9);
    let (name, (x, y)) = ("point", (3, 4));

    @println(high - low); // 7
    @println(name); // point
    @println(x + y); // 7
}
```

### Array Patterns

A pattern in `[ ]` takes the items of an array apart into new variables. Each
variable gets the array's item type, and the pattern has to name every item.

```krb
fun main(): unit {
    let scores = [100, 53, 77];
    let [first, second, third] = scores;
    let [[a, b], [c, d]] = [[1, 2], [3, 4]];

    @println(first + second + third); // 230
    @println(a + b + c + d); // 10
}
```

The length is part of an array's type, so the compiler knows when the pattern
has the wrong number of items. This is an error before the program runs:

```krb
fun main(): unit {
    let scores = [100, 53, 77];
    let [a, b] = scores; // Expected an array with 2 items, got [i64; 3].
}
```

To take only the first items, end the pattern with `..`. It stands for all the
items that are left. It has to be the last item in the pattern and it can't have a
name, so the items it covers can't be used. The array needs at least as many items
as the pattern names, and a shorter array is an error before the program runs:
`Expected an array with at least 3 items, got [i64; 2].`

```krb
fun main(): unit {
    let scores = [100, 53, 77];
    let [best, ..] = scores;

    @println(best); // 100
}
```

The pattern `[..]` fits any array. The pattern `[]` only fits an array with no
items, so it is an error for any other array.

A [list](#list-patterns) is taken apart with the same brackets, but its length
is only known while the program runs.

### List Patterns

A pattern in `[ ]` takes the items of a list apart into new variables. Each
variable gets the list's item type.

```krb
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];
    let [first, second, third, fourth] = scores;

    @println(first + fourth); // 141
}
```

A list can have any length, so the compiler can't know if the pattern fits. The
length is checked when the program runs, and if it is different the program
stops with an error:

```krb
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];
    let [a, b, c] = scores; // Expected a list with 3 items, got a list with 4 items.
}
```

To take only the first items, end the pattern with `..`. It stands for all the
items that are left. It has to be the last item in the pattern and it can't have a
name, so the items it covers can't be used. The list needs at least as many items
as the pattern names. A shorter list stops the program with
`Expected a list with at least 2 items, got a list with 1 item.`

```krb
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];
    let [best, second, ..] = scores;

    @println(best - second); // 47
}
```

Because the length is unknown, check it first when the list might be short:

```krb
fun main(): unit {
    let scores: [i64] = [100];

    if (scores.len() >= 2) {
        let [best, second, ..] = scores;

        @println(best - second);
    }
}
```

The pattern `[..]` fits any list. The pattern `[]` only fits an empty list, and
any other list stops the program.

An [array](#array-patterns) is taken apart with the same brackets, but its length
is part of its type, so a pattern with the wrong number of items is caught before
the program runs.

### Ignoring A Value

Write `_` in a pattern to take a value without naming it. It can appear any
number of times in one pattern, in a struct, tuple, array or list pattern, and
inside nested patterns. A struct pattern still has to list every field, so
write `field: _` for a field you don't need.

```krb
struct Point {
    pub x: i64;
    pub y: i64;
}

fun main(): unit {
    let Point { x, y: _ } = Point { x: 4, y: 5 };
    let (_, label, _) = (1, "total", 3);
    let [_, last] = [10, 20];

    @println(x); // 4
    @println(label); // total
    @println(last); // 20
}
```

`_` doesn't declare a variable, so it can't be read afterwards. A list pattern
with `_` still checks the length of the list. Outside a pattern `_` is an
ordinary name: `let _ = 5;` declares a variable called `_`.

### Patterns At The Top Level

A pattern can be used at the top level of a file, where it declares a global
for each name. Its value has to be a comptime value, like any top-level `let`
or `var`, and the names of a `let` pattern can be used by later comptime
values.

```krb
struct Size {
    pub width: i64;
    pub height: i64;
}

let Size { width, height } = Size { width: 2, height: 3 };
let area = width * height;

fun main(): unit {
    @println(area); // 6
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

## Traits

Traits are a way to define an interface for shared behavior.

```krb
trait Area {
    fun get_area(self): f64;
}

struct Square {
    pub let size: f64;
}

struct Rect {
    pub let width: f64;
    pub let height: f64;
}

impl Area for Rect {
    fun get_area(self): f64 =
        self.width * self.height;
}

impl Area for Square {
    fun get_area(self): f64 =
        self.size * self.size;
}

fun main(): unit {
    let square = Square { size: 10 };
    let rect = Rect { width: 5, height: 10 };

    @println($"Square: {square.get_area()}");  // Square: 100
    @println($"Rect: {rect.get_area()}");  // Rect: 50
}
```

#### Calling A Trait's Method By Name

A type's own method wins over a trait's method with the same name.
`Trait.method(value)` calls the trait's version.

Two traits can have a method with the same name. When a type implements both and
has no method of its own by that name, `value.label()` is an error that asks for
`Named.label(value)`. Static methods can't share a name this way.

```kirby
struct Point {
    pub var x: f64;
    pub var y: f64;
}

impl Point {
    pub fun to_string(self): string = "own";
}

impl Display for Point {
    fun to_string(self): string = "trait";
}

fun main(): unit {
    let p = Point { x: 1, y: 2 };

    @println(p.to_string()); // own
    @println(Display.to_string(p)); // trait
}
```

#### Traits On Primitive Types

A trait you declare can be implemented for `string`, `bool`, `unit` and every
number type.

```kirby
trait Describe {
    fun describe(self): string;
}

impl Describe for i64 {
    fun describe(self): string = $"number {self}";
}

impl Describe for string {
    fun describe(self): string = "text " + self;
}

fun main(): unit {
    @println(7.describe()); // number 7
    @println("hi".describe()); // text hi
}
```

The builtin traits below are already implemented for these types by the standard
library, and you can't implement them yourself. Lists and arrays can't implement
traits.

### Builtin Traits

These traits are always in scope:

| Trait     | Method                                | Used by               |
| --------- | ------------------------------------- | --------------------- |
| `Display` | `fun to_string(self): string`         | printing and `$"{x}"` |
| `Eq`      | `fun equals(self, other: Self): bool` | `==` `!=`             |
| `Ord`     | `fun cmp(self, other: Self): i64`     | `<` `>` `<=` `>=`     |
| `Default` | `fun default(): Self`                 | `Type.default()`      |
| `Add`     | `fun add(self, other: Self): Self`    | `+`                   |
| `Sub`     | `fun sub(self, other: Self): Self`    | `-`                   |
| `Mul`     | `fun mul(self, other: Self): Self`    | `*`                   |
| `Div`     | `fun div(self, other: Self): Self`    | `/`                   |
| `Mod`     | `fun mod(self, other: Self): Self`    | `%`                   |
| `Neg`     | `fun neg(self): Self`                 | `-` (negate)          |

```krb
struct Point {
    pub x: i64;
}

impl Display for Point {
    fun to_string(self): string = $"Point({self.x})";
}

fun main(): unit {
    @println(Point { x: 1 }); // Point(1)
}
```

Printing a list, an array or a tuple writes each item with its own `Display`,
however deeply they are nested. An item without a `Display` impl is printed as
it always was. Interpolation (`$"{x}"`) still doesn't accept a list, an array
or a tuple.

```krb
fun main(): unit {
    let points: [Point] = [Point { x: 1 }, Point { x: 2 }];

    @println(points); // [Point(1), Point(2)]
    @println((1, Point { x: 3 })); // (1, Point(3))
}
```

A generic struct can't implement a trait yet.

### Super Traits

Super traits are a way to declare that if you implement one trait, you must implement another.

```krb
trait Super {
    fun super(self): string;
}

trait Regular: Super {
    fun regular(self): string;
}

struct Value {}

impl Super for Value {
    fun super(self): string = "Super!";
}

impl Regular for Value {
    fun regular(self): string = "Regular!";
}

fun test[T: Regular](value: T): unit {
    @eprintln(value.super());
    @eprintln(value.regular());
}

fun main(): unit {
    let value = Value {};

    test(value);
}
```

`Ord` has a super trait of `Eq`.

```krb
struct Money {
  pub var cents: i64;
}

impl Eq for Money {
  fun equals(self, other: Self): bool = self.cents == other.cents;
}

impl Ord for Money {
  fun cmp(self, other: Self): i64 = self.cents - other.cents;
}

fun largest[T: Ord](a: T, b: T): T {
  if (a.cmp(b) >= 0) {
    return a;
  }

  return b;
}

fun same[T: Ord](a: T, b: T): bool = a.equals(b);

fun main(): unit {
  let m = largest(Money { cents: 5 }, Money { cents: 9 });
  @println(m.cents);
  @println(same(Money { cents: 1 }, Money { cents: 1 }));
  @println(same(Money { cents: 1 }, Money { cents: 2 }));
}
```

### Trait Bounds

A [generic function](#generic-functions) can say that its type has to implement a trait. Write the trait after a colon. The function can then call the trait's methods on that type.

```
// `Area` and `Rect` are declared above, under Traits
fun double_area[T: Area](shape: T): f64 = shape.get_area() * 2;

fun main(): unit {
    @println(double_area(Rect { width: 5, height: 10 }));  // 100
}
```

A call with a type that doesn't implement the trait is an error: `Rock doesn't implement Area, required by T.`

Use `+` to ask for more than one trait.

```
fun describe[T: Display + Eq](a: T, b: T): string {
    if (a.equals(b)) {
        return $"{a} is the same as {b}";
    }

    return $"{a} differs from {b}";
}
```

Structs and type aliases can have bounds too. An `impl` takes the bounds of its struct, so you don't write them again.

```
struct Labeled[T: Display] {
    pub var value: T;
}

impl Labeled[T] {
    pub fun label(self): string = $"<{self.value}>";
}
```

#### Operators

An operator on a struct calls a method of a trait: `a + b` calls `a.add(b)` from the `Add` trait. The traits are `Add`, `Sub`, `Mul`, `Div`, `Mod` (`+ - * / %`), `Neg` (unary `-`), `Eq` (`==` and `!=`) and `Ord` (`<`, `>`, `<=` and `>=`). A bound lets generic code use them, and numbers can be used with any of these bounds.

```
struct Vec2 {
    pub var x: f64;
    pub var y: f64;
}

impl Add for Vec2 {
    fun add(self, other: Self): Self =
        Vec2 { x: self.x + other.x, y: self.y + other.y };
}

fun sum[T: Add](a: T, b: T): T = a + b;

fun main(): unit {
    @println(sum(1, 2));                                   // 3
    let v = sum(Vec2 { x: 1, y: 2 }, Vec2 { x: 3, y: 4 }); // Vec2 { x: 4, y: 6 }
}
```

`==` on two structs calls their `equals`, so it follows the struct's `Eq` impl.

Calling a static trait method through a bound, like `T.default()`, isn't supported yet.

A primitive type can fill a bounded parameter when it implements the trait:
`"hi"` can be passed where `T: Display` is expected, and a number where
`T: Add` is. A primitive without the impl is an error, such as a string where
`T: Ord` is expected.

A list, array or tuple can't fill a bounded parameter yet, because none of them
has trait impls. `announce([90, 85, 70])` is the error `[i64; 3] doesn't
implement Display, required by T.`, even though `@println` can print it. Put the
bound on the items instead:

```
fun show_all[T: Display](items: [T]): string {
    var text = "";

    for (var i = 0; i < items.len(); i = i + 1) {
        text = text + items[i].to_string() + " ";
    }

    return text;
}

fun main(): unit {
    @println(show_all([90, 85, 70]));     // 90 85 70
    @println(show_all(["Ada", "Grace"])); // Ada Grace
}
```
