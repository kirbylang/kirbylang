Returns if a value is a function or not.

## Usage

```kirby
fun sum(a: i64, b: i64): i64 = a + b;

@println(@is_function(@ceil)); // true
@println(@is_function(sum)); // true
@println(@is_function(123)); // false
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#is_function
