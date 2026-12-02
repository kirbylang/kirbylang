```kirby
native fun @listIndexOf[T](list: [T], item: T): i64;
```

Return index of value if it's found in the list.

## Usage

```kirby
let values: [string] = ["Hello", "World"];

@println(@listIndexOf(values, "World"));     //  1
@println(@listIndexOf(values, "Not Found")); // -1
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#listindexof
