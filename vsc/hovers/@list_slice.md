```kirby
native fun @list_slice[T](list: [T], start: integer, end: integer): [T];
```

Copy the items from `start` up to, but not including, `end` into a new list. `start` can't be after `end`. When they are equal, the result is empty.

## Usage

```kirby
var list: [i64] = [10, 20, 30, 40, 50];

var slice = @list_slice(list, 1, 4);

@println(slice); // [20, 30, 40]
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_slice
