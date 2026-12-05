```kirby
native fun @str_replace(text: string, part: string, replacement: string): string;
```

Replace the first place a string appears in another string. Returns the string unchanged if it does not appear, or if the string to replace is empty.

## Usage

```kirby
@println(@str_replace("a-b-c", "-", "+")); // a+b-c
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_replace
