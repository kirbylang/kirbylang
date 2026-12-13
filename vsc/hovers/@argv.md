Access the arguments passed to the program by index. `@argv(0)` is the program
and `@argv(1)` is the first argument. It returns an `Option[string]`, which is
`None` past the last one.

## Usage

```kirby
let name = @argv(1) ?? "world";
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#argv
