Declares a module inside a file.

```kirby
module discount {
    pub fun rate(): f64 = 0.1;
}

fun main(): unit {
    @println(discount::rate());
}
```

Code outside the block sees only what is `pub`. Code inside it names what is
around it with `super::`.
