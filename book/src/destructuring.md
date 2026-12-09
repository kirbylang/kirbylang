# Destructuring

A `let` or `var` can take a value apart with a pattern. One statement then
declares a variable for each name in the pattern. This is called destructuring.
A pattern is written where the variable name would go, and it has the same
shape as the value it takes apart. There are patterns for
[structs](#struct-patterns), [tuples](#tuple-patterns),
[arrays](#array-patterns) and [lists](#list-patterns), and they nest.

`let` makes every variable immutable, and `var` makes every variable assignable.
Changing one doesn't change the value it came from. A pattern can't have a type,
and it needs a value to take apart. The value is evaluated once, and it can't use
the names the pattern declares.

## Struct Patterns

Write the struct's name and the fields in `{ }`.

```krb
struct Size {
    pub width: i64;
    pub height: i64;
}

fun main(): unit {
    let size = Size { width: 2, height: 3 };
    let Size { width, height } = size;

    @println(width * height); // 6
}
```

Each field becomes a variable with the field's name and type.

To use another name, write the new name after a colon: `Size { width: w }`.
A field can hold a pattern too, which destructures a struct, a tuple, an array or
a list inside a struct:

```krb
struct Point {
    pub x: i64;
    pub y: i64;
}

struct Rect {
    pub corner: Point;
    pub size: i64;
}

fun main(): unit {
    let rect = Rect { corner: Point { x: 1, y: 2 }, size: 5 };
    let Rect { corner: Point { x, y: top }, size } = rect;

    @println(x + top + size); // 8
}
```

The pattern has to list every field of the struct, and the value has to be that
struct. Reading a private field with a pattern follows the same rules as reading
it with `.`.

## Tuple Patterns

Write the names in `( )`, in the same shape as the tuple. Each name takes the
item in its place, and the pattern has to have as many items as the tuple. A pattern for one item needs the trailing comma, `(a,)`.

```krb
fun main(): unit {
    let (low, high) = (2, 9);
    let (name, (x, y)) = ("point", (3, 4));

    @println(high - low); // 7
    @println(name); // point
    @println(x + y); // 7
}
```

## Array Patterns

A pattern in `[ ]` takes the items of an array apart into new variables. Each
variable gets the array's item type, and the pattern has to name every item.

```krb
fun main(): unit {
    let scores = [100, 53, 77];
    let [first, second, third] = scores;
    let [[a, b], [c, d]] = [[1, 2], [3, 4]];

    @println(first + second + third); // 230
    @println(a + b + c + d); // 10
}
```

The length is part of an array's type, so the compiler knows when the pattern
has the wrong number of items. This is an error before the program runs:

```krb
fun main(): unit {
    let scores = [100, 53, 77];
    let [a, b] = scores; // Expected an array with 2 items, got [i64; 3].
}
```

To take only the first items, end the pattern with `..`. It stands for all the
items that are left. It has to be the last item in the pattern and it can't have a
name, so the items it covers can't be used. The array needs at least as many items
as the pattern names, and a shorter array is an error before the program runs:
`Expected an array with at least 3 items, got [i64; 2].`

```krb
fun main(): unit {
    let scores = [100, 53, 77];
    let [best, ..] = scores;

    @println(best); // 100
}
```

The pattern `[..]` fits any array. The pattern `[]` only fits an array with no
items, so it is an error for any other array.

A [list](#list-patterns) is taken apart with the same brackets, but its length
is only known while the program runs.

## List Patterns

A pattern in `[ ]` takes the items of a list apart into new variables. Each
variable gets the list's item type.

```krb
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];
    let [first, second, third, fourth] = scores;

    @println(first + fourth); // 141
}
```

A list can have any length, so the compiler can't know if the pattern fits. The
length is checked when the program runs, and if it is different the program
stops with an error:

```krb
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];
    let [a, b, c] = scores; // Expected a list with 3 items, got a list with 4 items.
}
```

To take only the first items, end the pattern with `..`. It stands for all the
items that are left. It has to be the last item in the pattern and it can't have a
name, so the items it covers can't be used. The list needs at least as many items
as the pattern names. A shorter list stops the program with
`Expected a list with at least 2 items, got a list with 1 item.`

```krb
fun main(): unit {
    let scores: [i64] = [100, 53, 77, 41];
    let [best, second, ..] = scores;

    @println(best - second); // 47
}
```

Because the length is unknown, check it first when the list might be short:

```krb
fun main(): unit {
    let scores: [i64] = [100];

    if (scores.len() >= 2) {
        let [best, second, ..] = scores;

        @println(best - second);
    }
}
```

The pattern `[..]` fits any list. The pattern `[]` only fits an empty list, and
any other list stops the program.

An [array](#array-patterns) is taken apart with the same brackets, but its length
is part of its type, so a pattern with the wrong number of items is caught before
the program runs.

## Ignoring A Value

Write `_` in a pattern to take a value without naming it. It can appear any
number of times in one pattern, in a struct, tuple, array or list pattern, and
inside nested patterns. A struct pattern still has to list every field, so
write `field: _` for a field you don't need.

```krb
struct Point {
    pub x: i64;
    pub y: i64;
}

fun main(): unit {
    let Point { x, y: _ } = Point { x: 4, y: 5 };
    let (_, label, _) = (1, "total", 3);
    let [_, last] = [10, 20];

    @println(x); // 4
    @println(label); // total
    @println(last); // 20
}
```

`_` doesn't declare a variable, so it can't be read afterwards. A list pattern
with `_` still checks the length of the list. Outside a pattern `_` is an
ordinary name: `let _ = 5;` declares a variable called `_`.

## Patterns At The Top Level

A pattern can be used at the top level of a file, where it declares a global
for each name. Its value has to be a comptime value, like any top-level `let`
or `var`, and the names of a `let` pattern can be used by later comptime
values.

```krb
struct Size {
    pub width: i64;
    pub height: i64;
}

let Size { width, height } = Size { width: 2, height: 3 };
let area = width * height;

fun main(): unit {
    @println(area); // 6
}
```
