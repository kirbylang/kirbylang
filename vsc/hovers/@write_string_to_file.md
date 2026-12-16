```kirby
native fun @write_string_to_file(path: string, contents: string): Result[unit, string];
```

Write a string to a file at a given path, replacing what the file held. It returns a `Result[unit, string]`: `Ok` when the text is written, or `Err` with why it couldn't be, such as the folder doesn't exist or the path is a folder.

## Usage

```kirby
var path = @prompt("File: ").expect("should have response from user");
var text = @prompt("Text: ").expect("should have response from user");

match (@write_string_to_file(path, text)) {
    Result::Ok(_) => @println($"Saved {path}"),
    Result::Err(problem) => @println($"Can't save the file: {problem}"),
}
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#write_string_to_file
