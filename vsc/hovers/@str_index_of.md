```kirby
native fun @str_index_of(text: string, part: string): Option[i64];
```

Get the position where a string first appears in another string, counting from 0. It returns an `Option[i64]`: `Some` with the position, or `None` if it does not appear.

## Usage

```kirby
@println(@str_index_of("hello world", "world")); // Some(6)
@println(@str_index_of("hello", "xyz")); // None
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_index_of
