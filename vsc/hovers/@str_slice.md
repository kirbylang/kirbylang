```kirby
native fun @str_slice(text: string, start: integer, end: integer): string;
```

Get the part of a string from `start` up to, but not including, `end`. Both are whole positions from 0 to the length of the string. It is an error if either is outside the string, is not a whole number, or if `start` is after `end`.

## Usage

```kirby
@println(@str_slice("hello world", 0, 5)); // hello
@println(@str_slice("hello world", 6, 11)); // world
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_slice
