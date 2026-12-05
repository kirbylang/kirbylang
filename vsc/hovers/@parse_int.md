```kirby
native fun @parse_int(text: string): i64;
```

Parse a string of digits, with an optional `+` or `-`, into an `i64`. Anything else in the string, including spaces, is a runtime error.

## Usage

```kirby
@println(@parse_int("123")); // 123
@println(@parse_int("-45")); // -45
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#parse_int
