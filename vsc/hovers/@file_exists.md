```kirby
native fun @file_exists(path: string): bool;
```

Returns if a file or path exists at a given path.

## Usage

```kirby
let path = @prompt("File Path: ");

if (!@file_exists(path)) {
    @println("File doesn't exist '" + path + "'");
    @exit(1)
}

@println(path);
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#file_exists
