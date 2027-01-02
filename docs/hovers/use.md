Brings a name of another module into a file.

```kirby
use shop::money;
use shop::money::{Money, format as show};

fun main(): unit {
    @println(money::format(Money.of(250)));
}
```

The path starts with the project's `name`, or with `std` for the standard
library. The lines go at the top of the file.

`pub use` also makes the name a `pub` name of this file's module, so
`pub use shop::money::Money;` in `src/lib.krb` lets others write `use shop::Money;`.
