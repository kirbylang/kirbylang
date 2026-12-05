```kirby
native fun @parse_float(text: string): f64;
```

Parse a number such as `1.5`, `-2` or `2.5e-4` into an `f64`. The string is an optional `+` or `-`, digits, an optional `.` followed by digits, and an optional exponent (`e` or `E`, an optional sign, then digits). Anything else in the string, including spaces, is a runtime error.

## Usage

```kirby
@println(@parse_float("1.5")); // 1.5
@println(@parse_float("42")); // 42
@println(@parse_float("2.5e-4")); // 0.00025
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#parse_float
