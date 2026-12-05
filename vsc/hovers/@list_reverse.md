```kirby
native fun @list_reverse[T](list: [T]): [T];
```

Get a new list with the items in the opposite order. The original list isn't changed.

## Usage

```kirby
var list: [i64] = [1, 2, 3];

let reversed = @list_reverse(list);

@println(reversed); // [3, 2, 1]
@println(list); // [1, 2, 3]
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_reverse
