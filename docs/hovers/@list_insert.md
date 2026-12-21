Insert a value into a list at a specific index.

## Usage

```kirby
var list: [string] = [];

@list_insert(list, 0, "Hello");
@list_insert(list, 1, "World");

@println(list); // [Hello, World]
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_insert
