# Structs

Structs are custom data types that group together a set of [variables](#variables) (fields) and [functions](#functions) (methods) that operate on those fields.

A struct, trait or type alias can't use the name of a built-in type, such as
`string` or `i64`.

## Fields

Fields are defined in the struct's declaration body.

```krb
struct Counter {
    // Immutable
    initial: f64;
    let limit: f64;

    // Mutable
    var count: f64;
}
```

Fields are private and immutable by default.

- Use the `var` keyword to make fields mutable. This only controls whether the field can be reassigned, not whether its value can change.
- Use the `pub` keyword to make fields public.

Every field needs a type. Fields can't have default values.

## Creating A Struct

To create a struct, write its name, then give every field a value inside `{ }`.

```krb
struct Size {
    pub width: i64;
    pub var height: i64;
}

fun main(): unit {
    let size = Size { width: 2, height: 3 };

    size.height = 4;

    @println(size.width * size.height); // 8
}
```

When a variable has the same name as the field, write the name once. `Size {
width, height }` is the same as `Size { width: width, height: height }`, and
the two forms can be mixed.

```krb
struct Size {
    pub width: i64;
    pub height: i64;
}

fun main(): unit {
    let width = 2;
    let size = Size { width, height: 3 };

    @println(size.width * size.height); // 6
}
```

A struct can be taken apart with a pattern, such as `let Size { width, height } = size;`.
See [struct patterns](#struct-patterns).

## Private Fields

Fields without `pub` are private. Only the code in the struct's own
[module](./modules.md) can use them, including to give them their first value. A
file is a module, so the rest of the file the struct is in can use them too.

Code in another module can't create the struct by writing out its fields. The
struct needs to provide a function that does it.

```krb
module bank {
    pub struct Account {
        pub owner: string;
        balance: i64;
    }

    impl Account {
        pub fun open(owner: string): Self {
            Self { owner: owner, balance: 0 }
        }

        pub fun get_balance(self): i64 {
            self.balance
        }
    }
}

fun main(): unit {
    let account = bank::Account.open("Sam");

    @println(account.owner); // Sam
    @println(account.get_balance()); // 0
}
```

`open` is in the module `bank`, so it can set `balance`. `main` isn't, so
`account.balance` is an error there. Inside `impl Account`, `Self` means
`Account`. You call `open` on the struct's name, `bank::Account.open("Sam")`,
because you don't have an account yet.

## Methods

Methods are defined in the struct's implementation body.

```krb
impl Counter {
    pub fun increment(self): unit {
        self.count = self.count + 1;
    }

    pub fun get_count(self): f64 = self.count;

    pub fun run(self): unit {
        while (self.count <= self.limit) {
            @println($"Count: {self.count}");

            self.increment();
        }
    }
}
```

Methods are private by default: only the code in the same module can call them. Use
the `pub` keyword to make methods public.

A method whose first parameter is `self` is called on a value. A method without
`self` is a static method, called on the struct's name. Inside an `impl`, `Self`
is the struct.

```krb
struct Account {
    var balance: i64;
}

impl Account {
    pub fun open(): Self = Self { balance: 0 };

    pub fun deposit(self, amount: i64): unit {
        self.balance = self.balance + amount;
    }

    pub fun total(self): i64 = self.balance;
}

fun main(): unit {
    let account = Account.open();

    account.deposit(5);

    @println(account.total()); // 5
}
```

A method can also be used as a value. This works for the methods of built-in
types too. The method keeps the value it was taken from.

```kirby
struct Account {
    pub var balance: i64;
}

impl Account {
    pub fun total(self): i64 = self.balance;
}

fun main(): unit {
    let account = Account { balance: 5 };
    let total = account.total;
    @println(total()); // 5

    let length = "hello".len;
    @println(length()); // 5
}
```

A field and a method can share a name. Without parentheses the name means the
field, and with them it means the method. This is the same inside and outside the
`impl`.

```krb
struct Playlist {
    pub track_count: i64;
}

impl Playlist {
    pub fun track_count(self): string = $"{self.track_count} tracks";
}

fun main(): unit {
    let road_trip = Playlist { track_count: 12 };

    @println(road_trip.track_count); // 12
    @println(road_trip.track_count()); // 12 tracks
}
```

When only a field has the name, `button.press()` calls the function in the field.
When a method has it too, write `(button.press)()` to call the one in the field.

## Generic Structs

A struct can take types too. Write them in brackets after the name, and give them when you use the type.

```krb
struct Box[T] {
    pub var value: T;
}

impl Box[T] {
    pub fun new(value: T): Self[T] = Self { value: value };

    pub fun get(self): T = self.value;

    pub fun map[U](self, f: fun (T) => U): Self[U] = Self.new(f(self.value));
}

fun main(): unit {
    let number = Box.new(5);           // Box[i64]
    let text: Box[string] = Box { value: "hi" };

    @println(number.get());            // 5
}
```

`Box[i64]` and `Box[string]` are different types. The `impl` repeats the struct's types, and a method can add more, like `U` in `map`.
