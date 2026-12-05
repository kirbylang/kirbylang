```kirby
native fun @list_index_of[T](list: [T], item: T): i64;
```

Return index of value if it's found in the list.

## Usage

```kirby
let values: [string] = ["Hello", "World"];

@println(@list_index_of(values, "World"));     //  1
@println(@list_index_of(values, "Not Found")); // -1
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_index_of
