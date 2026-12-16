# Functions

Functions must have parameter types and a return type.

```krb
fun sum(a: f64, b: f64): f64 {
    return a + b;
}
```

## Lambdas

Excluding the function name creates a lambda instead.

```krb
let sum = fun (a: f64, b: f64): f64 {
    return a + b;
};
```

The type of a function is written `fun (f64, f64) => f64`. When that type is
already known, a lambda can leave off its parameter and return types. Types
that it does write have to match.

```krb
fun main(): unit {
    let double: fun (i64) => i64 = fun (n) { n * 2 };

    @println(double(21)); // 42
}
```

A lambda can read and change the variables around it.

```krb
fun main(): unit {
    var count = 0;
    let increment = fun () { count = count + 1; };

    increment();
    increment();

    @println(count); // 2
}
```

## Implicit Returns

Functions and lambdas can implicitly return if the last line of the body is a bare expression (no semicolon).

```krb
fun sum(a: f64, b: f64): f64 {
    a + b
}
```

```krb
let sum = fun (a: f64, b: f64): f64 {
    a + b
};
```

## Expression Bodies

Functions even support expressions as a body.

```krb
fun sum(a: f64, b: f64): f64 = a + b;
```

This isn't supported for lambdas at this time.

## Generic Functions

A function can take a type that is chosen by each call. Declare it in brackets after the name. The call works out the type from its arguments.

```krb
fun first[T](items: [T]): T {
    return items[0];
}

fun main(): unit {
    @println(first([10, 20, 30]));   // 10
    @println(first(["a", "b"]));     // a
}
```

Inside the function, nothing is known about `T`, so a `T` can be passed around, returned and stored, but not added, compared or called. Every argument that uses the same `T` has to be the same type. A [trait bound](#trait-bounds) lets the function call a trait's methods on a `T`.

A type parameter hides any type of the same name inside its declaration, so in
`fun id[string](x: string): string` the function takes any type. `Self` can't be
the name of a type parameter.

## Builtin Functions

Kirby has a number of [builtin functions](./reference/builtin-functions.md).
These are prefixed with `@`.

```krb
fun main(): unit {
    @assert(1 + 1 == 2, "math is broken");

    @println(@parse_int("42").unwrap() + 1); // 43

    @panic("stop here"); // panic: stop here
}
```

There are no exceptions to catch. `@assert`, `@panic` and other runtime errors
stop the program.

A call to `@panic` ends the path it is on, as `return` does. A function can end
with it instead of a value, and a variable that one branch assigns is assigned
after the `if` when the other branch panics. A branch that panics also has no
effect on the type of an `if` or `match`:

```krb
enum Color {
    Red,
    Green,
}

impl Color {
    pub fun name(self): string {
        if (self == Color::Red) {
            return "red";
        } else if (self == Color::Green) {
            return "green";
        }

        @panic("unknown color");
    }
}
```

Only a call to `@panic` itself counts. A function that you write that calls
`@panic` does not end the path of the code that calls it.
