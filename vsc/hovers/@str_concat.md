```kirby
native fun @str_concat(parts: [string]): string;
```

Concatenate a list of strings into one string. Every element must already be a string.

## Usage

```kirby
@println(@str_concat(["Hello", ", ", "World"])); // Hello, World
@println(@str_concat([])); // an empty string
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_concat
