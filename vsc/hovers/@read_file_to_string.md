```kirby
native fun @read_file_to_string(path: string): string;
```

Read the file at a path into a string.

## Usage

```kirby
var text = @read_file_to_string("./path/to/file.txt");

@println(text);
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#read_file_to_string
