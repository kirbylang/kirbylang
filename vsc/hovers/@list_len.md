```kirby
native fun @list_len[T](list: [T]): i64;
```

Get the number of elements in a list, as an `i64`.

## Usage

```kirby
@println(@list_len([1, 2, 3])); // 3
@println(@list_len([])); // 0
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_len
