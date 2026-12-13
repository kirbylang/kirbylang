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
