```kirby
native fun @list_index_of[T](list: [T], item: T): Option[i64];
```

Get the position of the first item equal to a value, counting from 0. It returns an `Option[i64]`: `Some` with the position, or `None` if the value is not in the list.

## Usage

```kirby
let values: [string] = ["Hello", "World"];

@println(@list_index_of(values, "World"));     // Some(1)
@println(@list_index_of(values, "Not Found")); // None
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_index_of
