```kirby
native fun @str_trim(text: string): string;
```

Remove spaces, tabs, and newlines from both ends of a string.

## Usage

```kirby
@println("[" + @str_trim("  hello  ") + "]"); // [hello]
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_trim
