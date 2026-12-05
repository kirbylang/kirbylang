```kirby
native fun @str_ends_with(text: string, suffix: string): bool;
```

Returns if a string ends with another string.

## Usage

```kirby
@println(@str_ends_with("hello", "lo")); // true
@println(@str_ends_with("hello", "he")); // false
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_ends_with
