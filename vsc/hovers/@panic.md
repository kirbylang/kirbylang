```kirby
native fun @panic(message: string): never;
```

Exit (code 70) with an error message. A call to `@panic` has the type `never`, so it fits wherever any other type is expected.

## Usage

```kirby
@panic("unreachable state"); // panic: unreachable state
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#panic
