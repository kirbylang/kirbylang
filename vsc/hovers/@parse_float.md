```kirby
native fun @parse_float(text: string): Result[f64, string];
```

Parse a number such as `1.5` or `-2` into an `f64`. It returns a `Result[f64, string]`: `Ok` with the number, or `Err` with what was wrong with the text.

## Usage

```kirby
@println(@parse_float("1.5")); // Ok(1.5)
@println(@parse_float("42")); // Ok(42)
@println(@parse_float("2.5e-4")); // Ok(0.00025)
@println(@parse_float("abc")); // Err(expected a number such as 1.5 or 2.5e-4 but got "abc")
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#parse_float
