```kirby
native fun @parse_int(text: string): Result[i64, string];
```

Parse a string of digits (with an optional sign `+` or `-`) into an `i64`. It returns a `Result[i64, string]`: `Ok` with the number, or `Err` with what was wrong with the text.

## Usage

```kirby
@println(@parse_int("123")); // Ok(123)
@println(@parse_int("-45")); // Ok(-45)
@println(@parse_int("12x")); // Err(expected a whole number but got "12x")
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#parse_int
