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

impl Display for Color {
    fun to_string(self): string = if (self == Color::Red) "red" else "green";
}

fun main(): unit {
    @println(Color::Red); // red
    @println(Color::Red == Color::Green); // false
    @println(Status::Created as u16); // 201
}
```

## Reference

https://kirbylang.github.io/kirbylang/basics.html#enums
