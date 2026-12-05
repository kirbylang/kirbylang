```kirby
native fun @arr_len[T, const N](array: [T; N]): i64;
```

Get the number of elements in an array, as an `i64`. The length is part of the array's type, so it is known when the program is compiled.

## Usage

```kirby
let a = [1, 2, 3];

@println(@arr_len(a)); // 3
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#arr_len
