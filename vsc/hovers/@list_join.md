```kirby
native fun @list_join(list: [string], separator: string): string;
```

Concatenates every element of a list into one string, separated by a separator string. Every element must already be a string.

## Usage

```kirby
var parts: [string] = ["kirby", "is", "a", "language"];

@println(@list_join(parts, " ")); // kirby is a language
@println(@list_join(parts, ", ")); // kirby, is, a, language
@println(@list_join(parts, "")); // kirbyisalanguage
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_join
