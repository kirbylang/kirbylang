```kirby
native fun @arr_copy[T, const N](array: [T; N]): [T; N];
```

Copy an array to a new array of the same length.

## Usage

```kirby
let a = [1, 2, 3];
let b = @arr_copy(a);

b[0] = 100;

@println(a); // [1, 2, 3]
@println(b); // [100, 2, 3]
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#arr_copy
