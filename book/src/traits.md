# Traits

Traits are a way to define an interface for shared behavior.

```krb
trait Area {
    fun get_area(self): f64;
}

struct Square {
    pub let size: f64;
}

struct Rect {
    pub let width: f64;
    pub let height: f64;
}

impl Area for Rect {
    fun get_area(self): f64 =
        self.width * self.height;
}

impl Area for Square {
    fun get_area(self): f64 =
        self.size * self.size;
}

fun main(): unit {
    let square = Square { size: 10 };
    let rect = Rect { width: 5, height: 10 };

    @println($"Square: {square.get_area()}");  // Square: 100
    @println($"Rect: {rect.get_area()}");  // Rect: 50
}
```

## Implementing Traits

Traits can be implemented on [structs](./structs.md), [enums](./enums.md), or [primitives](#primitives).

### Implementation Rules

- `impl Trait for Type` needs a trait or a type that the project declares. Any file
  of the project can hold it.
- `impl Type` needs a type that the project declares.
- An `impl` in another module than its type can use only the `pub` fields and methods
  of the type, and what it declares itself.

To implement a standard trait for a standard type, put the value in a struct of your
own.

## Fully Qualified Trait Methods

A type's own method wins over a trait's method with the same name.
`Trait.method(value)` calls the trait's version.

Two traits can have a method with the same name. When a type implements both and
has no method of its own by that name, `value.label()` is an error that asks for
`Named.label(value)`. Static methods can't share a name this way.

```kirby
struct Point {
    pub var x: f64;
    pub var y: f64;
}

impl Point {
    pub fun to_string(self): string = "own";
}

impl Display for Point {
    fun to_string(self): string = "trait";
}

fun main(): unit {
    let p = Point { x: 1, y: 2 };

    @println(p.to_string()); // own
    @println(Display.to_string(p)); // trait
}
```

## Traits With Type Parameters

A trait can have type parameters. Write them after the trait's name, and use them in the
method signatures. An impl gives the trait its arguments in the same brackets.

```krb
trait Source[T] {
    fun next(self): T;
}

struct Counter {
    pub var count: i64;
}

impl Source[i64] for Counter {
    pub fun next(self): i64 = self.count;
}

fun main(): unit {
    let counter = Counter { count: 7 };

    @println(counter.next()); // 7
}
```

Each argument can be any type, such as a list (`impl Source[[string]] for Lines`). A trait can
have more than one parameter, as in `trait Converter[In, Out]`, and an impl gives one argument
for each. An impl with too few or too many is an error:
`'Source' takes 1 type argument(s), but this impl gives 0.`

A method has to match the trait with the arguments put in. `impl Source[i64] for Counter` can't
have a `next` that returns a `string`.

A trait with parameters can be implemented for structs, enums, `string`, `bool`, `unit`, the
number types, lists, arrays and tuples. In an impl for a list or array, an argument can be the item type:
`impl[T, const N] Source[T] for [T; N]`.

### Bounds With Arguments

A bound on a function gives the trait its arguments, in the same brackets:

```krb
fun total[S: Source[i64]](source: S): i64 = source.next() + source.next();
```

The type has to implement the trait with those arguments. `Counter` above implements
`Source[i64]`, so `total(Counter { count: 7 })` is 14. A type that implements `Source[string]`
instead is the error `Counter implements Source[string], not Source[i64], required by S.`

An argument can be another type parameter. A call fills it in from the impl:

```krb
fun first[T, S: Source[T]](source: S): T = source.next();
```

`first(Counter { count: 7 })` is an `i64`, because `Counter` implements `Source[i64]`.

A bound gives all of the trait's arguments, so `S: Source` is the error
`'Source' takes 1 type argument(s), but this bound gives 0.`

### Implementing A Trait More Than Once

A struct or enum can implement a trait with type parameters once for each set of arguments:

```krb
impl Source[i64] for Counter {
    pub fun next(self): i64 = self.n;
}

impl Source[string] for Counter {
    pub fun next(self): string = "a";
}
```

The same arguments twice is `'Counter' already implements 'Source[i64]'.` A call such as
`counter.next()` picks the impl whose parameters take the arguments, and then the one whose result
the call is used as, so `let n: i64 = counter.next();` runs `Source[i64]`. When neither decides, it is
the error `Method 'next' is in both Source[i64] and Source[string]. Call it as
'Source::[i64].next(value)'.`. Name the impl with `Source::[i64].next(counter)`, or call it through
a bound, as in `fun total[S: Source[i64]](s: S)`.
A bound that leaves the arguments open, as in `S: Source[T]`, can't be filled by a type with several
impls. Two impls can't both give a static method of the same name.

### Calling With The Trait's Arguments

`Trait.method(value)` can name the trait's arguments after `::`:

```krb
@println(Source::[i64].next(counter));
```

The type has to implement the trait with those arguments. `Source::[string].next(counter)` on a
`Counter` that implements `Source[i64]` is the error `Counter implements Source[i64], not
Source[string].` Only a trait takes arguments after `::`, and only in a call.

Not supported yet:

- Lists, arrays, tuples and primitive types can implement a trait with parameters once, and so can
  a generic struct. A struct or enum can implement it once for each set of arguments.
- A trait's parameters can't have bounds, as in `trait Source[T: Display]`.
- A trait with parameters can't be another trait's super trait.
- A struct, type alias or impl can't have a bound with arguments, as in `struct Holder[S: Source[i64]]`.
  Only a function or method can.

## Traits On Built In Types

### Primitives

A trait you declare can be implemented for `string`, `bool`, `unit` and every
number type.

```kirby
trait Describe {
    fun describe(self): string;
}

impl Describe for i64 {
    fun describe(self): string = $"number {self}";
}

impl Describe for string {
    fun describe(self): string = "text " + self;
}

fun main(): unit {
    @println(7.describe()); // number 7
    @println("hi".describe()); // text hi
}
```

The builtin traits below are already implemented for these types by the standard
library, and you can't implement them yourself.

### Lists And Arrays

A trait you declare can be implemented for every list, and for every array. The
item type is a type parameter, which can have bounds. An array's length is a
`const` parameter.

```kirby
trait Describe {
    fun describe(self): string;
}

impl[T: Display] Describe for [T] {
    fun describe(self): string = "items: " + self.join(", ");
}

impl[T: Display, const N] Describe for [T; N] {
    fun describe(self): string = $"{self.len()} items: " + self.join(", ");
}

fun main(): unit {
    let scores: [i64] = [90, 85, 70];

    @println(scores.describe()); // items: 90, 85, 70
    @println(["Ada", "Grace"].describe()); // 2 items: Ada, Grace
}
```

The method can be called only when the items meet the bounds. A list also fills
a bound such as `T: Describe` when its items do. An impl can't name the item
type, so `impl Describe for [string]` is an error, and you can't add methods of
your own to a list or implement a builtin trait for one.

### Tuples

A tuple works the same way, with one type parameter for each item. Each size is
its own impl, up to 8 items, and a tuple of one item keeps its comma.

```kirby
trait Describe {
    fun describe(self): string;
}

impl[A: Display, B: Display] Describe for (A, B) {
    fun describe(self): string = $"{self.0} then {self.1}";
}

fun main(): unit {
    @println(("Ada", 90).describe()); // Ada then 90
}
```

Tuples of up to 8 items already implement `Display`, `Eq` and `Ord` when their
items do, so `(1, 9) < (2, 0)` is `true` and a list of pairs has `contains`.

## Builtin Traits

These traits are always in scope:

| Trait     | Method                                | Used by               |
| --------- | ------------------------------------- | --------------------- |
| `Display` | `fun to_string(self): string`         | printing and `$"{x}"` |
| `Eq`      | `fun equals(self, other: Self): bool` | `==` `!=`             |
| `Ord`     | `fun cmp(self, other: Self): i64`     | `<` `>` `<=` `>=`     |
| `Default` | `fun default(): Self`                 | `Type.default()`      |
| `Add`     | `fun add(self, other: Self): Self`    | `+`                   |
| `Sub`     | `fun sub(self, other: Self): Self`    | `-`                   |
| `Mul`     | `fun mul(self, other: Self): Self`    | `*`                   |
| `Div`     | `fun div(self, other: Self): Self`    | `/`                   |
| `Mod`     | `fun mod(self, other: Self): Self`    | `%`                   |
| `Neg`     | `fun neg(self): Self`                 | `-` (negate)          |

```krb
struct Point {
    pub x: i64;
}

impl Display for Point {
    fun to_string(self): string = $"Point({self.x})";
}

fun main(): unit {
    @println(Point { x: 1 }); // Point(1)
}
```

Printing a list, an array or a tuple writes each item with its own `Display`,
however deeply they are nested. An item without a `Display` impl is printed as
it always was. A list or array has its own `Display` when its items do, so
`$"{scores}"` and `scores.to_string()` write `[90, 85, 70]`. A tuple does the
same, as in `$"{pair}"`.

```krb
fun main(): unit {
    let points: [Point] = [Point { x: 1 }, Point { x: 2 }];

    @println(points); // [Point(1), Point(2)]
    @println((1, Point { x: 3 })); // (1, Point(3))
}
```

A generic struct can't implement a trait yet.

## Super Traits

Super traits are a way to declare that if you implement one trait, you must implement another.

```krb
trait Super {
    fun super(self): string;
}

trait Regular: Super {
    fun regular(self): string;
}

struct Value {}

impl Super for Value {
    fun super(self): string = "Super!";
}

impl Regular for Value {
    fun regular(self): string = "Regular!";
}

fun test[T: Regular](value: T): unit {
    @eprintln(value.super());
    @eprintln(value.regular());
}

fun main(): unit {
    let value = Value {};

    test(value);
}
```

`Ord` has a super trait of `Eq`.

```krb
struct Money {
  pub var cents: i64;
}

impl Eq for Money {
  fun equals(self, other: Self): bool = self.cents == other.cents;
}

impl Ord for Money {
  fun cmp(self, other: Self): i64 = self.cents - other.cents;
}

fun largest[T: Ord](a: T, b: T): T {
  if (a.cmp(b) >= 0) {
    return a;
  }

  return b;
}

fun same[T: Ord](a: T, b: T): bool = a.equals(b);

fun main(): unit {
  let m = largest(Money { cents: 5 }, Money { cents: 9 });
  @println(m.cents);
  @println(same(Money { cents: 1 }, Money { cents: 1 }));
  @println(same(Money { cents: 1 }, Money { cents: 2 }));
}
```

## Trait Bounds

A [generic function](#generic-functions) can say that its type has to implement a trait. Write the trait after a colon. The function can then call the trait's methods on that type.

```
// `Area` and `Rect` are declared above, under Traits
fun double_area[T: Area](shape: T): f64 = shape.get_area() * 2;

fun main(): unit {
    @println(double_area(Rect { width: 5, height: 10 }));  // 100
}
```

A call with a type that doesn't implement the trait is an error: `Rock doesn't implement Area, required by T.`

Use `+` to ask for more than one trait.

```
fun describe[T: Display + Eq](a: T, b: T): string {
    if (a.equals(b)) {
        return $"{a} is the same as {b}";
    }

    return $"{a} differs from {b}";
}
```

Structs and type aliases can have bounds too. An `impl` takes the bounds of its struct, so you don't write them again.

```
struct Labeled[T: Display] {
    pub var value: T;
}

impl Labeled[T] {
    pub fun label(self): string = $"<{self.value}>";
}
```

### Operators

An operator on a struct calls a method of a trait: `a + b` calls `a.add(b)` from the `Add` trait. The traits are `Add`, `Sub`, `Mul`, `Div`, `Mod` (`+ - * / %`), `Neg` (unary `-`), `Eq` (`==` and `!=`) and `Ord` (`<`, `>`, `<=` and `>=`). A bound lets generic code use them, and numbers can be used with any of these bounds.

```
struct Vec2 {
    pub var x: f64;
    pub var y: f64;
}

impl Add for Vec2 {
    fun add(self, other: Self): Self =
        Vec2 { x: self.x + other.x, y: self.y + other.y };
}

fun sum[T: Add](a: T, b: T): T = a + b;

fun main(): unit {
    @println(sum(1, 2));                                   // 3
    let v = sum(Vec2 { x: 1, y: 2 }, Vec2 { x: 3, y: 4 }); // Vec2 { x: 4, y: 6 }
}
```

`==` on two structs calls their `equals`, so it follows the struct's `Eq` impl.

Calling a static trait method through a bound, like `T.default()`, isn't supported yet.

A primitive type can fill a bounded parameter when it implements the trait:
`"hi"` can be passed where `T: Display` is expected, and a number where
`T: Add` is. A primitive without the impl is an error, such as a string where
`T: Ord` is expected.

A list, array or tuple can fill a bounded parameter when its items meet the
trait too. `announce([90, 85, 70])` and `announce((1, "a"))` work where
`T: Display` is expected, and a list of structs without `Display` is an error.
A function can also put the bound on the items:

```
fun show_all[T: Display](items: [T]): string {
    var text = "";

    for (var i = 0; i < items.len(); i = i + 1) {
        text = text + items[i].to_string() + " ";
    }

    return text;
}

fun main(): unit {
    @println(show_all([90, 85, 70]));     // 90 85 70
    @println(show_all(["Ada", "Grace"])); // Ada Grace
}
```

## Traits On Generic Structs

A generic struct can implement a trait. Write the struct's type parameters after `impl`, with
the bounds the impl needs, and repeat them on the struct in the same order:

```krb
struct Box[T] {
    pub var value: T;
}

impl[T: Display] Display for Box[T] {
    pub fun to_string(self): string = "Box(" + self.value.to_string() + ")";
}

fun main(): unit {
    @println(Box { value: 1 }.to_string()); // Box(1)
}
```

The struct needs no bound. `Box[Point]` has `to_string` only if `Point` implements `Display`.
Calling it on one that doesn't is `Can't call 'to_string' on Box[Point]: Point doesn't implement
Display, required by T.`. A trait with parameters works too: `impl[T] Source[T] for Box[T]`.

Not supported yet: an impl for some arguments only, such as `impl Display for Box[string]`.
Leaving out the parameters, as in `impl Display for Box`, is
`'Box' takes 1 type parameter(s), so list them after 'impl', as in 'impl[T] Display for Box[T]'.`
