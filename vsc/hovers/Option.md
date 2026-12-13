A value that is either there or missing. `Option[T]` has two variants, `Some(T)` and `None`, and every program has it.

## Usage

```kirby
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

`Option::None` has no value, so it needs a written type, such as `Option[i64]`.

## Reference

https://kirbylang.github.io/kirbylang/enums.html
