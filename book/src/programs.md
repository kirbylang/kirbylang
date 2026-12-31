# Programs

A file holds declarations: `fun`, `struct`, `impl`, `trait`, `type`, and `let` /
`var` bindings. Loading a file runs none of your code. To run a file, it needs a
`main` function. Kirby calls it after the file has loaded.

```krb
fun main(): unit {
    @println("Hello, World!");
}
```

A top-level `let` or `var` must be given a _comptime value_: a value fixed by the
source text alone. These are literals, operators over comptime values, array and
struct literals of comptime values, lambdas, the name of a top-level `fun`, and
the name of an earlier comptime `let`. A call, field access, indexing, the name
of a `var`, or an operator that calls the method of an `impl` is not a comptime value.

A function can use a top-level `let` or `var` declared below it. A lambda held by
a top-level variable can too, but to use another lambda declared below it, that
one needs a written type, or a written return type.

```krb
let seconds_per_day = 24 * 60 * 60;
var count = 0;

var start = @clock(); // Error: A top-level 'var' can only be assigned a comptime value.

fun main(): unit {
    count = count + 1;
}
```

Calls and other statements at the top level are an error. Put them in a function.

```krb
@println("loaded"); // Error: Only declarations can appear at the top level of a file.
```

The REPL and `krb exec` take snippets, which can hold statements and need no
`main`.

The examples on the rest of this page are snippets. To run one from a file, put its
statements inside `main`.
