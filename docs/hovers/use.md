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
