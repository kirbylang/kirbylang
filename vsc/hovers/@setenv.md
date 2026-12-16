```kirby
native fun @setenv(name: string, value: string): Result[unit, string];
```

Set an environment variable to a string value. It returns a `Result[unit, string]`: `Ok` when it is set, or `Err` with why it couldn't be, such as a name that is empty or holds `=`.

## Usage

```kirby
@setenv("NAME", "WORLD").expect("NAME is a valid name");

@println("Hello " + @getenv("NAME").unwrap());
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#setenv
