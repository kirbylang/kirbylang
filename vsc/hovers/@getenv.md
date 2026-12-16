```kirby
native fun @getenv(name: string): Option[string];
```

Get an environment variable's value. It returns an `Option[string]`: `Some` with the value, or `None` if the variable isn't set. A variable that is set to nothing is `Some("")`.

## Usage

```kirby
let shell = @getenv("SHELL").unwrap_or("/bin/sh");

@println($"Using {shell}");
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#getenv
