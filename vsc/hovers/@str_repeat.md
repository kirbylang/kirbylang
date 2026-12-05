```kirby
native fun @str_repeat(text: string, count: i64): string;
```

Repeat a string a number of times. The count must be a whole number, zero or more.

## Usage

```kirby
@println(@str_repeat("ab", 3)); // ababab
@println(@str_repeat("ab", 0)); // (empty string)
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_repeat
