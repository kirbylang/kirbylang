```kirby
native fun @str_contains(text: string, part: string): bool;
```

Returns if a string contains another string.

## Usage

```kirby
@println(@str_contains("hello world", "lo wo")); // true
@println(@str_contains("hello", "xyz")); // false
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_contains
