Declare a type with a fixed set of variants. A variant is written with `::`.

## Usage

```kirby
enum Color {
    Red,
    Green,
}

enum(u16) Status {
    Ok = 200,
    Created,
}

enum Shape {
    Circle(f64),
    Rect { width: f64, height: f64 },
    Empty,
}

impl Display for Color {
    fun to_string(self): string = if (self == Color::Red) "red" else "green";
}

fun main(): unit {
    @println(Color::Red); // red
    @println(Color::Red == Color::Green); // false
    @println(Status::Created as u16); // 201

    let rect = Shape::Rect { width: 3.0, height: 4.0 };
    let area = match (rect) {
        Shape::Circle(radius) => radius * radius * 3.0,
        Shape::Rect { width, height } => width * height,
        Shape::Empty => 0.0,
    };
    @println(area); // 12
}
```

A variant can hold values, by position or by name. A `match` reads them. An enum has either explicit numbers or values, not both. An enum can take types, as in `enum Reading[T]`.

## Reference

https://kirbylang.github.io/kirbylang/enums.html
