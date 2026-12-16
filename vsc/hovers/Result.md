The outcome of something that can fail. `Result[T, E]` has two variants: `Ok(T)` holds the value, and `Err(E)` holds the error. Every program has it. The error type has to implement `Display`, so `unwrap` and `expect` can show it.

## Usage

```kirby
fun halve(count: i64): Result[i64, string] {
    if (count % 2 != 0) {
        return Result::Err($"{count} is odd");
    }

    return Result::Ok(count / 2);
}

fun main(): unit {
    match (halve(7)) {
        Result::Ok(half) => @println(half),
        Result::Err(message) => @println(message),
    }
}
```

## Reference

https://kirbylang.github.io/kirbylang/enums.html
