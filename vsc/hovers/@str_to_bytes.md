```kirby
native fun @str_to_bytes(text: string): [u8];
```

Convert a string to a list of `u8` bytes, one element per byte, in order. The elements are `u8`, so bytes 128..255 are preserved.

## Usage

```kirby
let bytes: [u8] = @str_to_bytes("AB");
@println(bytes[0]); // 65
@println(bytes[1]); // 66
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#str_to_bytes
