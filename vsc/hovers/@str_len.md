```kirby
native fun @str_len(text: string): i64;
```

Get the number of bytes in a string, as an `i64`.

## Usage

```kirby
@println(@str_len("Hello, World!")); // 13
@println(@str_len("")); // 0
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_len
