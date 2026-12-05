```kirby
native fun @list_contains[T](list: [T], item: T): bool;
```

Returns if a list contains a value.

## Usage

```kirby
var list: [i64] = [1, 2, 3];

@println(@list_contains(list, 2)); // true
@println(@list_contains(list, 99)); // false
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_contains
