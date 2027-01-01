# Types

Kirby is a statically typed language.

## Primitive Types

Literal values have primitive types.

| Type                      | Example            |
| ------------------------- | ------------------ |
| `string`                  | `"Hello World"`    |
| `i64`, `i32`, `i16`, `i8` | `42`, `42i32`      |
| `u64`, `u32`, `u16`, `u8` | `42u8`             |
| `f64`, `f32`              | `1.2345`, `1.5f32` |
| `bool`                    | `true` / `false`   |
| `unit`                    | `()`               |
| `never`                   | none               |

`never` is the type of an expression that never finishes. See [Never](#never).

`expr as Type` converts a number to another number type. A value that doesn't fit
an integer type is an error when the program runs.

### Number Literals

A whole number literal is an `i64` unless it is used where another number type
is expected. Then it becomes that type, when its value fits exactly.

The expected type comes from an annotation, a parameter or return type, or the
other side of an arithmetic or comparison operator. It reaches through
brackets, `if`/`else` branches, `match` arms, a block's last value and
arithmetic made only of literals. The other branch of an `if`/`else`, the other
arms of a `match` and the other elements of an array literal count too. A plain
number in a `match` pattern takes the type of the matched value.

```
let half: f64 = 7 / 2;     // 3.5
let byte: u8 = 200 + 55;   // 255
let mixed = [1, 2.5];      // [f64; 2]
```

In a method call or a `Trait.method(value)` call, a number literal that the
method is called on takes the type of an argument that has to be the same type.

```
let x: u8 = 100;

5.max(x);          // a u8
Eq.equals(5, x);   // 5 is a u8
```

Variables, suffixed literals (`2i64`) and decimal literals keep their own type.

### Never

`never` is the type of an expression that never finishes, such as a call to a
function that ends the program. No value has this type.

`never` can be written as a function's return type or as a type argument, such
as `[never]`. It can't be written as the type of a variable, parameter, struct
field, tuple item or type alias. A variable with no written type can still get
`never` from its value, as in `let v = fail("x");`, and nothing can be stored in
it afterwards.

A `never` expression fits wherever any other type is expected. When the type of
an `if` or `match` is worked out from its branches, a branch of type `never` is
left out.

#### Functions that return `never`

A function that returns `never` can't use `return`. Every path through it has to
end by calling a function that returns `never`, such as `@panic`. A call to such
a function ends the path it is on, and an `if` or `match` whose every branch ends
a path is `never` too.

A function that returns `never` fits where a function with the same parameters
returns another type, in the branches of an `if` or `match` and as an item of an
array.

A method that returns `never` can implement a trait method that returns another
type, because a call to it never gives back a value of the wrong type. The
parameters have to match. The reverse is an error: a method that returns `i64`
can't implement a trait method that returns `never`.

#### A `never` value as an operand

| A `never` value used as                                                   | Accepted | Type of the result   |
| ------------------------------------------------------------------------- | -------- | -------------------- |
| An operand of arithmetic or unary `-`                                     | yes      | `never`              |
| An operand of a comparison                                                | yes      | `bool`               |
| An operand of `!`, `&&` or `\|\|`                                         | yes      | `bool`               |
| The condition of an `if` or `while`                                       | yes      | none                 |
| The value of a cast, `fail("x") as f64`                                   | yes      | the type cast to     |
| An index, `items[fail("x")]`                                              | yes      | the item type        |
| A `{}` placeholder in an interpolated string                              | yes      | `string`             |
| The value of a `match` with number, string, bool or enum variant patterns | yes      | the type of the arms |
| A field, a method, `.0`, a call, or an index into it                      | no       | error                |
| A tuple, list or struct pattern                                           | no       | error                |

Each accepted row holds because the program stops before the value is used. The
last two rows hold because a `never` value has nothing to take apart. An operator
still checks its other operand, as if the `never` operand had that operand's
type, so `true + fail("x")` is an error. The error names the types as written:
`got bool and never`.

#### Inside a list, array or struct

The rule that a `never` expression fits anywhere does not reach inside a list,
an array or a generic struct. A `[never]` is not accepted where `[i64]` is
expected, because a second name for the same list could add a number to it. It
is accepted where `[never]` is expected, and where `[T]` is expected with `T` a
type parameter.

A literal that can't be made, because a value in it is `never`, is `never` too.
That is an array literal whose values are all `never`, a tuple literal with a
`never` item, a generic struct literal whose type argument is `never`, and a
generic call that only a `never` argument fills, such as `wrap(fail("x"))`. Each
fits wherever another type is expected, so `[[fail("x")], [1]]` is
`[[i64; 1]; 2]` and `if (ready) { [fail("x")] } else { [1] }` is `[i64; 1]`.
This is not the same as a `[never]` that exists, such as a parameter: that one
can't be joined with `[i64]`, as above.

#### Type parameters and bounds

A value that is `never` doesn't decide a type that a later value can decide. In
`pick(fail("x"), 7)`, with `fun pick[T](first: T, second: T): T`, `T` is `i64`,
and `[fail("x"), 1]` is `[i64; 2]`. This applies to the type parameters of a
call, the type arguments of a struct literal and the item type of an array
literal. When every value is `never`, the type is `never`.

A `never` argument meets any trait bound of a type parameter, so
`show(fail("x"))` compiles for `fun show[T: Display](value: T)`.

### Lists

A list holds items that all share one type, and can grow and shrink. The type is written as the item type in brackets: `[i64]` is a list of `i64`, and `[[string]]` is a list of lists of `string`.

```
fun main(): unit {
    let numbers: [i64] = [1, 2, 3];
    let names: [string] = [];

    @println(numbers[0]);
}
```

A list can be taken apart with a pattern, such as `let [a, b] = names;`. See [Destructuring](#destructuring).

### Arrays

An array holds a fixed number of items that all share one type. The length is part of the type and is written after the item type: `[i64; 3]` is an array of three `i64`s. The length is a whole number literal, and `[i64; 0]` is allowed.

```
fun first(values: [i64; 3]): i64 {
    return values[0];
}
```

A literal such as `[1, 2, 3]` is an array of that many items, unless its type is asked for. With a list type expected, the same literal is a list, and with an array type expected it must have exactly that many items. An empty literal `[]` has no items to learn a type from, so it needs a type to be expected, and a list or an array type both work.

```
let a = [1, 2, 3];              // [i64; 3]
let b: [i64] = [1, 2, 3];       // [i64]
let c: [i64; 3] = [1, 2, 3];    // [i64; 3]
let d: [i64] = [];              // an empty list
let f = [];                     // error: no item type
let e: [i64; 2] = [1, 2, 3];    // error: 3 items
```

An index that is a number literal past the end of an array is an error when the program is compiled. Any other bad index is an error when the program runs.

Two array types are the same type when both the item type and the length match. `[i64; 3]` is not `[i64; 4]`, and neither is `[i64]`. A list is never accepted where an array is expected, and an array is never accepted where a list is expected.

An array can be taken apart with a pattern, such as `let [a, b] = pair;`. See [Destructuring](#destructuring).

### Tuples

A tuple holds a fixed number of items, and each item can have its own type. The
type is written as the item types in parentheses: `(i64, string)`. A tuple of one
item needs a trailing comma, both as a value, `(1,)`, and as a type, `(i64,)`.
`(x)` is `x` in parentheses, and `()` is `unit`. There is no empty tuple.

Two tuple types are the same type when they have the same item types in the same
order. A tuple type can be used wherever a type can, including inside lists,
arrays, structs, generics and type aliases.

An expected tuple type is passed on to each item of a literal, so a number takes
the type asked for. This reaches literals inside both branches of an `if`/`else`
and a block's last value. A literal compared with another tuple, or in one branch
of an `if`/`else`, takes the other side's item types, as plain numbers do.

An item is read by its position, starting at 0, as in `pair.0`. A position the
tuple doesn't have is an error when the program is compiled. A tuple can't be
indexed with `[]`, and its items can't be assigned, even in a `var`. A list held
in a tuple can still be changed.

```
fun main(): unit {
    let entry: (string, f64) = ("apples", 3);   // 3 is an f64
    let name = entry.0;                         // string

    entry.2;                                    // error: no field '2'
    entry.1 = 4;                                // error: can't be assigned
}
```

`==` and `!=` compare two tuples of one type item by item. Every item's type has
to implement `Eq`, including the items of a nested tuple, so a tuple holding a
function can't be compared. Each item is compared the way
`==` compares its type, which calls `equals` for a struct or a generic
parameter. Items are compared from the first, and stop at the first unequal pair.
Each side is evaluated once.

A tuple of up to 8 items implements `Display`, `Eq` and `Ord` when each of its
items does. `to_string()` and interpolation write it as `(1, a)`, with a one item
tuple as `(1,)`. `equals`, `cmp`, `<`, `>`, `<=` and `>=` compare the items from
the first, and the first item that differs decides. A tuple can fill a parameter
with a bound such as `T: Eq` and can be an item of a list, so
`[(1, 2), (3, 4)].contains((3, 4))` is `true`. A tuple with an item that has no
impl is an error that names the item, as in `Can't use '<' on (i64, Cell): Cell
doesn't implement Ord.`. A tuple of 9 or more items has no methods.

A tuple can be taken apart with a pattern, such as `let (a, b) = pair;`. See [Destructuring](#destructuring).

### Structs

Structs are referred to as a type by name. A field is declared with its name and
type. It is private and immutable unless it is declared with `pub` and `var`. Only
code in the struct's module, or in a `module` block inside it, can use a private
field. The same goes for a method without `pub`.

A struct, enum, trait or type alias can't be named like a built-in type: `unit`,
`never`, `bool`, `string` or a number type such as `i64`. A type parameter can.

```
struct Box {
    pub var value: f64;
}

fun main(): unit {
    let box: Box = Box { value: 100 };

    @println(box.value);
}
```

A field whose value is a variable of the same name can leave out the colon and
the value: `Box { value }` is `Box { value: value }`. It can be mixed with
other fields, as in `Point { x, y: 2 }`.

A struct can be taken apart with a pattern, such as `let Point { x, y } = point;`.
See [Destructuring](#destructuring).

#### Generic Structs

A struct can declare type parameters in brackets. They are written as
arguments when the type is used. `Box[f64]` and `Box[string]` are different
types, and the number of arguments has to match.

```
struct Box[T] {
    pub var value: T;
}

let a: Box[f64] = Box { value: 1 };
let b = Box { value: "hi" };     // Box[string]
let c: Box[string] = a;          // error: Expected Box[string], got Box[f64].
```

A literal works out its arguments from its fields. When a type is asked for,
the fields are checked against it, so the `1` above can be an `f64`. A
literal that can't work out an argument is an error.

An `impl` declares the same number of parameters, and they stand for the
struct's parameters in order. A method can declare more, which are numbered
after the impl's.

```
impl Box[T] {
    pub fun new(value: T): Self[T] = Self { value: value };
    pub fun get(self): T = self.value;
    pub fun map[U](self, f: fun (T) => U): Self[U] = Self.new(f(self.value));
}

fun main(): unit {
    let box = Box.new(5);            // Box[i64]
    let text = box.map(fun (n: i64): string { "n" });   // Box[string]
}
```

In a type, `Self[T]` is the struct with arguments and a plain `Self` is
`Box[T]`. In an expression, `Self` and `Box` are the struct itself, and a
call or literal works out the arguments.

A trait impl for a generic struct lists its type parameters after `impl`, and
puts its bounds there. The struct itself needs no bound:

```
impl[T: Display] Display for Box[T] {
    pub fun to_string(self): string = "Box(" + self.value.to_string() + ")";
}
```

The names after the struct are the impl's parameters, in the struct's order, and
the impl covers every argument. `Box[i64]` has `to_string` because `i64` has
`Display`, and `Box[Point]` doesn't when `Point` has none: calling it is `Can't
call 'to_string' on Box[Point]: Point doesn't implement Display, required by T.`,
and `Box[Point]` doesn't fill a `Display` bound. An impl for only some arguments,
as in `impl Display for Box[string]`, isn't supported. A struct implements a
trait once, whatever the bounds. The struct's own bounds apply to the impl too.

A call can't be given type arguments, so `identity[i64](3)` is an error. A trait
is the one exception, and writes them after `::`, as in
`Source::[i64].next(counter)`: they say which impl of the trait is meant, and the
type has to implement the trait with them. The
arguments fill the type parameters, or the type the result is used as does, as
in `let items: [i64] = empty();`.

A type parameter hides any type of the same name inside its declaration: a
struct, a type alias, or a type such as `string` or `i64`. In
`fun id[string](x: string): string`, `string` is the parameter, so the function
takes any type. A parameter can't be given type arguments, and `Self` can't be
its name.

### Enums

An enum is a type with a fixed set of variants. A variant is written with `::`.

```
enum Color {
    Red,
    Green,
}

impl Display for Color {
    fun to_string(self): string = if (self == Color::Red) "red" else "green";
}

fun main(): unit {
    let color: Color = Color::Red;

    @println(color);                  // red
    @println(color == Color::Green);  // false
}
```

An enum needs at least one variant, and can't name one twice. It shares the
structs' names, so an enum and a struct can't have the same name.

`::` is only for variants, and `.` is for methods, so `Color.Red` is an error.
`Self::Red` and an alias of the enum, `Colour::Red`, work too.

`==` and `!=` compare which variant two values are. An enum satisfies an `Eq`
bound when it has no values, or when every value it holds can be compared (see
Variants With Values below). An `impl Eq` replaces the comparison:

```
impl Eq for Color {
    fun equals(self, other: Self): bool = true;
}
```

An enum takes `impl` and `impl Trait for` blocks the way a struct does. Other
operators need their trait. A static method can't have the name of a variant. An
instance method can.

Printing an enum with `@print`, `@println`, `@eprint` or `@eprintln`, or
interpolating it, needs `impl Display`.

#### Variants With Values

A variant can hold values. `Circle(f64)` holds positional values and
`Rect { width: f64, height: f64 }` holds named ones. Both take a trailing comma
and hold at most 255 values. An enum can mix them with variants that hold none,
but it can't also have numbers.

A variant is built by calling it, `Shape::Circle(2.0)`, or by naming every value,
`Shape::Rect { width: 3.0, height: 4.0 }`. Each value has to fit its declared
type. Named values can be written in any order, and are worked out in the order
written. A variant that holds values can't be written without them, so
`let make = Shape::Circle;` is an error.

The values are read with a `match`. An arm's pattern lists a pattern for each
value, in the brackets the variant was declared with: `Shape::Circle(radius)`
for positional values and `Shape::Rect { width, height: 0.0 }` for named ones.
Named values can be listed in any order, but all of them have to be listed, and
`_` takes a value without declaring a variable. A pattern for a value can be a
name, `_`, a literal or another pattern, as in `Shape::Group { inner:
Shape::Circle(radius) }`. A variant that holds values can't be matched without
its brackets, and one that holds none can't have them. Values can only be read
in a pattern: `shape.0` and `shape.width` are errors.

A `match` has to cover every value of a variant, not just the variant. When a
case is left out, the error shows it, such as
`This match doesn't cover Shape::Circle(_).`, and an arm that earlier arms
already cover is an error.

`==` and `!=` work on an enum with values when every value it holds can be
compared, which is a number, `bool`, `string` or `unit`, a tuple of those, or a
struct or enum that implements `Eq`. This includes an enum that holds itself.
Two values are equal when they are the same variant and each value is equal,
using the value's own `impl Eq` when it has one. Such an enum satisfies an `Eq`
bound and has an `equals` method. Whether it gets one is decided where the enum
is declared. In a file the order of declarations doesn't matter, but in the REPL
an `impl Eq` for a value's type has to be entered before the enum that holds it.

An enum that holds a value that can't be compared, such as a struct with no
`impl Eq` or a list, needs an `impl Eq` for `==`, which replaces the generated
one. The error names the variant and the type that stops it:
`Shape needs 'impl Eq for Shape' to support '==', because variant 'Owned' holds
a Handle, which doesn't implement Eq.` The ordering operators need `impl Ord`.

#### Generic Enums

An enum can take type parameters, written in brackets after its name, with
bounds as on a struct. The variants use them, and a type gives them when the enum
is used, as in `Reading[f64]`.

```kirby
enum Reading[T] {
    Missing,
    Value(T),
}

enum Caption[T: Display] {
    Blank,
    Shown(T),
}
```

`Reading[f64]` and `Reading[string]` are different types. An alias can name one,
as in `type WholeReading = Reading[i64];`. A generic enum can't be written without its
arguments: `let a: Reading = ...` is `'Reading' needs 1 type argument(s).`

A variant is built the way a struct literal is. The type it is used for fills in
the type arguments, so `let a: Reading[f64] = Reading::Value(1)` holds `1.0`. With no
type, they come from the values: `Reading::Value("sunny")` is a `Reading[string]`,
and `Measurement::Sample { amount: 12.5, symbol: "mm" }` fills each parameter from its
field. When a type argument can't be known, such as the one in `Reading::Missing`
with nowhere to take it from, the error is `Can't tell the type arguments of
'Reading'. Give the variable a type, such as 'Reading[i64]'.` The type reaches
through `if`/`else` branches, `match` arms and a block's last value, so a function
declared to return `Reading[f64]` can build its variants in them. A function call
checks a variant with no values after its other arguments, so in
`valueOr(Reading::Missing, "unknown")` the `Reading::Missing` is a `Reading[string]`.
A list literal, a struct literal, the branches of an `if`/`else` and the arms of a
`match` do the same, so `[Reading::Missing, Reading::Value(3)]` is a `[Reading[i64]]`.
Tuple items are not alike, so `(Reading::Missing, Reading::Value(3))` still needs a type.

A `match` gives each value the type the arguments make it, so `Reading::Value(degrees)`
on a `Reading[f64]` makes `degrees` an `f64`, and the error for a missing case
names the type: `This match doesn't cover Reading[f64]::Value(_).`

`impl Reading[T]` adds methods. It names the enum's parameters, in order, and
takes their bounds from the enum, so `impl Caption[T: Display]` is an error and
`impl Caption[T]` can use `T`'s `Display`. `Self` is the enum with those
parameters, so `Self::Value(value)` builds a `Reading[T]`. A static method is
called with a dot, `Reading.record(4.5)`. A trait can be implemented for the
enum, with bounds on the impl, as in `impl[T: Display] Display for Reading[T]`.
`Reading[Photo]` then has no `to_string` when `Photo` doesn't implement `Display`.

#### Option

`Option[T]` is a generic enum declared in the standard library, so a program uses
it with no import:

```kirby
enum Option[T] {
    None,
    Some(T),
}
```

A program can declare its own `Option`, which then wins in that file. The standard
one is a different type, and natives still give it.

`??` takes the value out of an `Option[T]`. The left side is an `Option[T]` and
the right side is the fallback, a `T`. The result is a `T`: the value when the
left side is `Some`, and the fallback when it is `None`. The fallback is only run
when it is needed.

```kirby
let pages: Option[i64] = Option::None;
let total: i64 = (pages ?? 0) + 10; // 10
```

A fallback of the wrong type is the usual mismatch: `pages ?? "unknown"` is
`Expected i64, got string.` `??` takes off one `Option`, so on an
`Option[Option[i64]]` the fallback is an `Option[i64]`. A chain such as
`hardcover ?? paperback ?? 0` groups to the right, so it gives the first
`Option` that holds a value, and `0` when none does.

`Option` has the methods `expect`, `is_none`, `is_some`, `map`, `unwrap`,
`unwrap_or` and `unwrap_or_else`. The natives that may find nothing return one:
`@argv`, `@prompt`, `@getenv`, `@str_index_of`, `@list_index_of` and `@list_pop`,
and so do the list methods `pop` and `index_of`. `??` on any other type is a
compile error: `'??' needs an Option on its left, got i64.`

#### Result

`Result[T, E]` is a generic enum declared in the standard library next to `Option`.
It is for something that can fail: `Ok(T)` holds the value it made, and `Err(E)`
holds the error.

```kirby
enum Result[T, E: Display] {
    Err(E),
    Ok(T),
}
```

`Err` comes first, as in the design sketch for enums. The order only matters to a
program that reads variant numbers.

```kirby
fun halve(count: i64): Result[i64, string] {
    if (count % 2 != 0) {
        return Result::Err($"{count} is odd");
    }

    return Result::Ok(count / 2);
}
```

Both type parameters have to be known to build a variant. `Result::Ok(200)` with no
type to take them from is `Can't tell the type arguments of 'Result'.`, because
the error type isn't in the value, and the same goes for `Result::Err("lost")`
and the value type. A function's return type, a variable's type or a parameter's
type tells them. A program can declare its own `Result`, which then wins in that
file.

The error type has to implement `Display`, so that `unwrap` and `expect` can show
it. `Result[i64, Failure]` with a `Failure` that has no `Display` is `Failure
doesn't implement Display, required by Result.`, and a generic function that takes
a `Result[T, E]` writes `E: Display` too. The methods are `expect`, `expect_err`,
`is_err`, `is_ok`, `map`, `map_err`, `unwrap`, `unwrap_err`, `unwrap_or` and
`unwrap_or_else`. A `Result` has `Display`, printed as `Ok(4)` or `Err(7 is odd)`,
and `Eq`, each needing the same of its value and its error.

The natives that talk to the outside world return a `Result[T, string]`, where the
`Err` holds text that says what went wrong: `@parse_int`, `@parse_float`,
`@read_file_to_string`, `@write_string_to_file` and `@setenv`. The last two hold
`Result[unit, string]`. There is no `?` operator. `??` takes an `Option`, not a `Result`.

#### Variant Numbers

An enum's variants have numbers when it writes a number type, as in
`enum(u8) Color`, or any variant's value. Otherwise they have none.

```
enum(u16) Status {
    Ok = 200,
    Created,          // 201
    NotFound = 404,
}

fun main(): unit {
    @println(Status::Created as u16);  // 201
    @println(Status::Created as i64);  // 201
}
```

- The numbers are whole numbers of one type: the one written after `enum`, or
  else that of the first value with a suffix, such as `4u8`, or else `i64`. A
  suffix that differs from it is an error.
- A value is a number literal, which can start with `-`.
- A variant without a value is one more than the variant before it. The first
  one starts at 0.
- Each number has to fit the type, and no two variants can share one.

A variant can be cast with `as` to a whole number type that holds the numbers
of all the enum's variants. This is checked when the program is compiled, so
`Status::Ok as u8` is an error, as `NotFound` is 404. An enum without numbers,
and any other target type, can't be cast to. A number can't be cast to an enum.

A numbered enum is still its own type: `status == 200` is an error.

### Generic Functions

A function can declare type parameters after its name. A call fills each one
in from its arguments, the first argument that mentions it fills it, and every
later argument has to agree. So does every other place in the same argument, such
as both items of a value passed to a `(T, T)` parameter.

```
fun id[T](x: T): T = x;
fun first[T](xs: [T]): T = xs[0];
fun apply[T, U](x: T, f: fun (T) => U): U = f(x);

fun main(): unit {
    let a = id(5);                  // i64
    let b: string = id(5);          // error: Expected string, got i64.
}
```

A parameter that appears in the signature but that no argument fills in is an
error: `Can't tell what 'T' is from the arguments.`. A parameter that isn't in
the signature at all is never asked for.

A parameter only the return type mentions is filled in from the type the call
is expected to return, when there is one:

```
fun empty[T](): [T] = [];

fun main(): unit {
    let a: [i64] = empty();    // T is i64
    let b = empty();           // error: Can't tell what 'T' is from the arguments.
}
```

A method works the same way, so `let s: Stack[i64] = Stack.new();` fills in
the `T` of `fun new(): Self[T]`.

Inside the function, each parameter is one type that is only equal to itself.
A value of that type can be passed around, returned and stored, but it can't
be added, indexed or have a method called on it, because nothing says its type
supports that. A [trait bound](#trait-bounds) is the exception: it allows the
methods of its trait. The error is reported in the function, not at the call.

```
fun add[T](a: T, b: T): T = a + b;   // error: '+' needs two numbers ... got T and T.
fun bad[A, B](a: A): B = a;          // error: Expected type parameter B, got type parameter A.
```

A generic function can also be used as a value where a function type is
expected. The expected type fills in the function's type parameters, and the
result has to match. Here `id` is the function declared above, and its `T`
becomes `i64`.

```
fun id[T](x: T): T = x;

let f: fun (i64) => i64 = id;       // ok
let g: fun (i64) => string = id;    // error: Expected fun (i64) => string, got fun (i64) => i64.
```

A generic method works the same way, such as `Box.new` for a method declared
`fun new(value: T): Self[T]`.

Where something other than a function is expected, a generic function is an
error, such as `let n: i64 = id;`.

With no expected type, as in `let h = id;`, `h` stays generic and each call
fills in its type parameters.

A generic function is compiled once, and the same code runs for every type.

### Methods On Primitive Types

A primitive type has methods that are written in Kirby, in an `impl` block in
the standard library:

```
impl string {
    pub fun len(self): i64 = @str_len(self);
}
```

`"abc".len()` calls it. Only the standard library can write these blocks. In a
user file they are the error `Only the standard library can add methods to
'string'.`. They work for `string`, `bool`, `unit` and every number kind (`i64`, `u8`, `f64` and
the rest), with methods that take `self`. Lists and arrays have them too, see
[Methods On Lists And Arrays](#methods-on-lists-and-arrays). A method belongs to its own type, so a method of `f64` can't be called
on an `i64`. A call to a method is compiled as a plain function call with the
value as the first argument.

A method can also be used as a value. It keeps the value it was taken from, which
is worked out at that moment:

```
var text = "ab";
let len = text.len;
text = "abcd";
@println(len()); // 2
```

A static method is a value too, as in `let zero = f64.default;`.

The number types have these methods:

| Type                      | Methods                                                               |
| ------------------------- | --------------------------------------------------------------------- |
| `f64`                     | `abs`, `ceil`, `floor`, `max`, `min`, `pow`, `round`, `sqrt`, `trunc` |
| `f32`                     | the same as `f64`                                                     |
| `i8`, `i16`, `i32`, `i64` | `abs`, `max`, `min`                                                   |
| `u8`, `u16`, `u32`, `u64` | `max`, `min`                                                          |

The `f64` methods do what the native functions of the same name do. An `f32`
method does its math as an `f64` and converts the result back, so a result that
doesn't fit in an `f32` is an error. An integer `abs` of the smallest value, such
as `-128` for an `i8`, is an overflow error. `string` has `len`. `bool` and
`unit` only have the methods of their traits.

Inside the block, `Self` is the primitive type, so `other: Self` is a `u8`
in `impl u8`. A primitive has no fields or static methods, so `Self { }`
and `Self.name()` are errors.

These types can also implement traits:

```
impl Display for string {
    fun to_string(self): string = self;
}
```

`"abc".to_string()` is a plain call of the function `string.Display.to_string`.
The impl must give every method the trait asks for, with the trait's signature,
except that a method may return `never` where the trait method returns another
type. A type implements a trait once. A trait with a supertrait needs an impl of
the supertrait too. A method of the type itself wins over a trait method of the
same name. A static method of a trait is called on the type's name: `f64.default()` is `0`. Inside the impl, `Self.default()` does the same. A variable with the same name as the type wins over the type name.

The standard library implements these traits:

| Type                          | Traits                                                               |
| ----------------------------- | -------------------------------------------------------------------- |
| every number type             | `Display`, `Eq`, `Ord`, `Default`, `Add`, `Sub`, `Mul`, `Div`, `Mod` |
| signed integers, `f64`, `f32` | `Neg`                                                                |
| `string`                      | `Display`, `Eq`, `Default`, `Add`                                    |
| `bool`                        | `Display`, `Eq`, `Default`                                           |
| `unit`                        | `Display` (`()`), `Eq`, `Ord`, `Default`                            |

Only the standard library can implement these, so `impl Display for i64` in a
user file is the error `Only the standard library can implement 'Display' for
'i64'.`. A program can implement the traits it declares itself:

```
trait Describe {
    fun describe(self): string;
}

impl Describe for i64 {
    fun describe(self): string = $"number {self}";
}

fun main(): unit {
    let n: i64 = 7;
    @println(n.describe()); // number 7
}
```

An impl for a built-in type has no type parameters.

`string` has no `Ord` because there is no `<` on strings yet, and `bool` has no `Ord`. `cmp` returns `-1`, `0` or `1`. On a float, `cmp` sorts `NaN` below every number and level with `NaN`. `<`, `<=`, `>` and `>=` written between two floats are `false` with `NaN`, but in a generic function they go through `cmp` and follow its order.
A primitive with an impl of a trait can fill a type parameter bounded by it, as in `fun show[T: Display](value: T)` called with `5` or `"a"`.

#### Methods On Lists And Arrays

A list or an array has methods in the same way. The impl declares its
parameters right after `impl`, then names the type it is for. `impl[T] [T]` is
for every list and `impl[T, const N] [T; N]` for every array:

```
impl[T] [T] {
    pub fun len(self): i64 = @list_len(self);
    pub fun copy(self): [T] = @list_copy(self);
}

impl[T, const N] [T; N] {
    pub fun len(self): i64 = @arr_len(self);
    pub fun copy(self): [T; N] = @arr_copy(self);
    pub fun concat[const M](self, other: [T; M]): [T] = @arr_concat(self, other);
}
```

`T` stands for the item type of the value the method is called on, so `pop` of a
`[string]` gives a `string`. `const N` declares a parameter that is an array
length instead of a type, so `copy` of a `[i64; 3]` gives a `[i64; 3]`. An
impl that doesn't need the length writes `_` (`impl[T] [T; _]`), and then no
signature can mention it. An array impl can't be for one length, such as
`[T; 3]`. Every parameter the impl declares has to be used by its type, and the
names are free to choose.

A method declares its own parameters after its name, as in
`fun pick[U](self, extra: U): U`, and can't reuse a name of its impl. `Self` is
the receiver's type. `impl[T] [T]` and `impl[T, const N] [T; N]` are separate,
so the same method name can be in both.

A list gets `len`, `is_empty`, `push`, `pop`, `insert`, `remove`, `clear`,
`contains`, `copy`, `reverse`, `slice` and `concat`. An array gets `len`,
`contains`, `copy`, `reverse`, `slice`, `concat` and `to_list`. Each calls the
native function of the same name. The ones that return a list (`slice`,
`concat`, `to_list` of an array) return a list and not an array.

Only the standard library can write these blocks. A user file can implement a
trait it declares for a list or array, as in `impl[T: Display] Describe for
[T]`, and gets `Only the standard library can add methods to '[T]'.` for a block
without a trait and `Only the standard library can implement 'Display' for
'[T]'.` for a builtin one. The item has to be a type parameter, so `impl[T]
Describe for [string]` is an error, as is `[Box[T]]`, while the `string` of
`impl[string] [string]` is a parameter. A list and an array are separate impls,
a list implements a trait once, and a method of the list itself wins over a
trait method of the same name. There are no
static methods. The parameters can have bounds, as in `impl[T: Display] [T]`,
and the methods of that block can be called only when the item type meets them.
Calling one on a list that doesn't is `Can't call 'join' on [Cell]: Cell doesn't
implement Display, required by T.`. A method name is declared once, so a bound
belongs to a block and a list can have several blocks. A trait impl can have
bounds too, as in `impl[T: Eq] Eq for [T]`. Its supertrait impl has to cover
every list the impl does, so `impl[T: Ord] Ord for [T]` is met by
`impl[T: Eq] Eq for [T]`, because `T: Ord` gives `Eq`.

#### Impls For Tuples

A tuple is written in an impl with one type parameter for each item, in order,
and a one item tuple keeps its comma: `impl[A, B] Describe for (A, B)` and
`impl[A] Describe for (A,)`. Each size is its own impl, up to 8 items, because
`(A, B)` and `(A, B, C)` are different types. The standard library writes
`Display`, `Eq` and `Ord` for each size. A user file can implement a trait it
declares for a tuple, with bounds as in `impl[A: Display, B: Display] Describe
for (A, B)`, and gets the same errors as for a list for a block without a trait
and for a built-in trait. The items have to be distinct type parameters, so
`impl[A] Describe for (A, A)` and `impl[A] Describe for (A, i64)` are errors,
and so is a tuple of more than 8 items. A trait is implemented once for each
size.

A list or array can fill a type parameter bounded by a trait when an impl exists
and its item type meets that impl's bounds, however deeply the lists are nested.
The standard library has `Display` (written `[a, b]`, as `@println` writes it),
`Eq` and `Ord` for lists and arrays, each needing the same of the items. `[Cell]`
where `T: Display` is expected is `[Cell] doesn't implement Display, required by
T.` when Cell has no `Display`, and `[[Cell]]` is refused too.

`==` and `!=` on two lists, or two arrays of one length, compare the items in
order with their `Eq`, and `<`, `>`, `<=`, `>=` and `cmp` compare the first
items that differ, with the shorter list first when one starts the other. An
item without the trait is `Can't use '==' on [Cell]: Cell doesn't implement
Eq.`. `contains` and `index_of` use `Eq` too. A list and an array are never
compared with each other. The print functions still write a list themselves.

### Traits

A trait declares required methods for a type to implement.

```
trait Describe {
    fun describe(self): string;
}

struct Point {
    pub var x: f64;
    pub var y: f64;
}

impl Describe for Point {
    fun describe(self): string = "Point";
}

fun main(): unit {
    @println((Point { x: 1, y: 2 }).describe());
}
```

#### Calling A Trait's Method By Name

When a type has a method of its own with the same name as a trait's method, the
type's own method wins, so `point.to_string()` calls it. `Trait.method(value)`
calls the trait's version instead:

```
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

    @println(p.to_string());           // own
    @println(Display.to_string(p));    // trait
}
```

The value is the first argument, and the others follow it, so
`Scale.scale(a, 3)` is the trait's `scale` called on `a` with `3`. It works for
a struct, for a primitive that implements the trait (`Display.to_string(7)`), and
for a value of a type parameter whose bound includes the trait. It is an error
when the value's type doesn't implement the trait (`i64 doesn't implement
Greet.`), when the trait has no such method, and for a static method of the
trait, which is called on a type. A method named through its trait has to be
called, so `let f = Greet.hello;` is an error.

Code that is written for a trait always runs the trait's version. A call
through a type parameter's bound (`x.to_string()` with `T: Display`), an
operator (`a + b` runs `Add`'s `add`, `==` runs `Eq`'s `equals`) and printing
(`@println(point)` and `$"{point}"` run `Display`'s `to_string`) all do, even
when the type has its own method with the same name. At run time a struct keeps
each trait method under the trait's name, such as `Display.to_string`, and these
calls use it. The method is also stored under its plain name, unless the type has
its own method of that name, so `p.to_string()` above runs the type's own method
no matter which impl was loaded first.

#### Builtin traits

The builtin traits, which are always in scope, are `Display`, `Eq`, `Ord`, `Default`, and the operator traits `Add`, `Sub`, `Mul`, `Div`, `Mod` and `Neg`.

They are declared in the standard library. A file can declare a trait with the
same name, which then wins in that file. The operators keep using the standard
one.

##### Eq

```
trait Eq {
    fun equals(self, other: Self): bool;
}
```

```
struct Box {
    pub var value: f64;
}

impl Eq for Box {
    fun equals(self, other: Self): bool = self.value == other.value;
}

fun main(): unit {
    let a = Box { value: 100 };
    let b = Box { value: 100 };

    a.equals(b); // true
}
```

##### Default

```
trait Default {
    fun default(): Self;
}
```

```
struct Box {
    pub var value: f64;
}

impl Default for Box {
    fun default(): Self = Self { value: 0 };
}

fun main(): unit {
    let box = Box.default();

    @println(box.value); // 0
}
```

##### Display

```
trait Display {
    fun to_string(self): string;
}
```

```
struct Box {
    pub var value: f64;
}

impl Display for Box {
    fun to_string(self): string = @number_to_string(self.value);
}

fun main(): unit {
    let box = Box { value: 123 };

    box.to_string(); // "123"
}
```

##### Ord

```
trait Ord: Eq {
    // Negative when self comes first, zero when equal, positive when other
    // comes first
    fun cmp(self, other: Self): i64;
}
```

```
struct Box {
    pub var value: i64;
}

impl Eq for Box {
    fun equals(self, other: Self): bool = self.value == other.value;
}

impl Ord for Box {
    fun cmp(self, other: Self): i64 = self.value - other.value;
}

fun main(): unit {
    let a = Box { value: 100 };
    let b = Box { value: 123 };

    a.cmp(b); // -23
}
```

##### Operator traits

An operator on structs calls a method of a trait. `a + b` calls `a.add(b)`, so
a struct supports `+` by implementing `Add`.

| Operator          | Trait | Method                                |
| ----------------- | ----- | ------------------------------------- |
| `+`               | `Add` | `fun add(self, other: Self): Self`    |
| `-`               | `Sub` | `fun sub(self, other: Self): Self`    |
| `*`               | `Mul` | `fun mul(self, other: Self): Self`    |
| `/`               | `Div` | `fun div(self, other: Self): Self`    |
| `%`               | `Mod` | `fun mod(self, other: Self): Self`    |
| `-` (negate)      | `Neg` | `fun neg(self): Self`                 |
| `==` `!=`         | `Eq`  | `fun equals(self, other: Self): bool` |
| `<` `>` `<=` `>=` | `Ord` | `fun cmp(self, other: Self): i64`     |

`a != b` is `!a.equals(b)`. `a < b` is `a.cmp(b) < 0`, and `<=`, `>` and `>=`
compare the result of `cmp` with 0 the same way.

```
struct Vec2 {
    pub var x: f64;
    pub var y: f64;
}

impl Add for Vec2 {
    fun add(self, other: Self): Self =
        Vec2 { x: self.x + other.x, y: self.y + other.y };
}

fun main(): unit {
    let sum = Vec2 { x: 1, y: 2 } + Vec2 { x: 3, y: 4 };   // Vec2 { x: 4, y: 6 }
}
```

Both sides have to be the same struct. A struct without the trait is an error:
`Money doesn't implement Add, required by '+'.`

Numbers have these traits built in, so a number can fill a parameter bounded by
one of them (see [Trait Bounds](#trait-bounds)), and `neg` is only for signed
numbers. Number operators that don't go through a bound still compile to the
built-in instructions, so plain number arithmetic costs nothing extra.

#### `Self`

`Self` is a special type/value in `impl` blocks. It is an alias for the type the
block is for: a struct, a primitive, or in the standard library a list or array. In
a trait's method signatures, `Self` is the type that implements the trait.

```
struct Point {
    pub var x: f64;
    pub var y: f64;
}

impl Point {
    pub fun origin(): Self = Self { x: 0, y: 0 };

    pub fun translate(self, dx: f64, dy: f64): Self =
        Self { x: self.x + dx, y: self.y + dy };
}

fun main(): unit {
    var p = Point.origin().translate(3, 4);
}
```

#### Traits With Type Parameters

`trait Source[T]` declares type parameters after the trait's name. A method signature in the
trait can use them. An impl gives one argument for each, `impl Source[i64] for Counter`, and the
trait's method types are then read with the arguments put in place of the parameters.

```
trait Source[T] {
    fun next(self): T;
}

impl Source[i64] for Counter {
    pub fun next(self): i64 = self.count;
}
```

An impl with the wrong number of arguments is the error `'Source' takes 1 type argument(s), but
this impl gives 0.`, and arguments for a trait with no parameters are `'Describe' has no type
parameters, so it takes no arguments.` A method that doesn't fit the trait with the arguments put
in is `'next' doesn't match trait 'Source': expected fun () => i64, got fun () => string.`

`Source.next(counter)` calls the method of the impl the value's type has. The parameters are
numbered from 0 in the order they are written, as a generic struct's are.

A bound can give a trait its arguments, `S: Source[i64]`, on a function or method. Each argument is
a type that can name any parameter of the same list. A type meets the bound when it implements the
trait with arguments equal to those, so `Counter` with only `impl Source[string]` is `Counter
implements Source[string], not Source[i64], required by S.` In a call, a parameter only a bound
names is filled in from the impl: `fun first[T, S: Source[T]](source: S): T` called with a `Counter`
that implements `Source[i64]` makes `T` an `i64`. Inside the body, a method of the bound is read with
the arguments put in. A bound has to give as many arguments as the trait has parameters, and a trait
with parameters can only be a bound once for a parameter. A bound with arguments on a struct, type
alias or impl is the error `A bound with type arguments isn't supported here yet. Only a function or
method can have one.`

A struct or enum can implement a trait with parameters more than once when the arguments differ, as in
`impl Source[i64] for Counter` together with `impl Source[string] for Counter`. The same arguments
twice is `'Counter' already implements 'Source[i64]'.` A method call picks the impl whose parameters take the arguments, and then the one whose
result the call's expected type accepts, as `let n: i64 = counter.next();` does. When neither decides, it is
the error `Method 'next' is in both Source[i64] and Source[string]. Call it as 'Source::[i64].next(value)'.`,
and `Source::[i64].next(counter)` picks one. A bound with arguments such as `S: Source[i64]` picks the
impl with those arguments. A bound that leaves them open, such as `S: Source[T]`, can't be filled by a
type with several impls, because the generic body can't tell which to run. Two impls can't both give a
static method of one name, since no value picks between them. A generic struct's impl covers every
argument, so it can't have a second impl of the same trait. Lists, arrays, tuples and primitives
implement a trait once.

At run time an impl for known types names its methods `Source[i64].next`, which also becomes
`Source.next` if no other impl has it. An impl that leaves the arguments open, as in
`impl[T] Source[T] for Box[T]`, has only `Source.next`, and a call that asks for `Source[i64].next`
falls back to it.

The type parameters of a trait:

- can't have bounds: `trait Source[T: Display]` is a parse error
- can't be the same name twice
- stand for the arguments only inside the trait's own method signatures

#### Supertraits

`trait Sub: Super` declares that an `impl Super for X` must exist for any
`impl Sub for X`.

```
trait Named {
    fun name(self): string;
}

trait Titled: Named {
    fun title(self): string;
}
```

A type that implements `Titled` must implement `Named` too. The builtin `Ord`
has the supertrait `Eq`.

#### Limitations

- Traits can be implemented for structs, enums, `string`, `bool`, `unit` and the number kinds. Only the standard library can implement a builtin trait for a type that isn't a struct, and only it can implement them for lists and arrays when the trait is a builtin one
- A struct or enum can implement a trait with type parameters once for each set of arguments. Any other type, and a generic struct, implements a trait once
- A trait with type parameters can't be a supertrait, and its parameters can't have bounds
- If a struct's impl block implements a method of the same name as a trait, `value.method()` calls the struct's own method. Use `Trait.method(value)` to call the trait's version, see [Calling A Trait's Method By Name](#calling-a-traits-method-by-name).
- Two traits can give one type instance methods of the same name. A call such as `value.label()` is then the error `Method 'label' is in both Named and Titled. Call it as 'Named.label(value)'.`, unless the type has its own method of that name. Two traits can't give one type static methods of the same name, and a name can't be both an instance method and a static method on one type. Both are compile errors.

### Trait Bounds

A type parameter can name a trait that its type must implement. The trait is
written after a colon, and `+` asks for more than one. Functions, methods,
structs and type aliases can have bounds.

```
trait Shape {
    fun area(self): f64;
}

struct Square {
    pub var side: f64;
}

impl Shape for Square {
    fun area(self): f64 = self.side * self.side;
}

struct Rock {
    pub var weight: f64;
}

fun describe[T: Shape](shape: T): f64 = shape.area();

fun main(): unit {
    describe(Square { side: 2 });   // ok
    describe(Rock { weight: 1 });   // error: Rock doesn't implement Shape, required by T.
    describe(5);                    // error: i64 doesn't implement Shape, required by T.
}
```

A call is checked once its arguments have filled in the parameter. The error
points at the first argument that mentions the parameter, or at the call when
only the type the call is expected to return filled it. A generic function used
as a value is checked the same way, so `let f: fun (Rock) => f64 = describe;` is
the same error.

Inside the function, a value of the parameter's type has the methods of its
traits and nothing else. It also has the methods of the traits' supertraits, so
`T: Ord` gives `equals` from `Eq`. `Self` in a trait method stands for the
parameter, so with `T: Cloneable`, `x.clone()` is a `T`.

```
fun largest[T: Ord](a: T, b: T): T {
    if (a > b) {
        return a;
    }

    return b;
}

fun compare[T: Eq](a: T, b: T): i64 = a.cmp(b);
// error: T's bound 'Eq' has no method 'cmp'.
```

A method the trait doesn't declare is an error in the function, even when every
type used with it has that method. Fields can't be read either.

A value whose bound is `Display` can also be given to `@println` and put in a
string with `$"{x}"`, the same as a struct that implements `Display`.

A bounded parameter can be given to another bounded function when its own bounds
have the trait that function needs. `fun f[T: Ord](x: T) = g(x)` works when `g`
needs `Ord` or `Eq`. It is an error when it doesn't, as when `T` has no bound:
`T doesn't implement Eq, required by U.`

#### Multiple bounds

`T: Display + Eq` needs both traits. The value has the methods of every trait
listed. If two of the traits have a method of the same name the call is
ambiguous: `Method 'label' is in both Named and Titled.` A call that fills the
parameter with a type missing one of them names that trait.

#### Structs and type aliases

A struct's type parameter can have a bound. Every use of the struct is checked,
whether it is written with a type (`Labeled[Rock]`), made by a literal
(`Labeled { value: rock }`), or made by a static method (`Labeled.new(rock)`).

```
struct Labeled[T: Display] {
    pub var value: T;
}

impl Labeled[T] {
    pub fun label(self): string = $"<{self.value}>";
}

let a: Labeled[Rock] = ...;   // error: Rock doesn't implement Display, required by Labeled.
```

An `impl` takes the bounds of its struct, so `impl Labeled[T]` has `T: Display`
and the methods can use it. Writing a bound on an `impl` is an error: `An impl's
type parameters take their bounds from the type it is for.`

A type alias can have bounds too, and they are checked where the alias is used.
An alias or function that passes its own parameter to a bounded struct needs the
same bound: `type Plain[T] = Labeled[T];` is an error, but
`type Plain[T: Display] = Labeled[T];` is fine.

#### Operators

A bounded value can use the operators of its traits. `T: Add` allows `a + b`,
`T: Ord` allows `<`, `>`, `<=`, `>=`, `==` and `!=`, and so on, see
[Operator traits](#operator-traits). The checker requires the bound:

```
fun sum[T: Add](a: T, b: T): T = a + b;

fun same[T](a: T, b: T): bool = a == b;
// error: T doesn't implement Eq, required by '=='.
```

A number can fill a parameter bounded by an operator trait, so `sum(1, 2)` and
`sum(1.5, 2.5)` work, as does `sum(vec1, vec2)` for a struct with `impl Add`.
Because the function is compiled once for every type, these operators call the
trait method at runtime, which for a number is a built-in method (`add`, `sub`,
`mul`, `div`, `mod`, `neg`, `equals` and `cmp`).

#### Limitations

- The trait has to exist, and a struct name isn't a trait:
  `Unknown trait 'Nope'.` A trait can be declared after the function that uses it.
- A primitive fills a bounded parameter when it implements the trait
  (`string doesn't implement Ord, required by T.` when it doesn't). The call
  finds the method by name each time it runs, which is slower than a call whose
  type is known.
- A static trait method can't be called through a bound. `T.default()` is an
  error: `Can't call a static method on type parameter 'T'.` This needs a
  separate copy of the function for each type, which is not implemented.
- A bound can't be added to an `impl` beyond its struct's bounds.
- A bounded generic function used as a value with no expected type, such as
  `let f = describe;`, has no type, so its bounds aren't checked. See
  [Generic Functions](#generic-functions).

### Functions

Functions are referred to as a type using the `fun ([T0,] [T1,]) => U`
syntax. Every parameter and the return type must be annotated.

```
fun sum(a: f64, b: f64): f64 = a + b;

fun main(): unit {
    let sum2: fun (f64, f64) => f64 = sum;

    @println(sum2(1, 2));
}
```

### Lambdas

Lambdas use the same type syntax.

```
fun main(): unit {
    let sum: fun (f64, f64) => f64 = fun (a: f64, b: f64): f64 { a + b };

    @println(sum(1, 2));
}
```

A lambda's parameter types can be left off when the type it is checked
against already supplies them. Types that are written have to match it.

```
fun main(): unit {
    let double: fun (f64) => f64 = fun (n) { n * 2 };

    @println(double(21));
}
```

### Native Functions

Native functions start with `@` (a reserved character in user code).

```
fun main(): unit {
    let round: fun (f64) => f64 = @ceil;

    @println(round(1.2));
}
```

The standard library declares each native's type with `native`, which is a
function declaration with no body, for a function written in C:

```
native fun @list_pop[T](list: [T]): Option[T];
```

Only the standard library can use `native`, and the name starts with `@`.

List natives are typed by their element type, written `T` in their
signatures. `@list_pop` is `fun ([T]) => Option[T]`, so popping from a list of
`i64` gives an `Option[i64]`, and `@list_push(numbers, 2.5)` is an error when `numbers` holds
`i64`s. Positions, such as the index of `@list_insert`, take an integer of any
kind.

```
fun main(): unit {
    let words: [string] = ["a", "b"];
    let last = @list_pop(words);   // Option[string]
    @list_push(words, 1);          // Error: Expected string, got i64.
}
```

Array natives, such as `@arr_len` and `@arr_copy`, also take the array's length
as a parameter, declared with `const`:

```
native fun @arr_copy[T, const N](array: [T; N]): [T; N];
native fun @arr_equal[T, const N](a: [T; N], b: [T; N]): bool;
native fun @arr_concat[T, const N, const M](a: [T; N], b: [T; M]): [T];
```

Copying a `[i64; 3]` gives a `[i64; 3]`, and comparing arrays of different
lengths is an error. `@arr_slice` and `@arr_concat` give a list, because the
length of the result isn't a length the type system can work out.

Inside the body of a function or method, a `const` parameter is one fixed
length that only equals itself, so a `[T; M]` can't be returned as a `[T; N]`.
Only the standard library can declare `const` parameters of a function or
struct. A program can declare one on an impl for an array, as in
`impl[T, const N] Describe for [T; N]`, but can't use its value in the body.

A native that takes a value of any type, such as `@typeof`, `@is` or `@println`,
has a type parameter for it, as in `native fun @println[T](value: T): unit;`.
`@argv(index)` takes an integer and returns an `Option[string]`.
`@prompt(message)` returns `None` when the input has ended before anything was
read. `@stdin()` returns a `string`, empty when nothing was sent.
A native that can fail returns an `Option` or a `Result` rather than stopping
the program, as in `@parse_int(text): Result[i64, string]`.

## Type Aliases

```
type Number = f64;

fun main(): unit {
    let count: Number = 42;

    @println(count);
}
```

An alias can take type parameters. Using it gives the arguments, and the alias
stands for its target with them filled in, so `Wrapped[i64]` below is exactly
`Box[i64]`.

```
struct Box[T] {
    pub var value: T;
}

type Wrapped[T] = Box[T];
type Callback[T] = fun (T) => T;

let a: Wrapped[i64] = Box { value: 5 };
let b: Box[i64] = a;                  // same type
let c: Wrapped = a;                   // error: 'Wrapped' needs 1 type argument(s).
```

The number of arguments has to match, and an alias with no parameters takes
none.

An alias of a struct also works where the struct's name would, in a literal and
in a call of a static method. An alias of a primitive type can call its static
methods:

```
struct Box[T] {
    pub var value: T;
}

type Wrapped[T] = Box[T];
type Number = Box[i64];
type Meters = f64;

fun main(): unit {
    let a = Number { value: 1 };          // Box[i64]
    let b = Wrapped { value: "hi" };      // Box[string], from the field
    let c = Meters.default();             // f64
    let d = Number { value: "hi" };       // error: Expected i64, got string.
    let e = Meters { value: 1 };          // error: 'Meters' isn't a struct.
}
```

The type arguments an alias fixes stay fixed. The ones it leaves as its own
parameters are worked out from the fields or the arguments, as for the struct.
A type parameter hides a struct or alias of the same name in a literal too, and
can't be created with one. A generic alias can't be given arguments in a literal or a call, so
`Wrapped[i64] { value: 1 }` isn't written.

## Destructuring

A `let` or `var` can take a value apart with a pattern, and declares one
variable for each name in it. A pattern is one of:

- a name, which declares a variable
- `_`, which takes a value without declaring a variable
- a struct pattern, `Point { x, y }`
- a tuple pattern, `(a, b)`
- a list or array pattern, `[a, b]` or `[a, b, ..]`

Patterns nest, as in `Entry { key, pair: (a, [b, _]) }`. A pattern has no type
annotation and needs an initializer. `let` makes every variable immutable and
`var` makes every variable assignable. The initializer is evaluated once, and
it can't see the names the pattern declares.

### Struct Patterns

`let Point { x, y } = point;` declares `x` and `y` with the types of the fields.
`Point { x: a }` names the variable `a`, and a field can hold another pattern:
`Outer { inner: Box { value } }` or `Entry { pair: (a, b) }`.

The pattern has to list every field, and the value has to be that struct. A
generic struct such as `Box` matches `Box[f64]` and gives its fields their types
from the arguments. A pattern can't destructure an enum. Reading a private field
follows the same rules as `point.x`.

### Tuple Patterns

`let (a, b) = pair;` declares `a` and `b` with the types of the first two items.
The pattern has to have exactly as many items as the tuple. `(a,)` is the
pattern for a tuple of one item, and there is no pattern for `()`.

### List And Array Patterns

`[a, b]` takes a list or an array and declares `a` and `b` with the item type.
The pattern has to have exactly as many items as the value. `[]` only matches
a list or array with no items.

What happens when the count is wrong depends on whether the length is part of
the type:

| Value                             | Wrong count       | Reported              |
| --------------------------------- | ----------------- | --------------------- |
| array, `[i64; 3]`                 | type error        | when type checking    |
| list, `[i64]`                     | the program stops | when the program runs |
| array whose length is a parameter | the program stops | when the program runs |

For example, `Expected an array with 3 items, got [i64; 2].` is a type error,
and `Expected a list with 3 items, got a list with 2 items.` stops the program.

A pattern that ends with `..`, such as `[a, b, ..]`, takes any list or array
with at least that many items. A shorter value is a type error for an array,
`Expected an array with at least 3 items, got [i64; 2].`, and stops the program
for a list, `Expected a list with at least 2 items, got a list with 1 item.`
`..` has to be the last item and can't have a name. `[..]` matches any list or
array.

### Ignoring A Value

Inside a pattern, `_` takes a value without declaring a variable, so it can
appear any number of times in one pattern: `Point { x, y: _ }`, `(_, b)` and
`[_, b, ..]`. It accepts a value of any type. A struct pattern still has to list
every field, and a struct field taken by `_` is still read, so a private field
fails the same way as for a name. A list pattern with `_` still checks the
length. Outside a pattern `_` is an ordinary name, so `let _ = 5;` declares a
variable called `_`.

### At The Top Level

At the top level of a file a pattern declares a global for each name. Its value
has to be a comptime value, like any top-level `let` or `var`. The names of a
`let` pattern count as comptime `let`s for later declarations, and the names of
a `var` pattern don't.

### Limits

A function has at most 255 locals. A pattern uses one hidden local for the value
it takes apart, and each nested pattern uses one more. A pattern has at most 255
items.

## Trailing Commas

Wherever commas separate items, a comma may also follow the last one. This
includes arguments, parameters, literals, types and patterns.

## Operators

| Operator            | Operands                                                                   | Result              |
| ------------------- | -------------------------------------------------------------------------- | ------------------- |
| `+`                 | two of one number type                                                     | that type           |
| `+`                 | two `string`                                                               | `string`            |
| `+` `-` `*` `/` `%` | two of one struct, or one bounded type, with `Add` `Sub` `Mul` `Div` `Mod` | that type           |
| `-` `*` `/` `%`     | two of one number type                                                     | that type           |
| `<` `>` `<=` `>=`   | two of one number type                                                     | `bool`              |
| `<` `>` `<=` `>=`   | two of one struct, or one bounded type, with `Ord`                         | `bool`              |
| `==` `!=`           | two of one type                                                            | `bool`              |
| `and` `or`          | two `bool`                                                                 | `bool`              |
| `!`                 | a `bool`                                                                   | `bool`              |
| `??`                | an `Option[T]`, and a `T` as the fallback                                  | `T`                 |
| `-` (negate)        | a signed number                                                            | that type           |
| `-` (negate)        | a struct, or bounded type, with `Neg`                                      | that type           |

`==`/`!=` between two structs, or two values of a generic parameter, requires
`Eq`, and calls its `equals` method. An [enum](#enums) needs no `impl Eq`. A struct operator calls the trait method, so
`a == b` and `a.equals(b)` always agree. See [Traits](#traits) and
[Trait Bounds](#trait-bounds). Tuples are compared [item by item](#tuples).
