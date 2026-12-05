```kirby
native fun @str_starts_with(text: string, prefix: string): bool;
```

Returns if a string starts with another string.

## Usage

```kirby
@println(@str_starts_with("hello", "he")); // true
@println(@str_starts_with("hello", "lo")); // false
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_starts_with
