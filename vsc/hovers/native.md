Declare a function that is written in C. Only the standard library can use `native`.

The declaration gives the function's type and has no body. The name starts with `@`.

```kirby
native fun @str_len(text: string): i64;
native fun @list_pop[T](list: [T]): Option[T];
native fun @arr_len[T, const N](array: [T; N]): i64;
native fun @number_to_string(value: number): string;
native fun @str_slice(text: string, start: integer, end: integer): string;
```

`const N` declares an array length as a parameter, in the same way `T` declares a type.

`number` accepts any number kind, and `integer` any integer kind. Both can only be used in a native declaration.
