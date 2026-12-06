```kirby
native fun @exit(code: i64): never;
```

Exit with an exit code, from `0` to `255`. A call to `@exit` has the type `never`, so it fits wherever any other type is expected.

## Usage

```kirby
var exit_code = 1;
@exit(exit_code);
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#exit
