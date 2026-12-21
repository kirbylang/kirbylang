Run the first arm whose pattern fits a value. An arm is a pattern, `=>` and an expression. A `match` is an expression, and it has to cover every value.

## Usage

```kirby
enum Color {
    Red,
    Green,
}

fun describe(color: Color, count: i64): string {
    let size = match (count) {
        0 => "none",
        1 => "one",
        n => $"{n} of them",
    };

    let name = match (color) {
        Color::Red => "red",
        Color::Green => "green",
    };

    return $"{size} {name}";
}

fun main(): unit {
    @println(describe(Color::Red, 3)); // 3 of them red
}
```

A pattern can be a number, string, `true` or `false`, a variant such as `Color::Red` or `Shape::Circle(radius)`, a name that holds the value, `_`, or a tuple, struct, list or array pattern that takes the value apart.

## Reference

https://kirbylang.github.io/kirbylang/basics.html#match
