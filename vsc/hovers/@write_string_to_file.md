```kirby
native fun @write_string_to_file(path: string, contents: string): unit;
```

Write a string to a file at a given path.

## Usage

```kirby
var path = @prompt("File: ");
var text = @prompt("Text: ");

@write_string_to_file(path, text);
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#write_string_to_file
