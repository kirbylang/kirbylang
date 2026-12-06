```kirby
native fun @exit(code: i64): never;
```

Exit with an exit code, from `0` to `255`.

## Usage

```kirby
var exit_code = 1;
@exit(exit_code);
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#exit
