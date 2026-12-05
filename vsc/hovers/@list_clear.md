```kirby
native fun @list_clear[T](list: [T]): unit;
```

Clears all values from a list.

## Usage

```kirby
var list: [i64] = [1, 2, 3];

@list_clear(list);

@println(list); // []
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_clear
