```kirby
native fun @prompt(message: string): Option[string];
```

Show a message, then read in text from `stdin` until a newline (NL) is encountered. Pass `""` to show no message. It returns `Some` with the text, or `None` when the input has ended before anything was read. A blank line is `Some("")`.

## Usage

```kirby
let name = @prompt("Name: ") ?? "stranger";

@println("Hello " + name);
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#prompt
