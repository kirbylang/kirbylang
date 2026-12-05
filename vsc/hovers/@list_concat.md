```kirby
native fun @list_concat[T](a: [T], b: [T]): [T];
```

Concatenates two lists into a new list.

## Usage

```kirby
var a: [i64] = [1, 2, 3];
var b: [i64] = [4, 5, 6];
var c = @list_concat(a, b);

@println(a); // [1, 2, 3]
@println(b); // [4, 5, 6]
@println(c); // [1, 2, 3, 4, 5, 6]
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_concat
