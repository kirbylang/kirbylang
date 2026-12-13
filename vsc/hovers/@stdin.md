```kirby
native fun @stdin(): string;
```

Read in text from `stdin` until the end of file (EOF) is encountered. It returns an empty string when nothing was sent.

## Usage

```kirby
let text = @stdin();
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#stdin
