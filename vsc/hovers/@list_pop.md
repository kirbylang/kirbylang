```kirby
native fun @list_pop[T](list: [T]): T;
```

Remove and return the last value in a list. It is an error if the list is empty.

## Usage

```kirby
var list: [string] = ["Hello", "World"];

var popped_value = @list_pop(list);

@println(list); // [Hello]
@println(popped_value); // World
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_pop
