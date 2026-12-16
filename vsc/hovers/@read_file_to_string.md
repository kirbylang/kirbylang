```kirby
native fun @read_file_to_string(path: string): Result[string, string];
```

Read the file at a path into a string. It returns a `Result[string, string]`: `Ok` with the text, or `Err` with why the file couldn't be read, such as it doesn't exist, it is a folder, or it is 2 GB or larger.

## Usage

```kirby
match (@read_file_to_string("./path/to/file.txt")) {
    Result::Ok(text) => @println(text),
    Result::Err(problem) => @println($"Can't read the file: {problem}"),
}
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#read_file_to_string
