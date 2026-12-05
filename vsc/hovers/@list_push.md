```kirby
native fun @list_push[T](list: [T], item: T): unit;
```

Push a value onto the end of a list.

## Usage

```kirby
var list: [string] = [];

@list_push(list, "Hello");
@list_push(list, "World");

@println(list); // [Hello, World]
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_push
