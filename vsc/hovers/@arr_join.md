```kirby
native fun @arr_join[const N](array: [string; N], separator: string): string;
```

Concatenates every element of an array of strings into one string, separated by a separator string.

## Usage

```kirby
let parts = ["kirby", "is", "a", "language"];

@println(@arr_join(parts, " ")); // kirby is a language
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#arr_join
