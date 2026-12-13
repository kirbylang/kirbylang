# Enums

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
    fun to_string(self): string = match (self) {
        Self::Red => "red",
        Self::Green => "green",
    };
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

## Variant Numbers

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

## Variants With Values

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

## Generic Enums

An enum can take types, as a struct does. Write them in brackets after the name,
and give them when you use the type.

```krb
enum Reading[T] {
    Missing,
    Value(T),
}

impl Reading[T] {
    pub fun valueOr(self, fallback: T): T {
        return match (self) {
            Reading::Value(held) => held,
            Reading::Missing => fallback,
        };
    }
}

fun main(): unit {
    let temperature: Reading[f64] = Reading::Value(21);
    let humidity: Reading[i64] = Reading::Missing;

    @println(temperature.valueOr(0)); // 21
    @println(humidity.valueOr(-1));   // -1
}
```

`Reading[f64]` and `Reading[i64]` are different types. The type you write for a
variable fills in the variant: `Reading::Value(21)` is a `Reading[f64]` here, so
it holds `21.0`. Without a written type, the values decide, so
`Reading::Value("sunny")` is a `Reading[string]`. A variant with no value, like
`Reading::Missing`, can't say what it would hold, so it needs a written type.

A `match` gives each value its type, so `held` above is an `f64` when the
`match` is on a `Reading[f64]`. The `impl` repeats the enum's types. Bounds are
written on the enum, as in `enum Caption[T: Display]`, and not on the `impl`.

## Option

`Option[T]` is a generic enum that every program has. It holds a value or nothing:

```krb
fun pageCount(title: string): Option[i64] {
    if (title == "Dune") {
        return Option::Some(612);
    }

    return Option::None;
}

fun main(): unit {
    match (pageCount("Dune")) {
        Option::Some(pages) => @println($"{pages} pages"),
        Option::None => @println("Unknown book"),
    }
}
```

Because `Option` is already declared, a program can't declare its own.

Use `??` to take the value out with a fallback for when there is none:

```krb
fun main(): unit {
    let rating: Option[f64] = Option::None;

    @println(rating ?? 3); // 3
}
```

The fallback has the type the `Option` holds, here an `f64`, and it only runs
when the `Option` is `None`. A chain such as `hardcover ?? paperback ?? 0` gives
the first `Option` that holds a value, and `0` when none does.

`Option[T]` implements `Display` when `T` does. It prints as `Some(612)` or
`None`.

### Option[T].expect

Returns the held value. If the `Option` is `None`, the program stops with the
message you pass.

> fun expect(Option[T], string): T;

```krb
fun main(): unit {
    let pages: Option[i64] = Option::Some(612);

    @println(pages.expect("number is present")); // 612
}
```

### Option[T].is_none

Returns `true` if the `Option` is `None`.

> fun is_none(Option[T]): bool;

```krb
fun main(): unit {
    let pages: Option[i64] = Option::None;

    @println(pages.is_none()); // true
}
```

### Option[T].is_some

Returns `true` if the `Option` holds a value.

> fun is_some(Option[T]): bool;

```krb
fun main(): unit {
    let pages: Option[i64] = Option::Some(612);

    @println(pages.is_some()); // true
}
```

### Option[T].map

Applies a function to the held value and returns a new `Option` with the
result. A `None` stays `None`, and the function doesn't run. The new `Option`
can hold a different type.

> fun map[U](Option[T], fun (T) => U): Option[U];

```krb
fun main(): unit {
    let pages: Option[i64] = Option::Some(612);
    let none: Option[i64] = Option::None;

    @println(pages.map(fun (p) { $"{p} pages" })); // Some(612 pages)
    @println(none.map(fun (p) { $"{p} pages" })); // None
}
```

### Option[T].unwrap

Returns the held value. If the `Option` is `None`, the program stops with an
error. Use [`unwrap_or`](#optiontunwrap_or) or [`??`](#option) when `None` is
expected.

> fun unwrap(Option[T]): T;

```krb
fun main(): unit {
    let pages: Option[i64] = Option::Some(612);

    @println(pages.unwrap()); // 612
}
```

### Option[T].unwrap_or

Returns the held value, or the fallback you pass when the `Option` is `None`.
The fallback is always evaluated. Use [`unwrap_or_else`](#optiontunwrap_or_else)
to compute it only when needed.

> fun unwrap_or(Option[T], T): T;

```krb
fun main(): unit {
    let pages: Option[i64] = Option::None;

    @println(pages.unwrap_or(0)); // 0
}
```

### Option[T].unwrap_or_else

Returns the held value. When the `Option` is `None`, it calls the function you
pass and returns what that function returns. The function doesn't run when
there is a value.

> fun unwrap_or_else(Option[T], fun () => T): T;

```krb
fun main(): unit {
    let pages: Option[i64] = Option::None;

    @println(pages.unwrap_or_else(fun () { 600 + 12 })); // 612
}
```

## Result

`Result[T, E]` is the other enum every program has. It is for something that can
fail. `Ok` holds the value it made, and `Err` holds what went wrong.

```krb
fun halve(count: i64): Result[i64, string] {
    if (count % 2 != 0) {
        return Result::Err($"{count} is odd");
    }

    return Result::Ok(count / 2);
}

fun main(): unit {
    match (halve(7)) {
        Result::Ok(half) => @println(half),
        Result::Err(message) => @println(message), // 7 is odd
    }
}
```

The function's return type tells `Result::Err` what the value type is. With no
type to go on, `Result::Ok(200)` doesn't know what its error would be, so
give it a type. No built-in function returns a `Result` yet.

### Result[T, E].is_err

Returns `true` if the `Result` is `Err`.

> fun is_err(Result[T, E]): bool;

```krb
fun main(): unit {
    let outcome: Result[i64, string] = Result::Err("7 is odd");

    @println(outcome.is_err()); // true
}
```

### Result[T, E].is_ok

Returns `true` if the `Result` is `Ok`.

> fun is_ok(Result[T, E]): bool;

```krb
fun main(): unit {
    let outcome: Result[i64, string] = Result::Ok(4);

    @println(outcome.is_ok()); // true
}
```

### Result[T, E].unwrap

Returns the value held by `Ok`. If the `Result` is `Err`, the program stops
with an error.

> fun unwrap(Result[T, E]): T;

```krb
fun main(): unit {
    let outcome: Result[i64, string] = Result::Ok(4);

    @println(outcome.unwrap()); // 4
}
```

### Result[T, E].unwrap_err

Returns the error held by `Err`. If the `Result` is `Ok`, the program stops
with an error.

> fun unwrap_err(Result[T, E]): E;

```krb
fun main(): unit {
    let outcome: Result[i64, string] = Result::Err("7 is odd");

    @println(outcome.unwrap_err()); // 7 is odd
}
```
