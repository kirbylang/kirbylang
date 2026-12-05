```kirby
native fun @arr_contains[T, const N](array: [T; N], item: T): bool;
```

Returns if an array contains a value.

## Usage

```kirby
let a = [1, 2, 3];

@println(@arr_contains(a, 2)); // true
@println(@arr_contains(a, 99)); // false
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#arr_contains
