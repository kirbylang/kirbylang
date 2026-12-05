```kirby
native fun @str_index_of(text: string, part: string): i64;
```

Get the position where a string first appears in another string, counting from 0, as an `i64`. Returns `-1` if it does not appear.

## Usage

```kirby
@println(@str_index_of("hello world", "world")); // 6
@println(@str_index_of("hello", "xyz")); // -1
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_index_of
