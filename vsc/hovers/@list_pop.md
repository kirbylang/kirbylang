```kirby
native fun @list_pop[T](list: [T]): Option[T];
```

Remove and return the last value in a list. It returns an `Option`: `Some` with the value, or `None` if the list is empty.

## Usage

```kirby
var list: [string] = ["Hello", "World"];
var popped_value = @list_pop(list);

@println(list); // [Hello]
@println(popped_value); // Some(World)

@list_pop(list);

@println(@list_pop(list)); // None
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_pop
