Lets other modules use a declaration.

```kirby
pub fun total(): i64 = 10;
```

On a field or a method, it lets other modules use it.

```kirby
struct Tea {
    pub let cents: i64;
}
```
