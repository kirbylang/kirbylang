Import an item from another module. These `use` statements go at the top of the file.

```kirby
use shop::money;
use shop::money::{Money, format as show};

fun main(): unit {
    @println(money::format(Money.of(250)));
}
```

Imported items can be re-exported by prepending `pub` to the `use` statement.

```kirby
// src/lib.krb
pub use shop::money::Money;
```

```kirby
// bin/main.krb
use shop::Money; // Re-exported from shop::money
```
