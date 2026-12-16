# Builtin Functions

Kirby has several builtin functions (native functions) available.

Builtin functions are prefixed, which makes them easy to tell apart from user functions. e.g. `@str_len`, `@getenv`

This also makes `@` a reserved character in identifiers.

Many of these are also [methods](./standard-library.md#methods-on-primitive-types),
such as `list.push(item)` for `@list_push(list, item)`.

## Lists

These work on lists `[T]` of any item type.

### `@list_clear`

Clears all values from a list.

```kirby
fun main(): unit {
    var list: [i64] = [1, 2, 3];

    @list_clear(list);

    @println(list); // []
}
```

### `@list_concat`

Concatenates two lists into a new list.

```kirby
fun main(): unit {
    var a: [i64] = [1, 2, 3];
    var b: [i64] = [4, 5, 6];
    var c = @list_concat(a, b);

    @println(a); // [1, 2, 3]
    @println(b); // [4, 5, 6]
    @println(c); // [1, 2, 3, 4, 5, 6]
}
```

### `@list_contains`

Returns if a list contains a value.

```kirby
fun main(): unit {
    var list: [i64] = [1, 2, 3];

    @println(@list_contains(list, 2)); // true
    @println(@list_contains(list, 99)); // false
}
```

### `@list_copy`

Copy a list to a new list.

```kirby
fun main(): unit {
    var a: [i64] = [1, 2, 3];
    var b = a;
    var c = @list_copy(a);

    a[0] = 100;

    @println(a); // [100, 2, 3]
    @println(b); // [100, 2, 3]
    @println(c); // [1, 2, 3]
}
```

### `@list_equal`

Shallow compares two lists' values for equality.

```kirby
fun main(): unit {
    var a: [i64] = [1, 2, 3];
    var b = a;
    var c = @list_copy(a);

    @println(@list_equal(a, b)); // true
    @println(@list_equal(b, c)); // true
    @println(@list_equal(a, c)); // true

    c[0] = 100;

    @println(@list_equal(a, c)); // false
}
```

### `@list_index_of`

Get the position of the first item equal to a value, counting from 0. It returns an `Option[i64]`: `Some` with the position, or `None` if the value is not in the list.

```kirby
fun main(): unit {
    let values: [string] = ["Hello", "World"];

    @println(@list_index_of(values, "World"));     // Some(1)
    @println(@list_index_of(values, "Not Found")); // None
}
```

## Reference

https://kirbylang.github.io/kirbylang/reference/builtin-functions.html#list_index_of

### `@list_insert`

Insert a value into a list at a specific index.

```kirby
fun main(): unit {
    var list: [string] = [];

    @list_insert(list, 0, "Hello");
    @list_insert(list, 1, "World");

    @println(list); // [Hello, World]
}
```

### `@list_is_empty`

Returns if a list is empty or not.

```kirby
fun main(): unit {
    @println(@list_is_empty([])); // true
    @println(@list_is_empty([1, 2, 3])); // false
}
```

### `@list_len`

Get the number of elements in a list, as an `i64`.

```kirby
fun main(): unit {
    @println(@list_len([1, 2, 3])); // 3
    @println(@list_len([])); // 0
}
```

### `@list_join`

Concatenates every element of a list into one string, separated by a separator string. Every element must already be a string.

```kirby
fun main(): unit {
    var parts: [string] = ["kirby", "is", "a", "language"];

    @println(@list_join(parts, " ")); // kirby is a language
    @println(@list_join(parts, ", ")); // kirby, is, a, language
    @println(@list_join(parts, "")); // kirbyisalanguage
}
```

### `@list_pop`

Remove and return the last value in a list. It returns an `Option`: `Some` with the value, or `None` if the list is empty.

```kirby
fun main(): unit {
    var list: [string] = ["Hello", "World"];
    var popped_value = @list_pop(list);

    @println(list); // [Hello]
    @println(popped_value); // Some(World)

    @list_pop(list);

    @println(@list_pop(list)); // None
}
```

### `@list_push`

Push a value onto the end of a list.

```kirby
fun main(): unit {
    var list: [string] = [];

    @list_push(list, "Hello");
    @list_push(list, "World");

    @println(list); // [Hello, World]
}
```

### `@list_remove`

Remove and return the value at a specific index. It is an error if the index is outside the list.

```kirby
fun main(): unit {
    var list: [i64] = [1, 2, 3];
    var removed = @list_remove(list, 0);

    @println(list); // [2, 3]
    @println(removed); // 1
}
```

### `@list_reverse`

Get a new list with the items in the opposite order. The original list isn't changed.

```kirby
fun main(): unit {
    var list: [i64] = [1, 2, 3];
    let reversed = @list_reverse(list);

    @println(reversed); // [3, 2, 1]
    @println(list); // [1, 2, 3]
}
```

### `@list_slice`

Copy the items from `start` up to, but not including, `end` into a new list. Positions count from `0`, and `start` can't be after `end`. When they are equal, the result is empty.

```kirby
fun main(): unit {
    var list: [i64] = [10, 20, 30, 40, 50];
    var slice = @list_slice(list, 1, 4);

    @println(slice); // [20, 30, 40]
}
```

## Arrays

These work on fixed size arrays such as `[i64; 3]`, of any length. Their
declarations in the standard library take the length as a `const` parameter:

```
native fun @arr_copy[T, const N](array: [T; N]): [T; N];
native fun @arr_equal[T, const N](a: [T; N], b: [T; N]): bool;
native fun @arr_concat[T, const N, const M](a: [T; N], b: [T; M]): [T];
```

So `@arr_copy` gives back an array of the same length, `@arr_equal` needs two arrays
of one length, and `@arr_concat` takes any two lengths. Only the standard library
can declare `const` parameters.

An array can't change length, so there are no push or pop functions. Use the `@list` functions on a list `[i64]`, and `@arr_to_list` to turn an array into a list.

### `@arr_len`

Get the number of elements in an array, as an `i64`. The length is part of the array's type, so it is known when the program is compiled.

```kirby
fun main(): unit {
    let a = [1, 2, 3];

    @println(@arr_len(a)); // 3
}
```

### `@arr_contains`

Returns if an array contains a value.

```kirby
fun main(): unit {
    let a = [1, 2, 3];

    @println(@arr_contains(a, 2)); // true
    @println(@arr_contains(a, 99)); // false
}
```

### `@arr_equal`

Shallow compares two arrays' values for equality. Both arrays must have the same length and item type.

```kirby
fun main(): unit {
    let a = [1, 2, 3];
    let b = [1, 2, 3];

    @println(@arr_equal(a, b)); // true
}
```

### `@arr_copy`

Copy an array to a new array of the same length.

```kirby
fun main(): unit {
    let a = [1, 2, 3];
    let b = @arr_copy(a);

    b[0] = 100;

    @println(a); // [1, 2, 3]
    @println(b); // [100, 2, 3]
}
```

### `@arr_reverse`

Returns a new array with the items of an array in reverse order, with the same length.

```kirby
fun main(): unit {
    let a = [1, 2, 3];

    @println(@arr_reverse(a)); // [3, 2, 1]
}
```

### `@arr_join`

Concatenates every element of an array of strings into one string, separated by a separator string.

```kirby
fun main(): unit {
    let parts = ["kirby", "is", "a", "language"];

    @println(@arr_join(parts, " ")); // kirby is a language
}
```

### `@arr_slice`

Copies the items from a start index up to an end index of an array into a new list. The result is a list because its length isn't known when the program is compiled. Positions count from `0`, and `start` can't be after `end`. When they are equal, the result is empty.

```kirby
fun main(): unit {
    let a = [10, 20, 30, 40, 50];
    let slice = @arr_slice(a, 1, 4);

    @println(slice); // [20, 30, 40]
}
```

### `@arr_concat`

Concatenates two arrays into a new list. The result is a list because its length isn't known when the program is compiled.

```kirby
fun main(): unit {
    let a = [1, 2, 3];
    let b = [4, 5, 6];

    @println(@arr_concat(a, b)); // [1, 2, 3, 4, 5, 6]
}
```

### `@arr_to_list`

Copies an array to a new list, which can grow and shrink.

```kirby
fun main(): unit {
    let a = [1, 2, 3];
    let list = @arr_to_list(a);

    @list_push(list, 4);

    @println(list); // [1, 2, 3, 4]
}
```

## Date/Time

### `@clock`

Get the processor time the program has used, in seconds. Time spent waiting, such as for input, isn't counted.

```kirby
fun main(): unit {
    @println(@clock());
}
```

### `@now`

Get the current number of whole seconds since 1970-01-01.

```kirby
fun main(): unit {
    let now: i64 = @now();

    @println(now);
}
```

## Environment

### `@getenv`

Get an environment variable's value. It returns an `Option[string]`: `Some` with the value, or `None` if the variable isn't set. A variable that is set to nothing is `Some("")`.

```kirby
fun main(): unit {
    let shell = @getenv("SHELL").unwrap_or("/bin/sh");

    @println($"Using {shell}");
}
```

### `@setenv`

Set an environment variable to a string value. It returns a `Result[unit, string]`: `Ok` when it is set, or `Err` with why it couldn't be, such as a name that is empty or holds `=`.

```kirby
fun main(): unit {
    @setenv("NAME", "WORLD").expect("NAME is a valid name");

    @println("Hello " + @getenv("NAME").unwrap());
}
```

### `@argc`

The number of arguments passed to the program, counting the program itself.

```kirby
fun main(): unit {
    @println(@argc()); // 2, for: krb run file.krb one
}
```

### `@argv`

Access the arguments passed to the program by index. `@argv(0)` is the program
and `@argv(1)` is the first argument. It returns an `Option[string]`: `Some` with
the argument, or `None` past the last one.

```kirby
fun main(): unit {
    let name = @argv(1) ?? "world";

    @println($"Hello, {name}");
}
```

## Errors

### `@assert`

Exit (code 70) with an error message if the asserted condition is `false`.

```kirby
fun main(): unit {
    @assert(1 + 1 == 2, "math is broken"); // passes

    @assert(false, "expected a positive number"); // assertion failed: expected a positive number
}
```

### `@panic`

Exit (code 70) with an error message. A call to `@panic` has the type `never`, so it fits wherever any other type is expected.

```kirby
fun main(): unit {
    @panic("unreachable state"); // panic: unreachable state
}
```

## IO

### stdout

#### `@print`

Write a value to stdout without a newline. A struct that implements `Display` is written with its `to_string()`.

```kirby
fun main(): unit {
    @print("Loading");
    @print("...");
}
```

#### `@println`

Write a value to stdout, followed by a newline. A struct that implements `Display` is written with its `to_string()`.

```kirby
fun main(): unit {
    @println("Hello, World");
    @println(0.1 + 0.2); // 0.30000000000000004
}
```

### stderr

#### `@eprint`

Write a value to stderr without a newline. A struct that implements `Display` is written with its `to_string()`.

```kirby
fun main(): unit {
    @eprint("error: ");
}
```

#### `@eprintln`

Write a value to stderr, followed by a newline. A struct that implements `Display` is written with its `to_string()`.

```kirby
fun main(): unit {
    @eprintln("something failed");
}
```

### stdin

#### `@prompt`

Show a message, then read in text from `stdin` until a newline (NL) is encountered. Pass `""` to show no message. It returns an `Option[string]`: `Some` with the text, or `None` when the input has ended before anything was read. A blank line is `Some("")`.

```kirby
fun main(): unit {
    let name = @prompt("Name: ").unwrap_or("Default Name");

    @println("Hello " + name);
}
```

To stop reading when the input ends, match on the result:

```kirby
fun main(): unit {
    while (true) {
        match (@prompt("> ")) {
            Option::Some(line) => @println(line),
            Option::None => { break; },
        }
    }
}
```

#### `@stdin`

Read in text from `stdin` until the end of file (EOF) is encountered. It takes no arguments and returns an empty string when nothing was sent.

```kirby
fun main(): unit {
    let text = @stdin();
}
```

### Files

#### `@file_exists`

Returns if a file or path exists at a given path.

```kirby
fun main(): unit {
    let path = @prompt("File Path: ");

    if (!@file_exists(path)) {
      @println("File doesn't exist '" + path + "'");

      @exit(1)
    }

    @println(path);
}
```

#### `@read_file_to_string`

Read the file at a path into a string. It returns a `Result[string, string]`: `Ok` with the text, or `Err` with why the file couldn't be read, such as it doesn't exist, it is a folder, or it is 2 GB or larger.

```kirby
fun main(): unit {
    match (@read_file_to_string("./path/to/file.txt")) {
        Result::Ok(text) => @println(text),
        Result::Err(problem) => @println($"Can't read the file: {problem}"),
    }
}
```

#### `@write_string_to_file`

Write a string to a file at a given path, replacing what the file held. It returns a `Result[unit, string]`: `Ok` when the text is written, or `Err` with why it couldn't be, such as the folder doesn't exist or the path is a folder.

```kirby
fun main(): unit {
    var path = @prompt("File: ").expect("should have response from user");
    var text = @prompt("Text: ").expect("should have response from user");

    match (@write_string_to_file(path, text)) {
        Result::Ok(_) => @println($"Saved {path}"),
        Result::Err(problem) => @println($"Can't save the file: {problem}"),
    }
}
```

## Math

### `@abs`

Get a number without its sign.

```kirby
fun main(): unit {
    @println(@abs(-3.5)); // 3.5

    @println(@abs(3.5)); // 3.5
}
```

### `@ceil`

Round a number up.

```kirby
fun main(): unit {
    @println(@ceil(1.6)); // 2
}
```

### `@floor`

Round a number down to the nearest whole number.

```kirby
fun main(): unit {
    @println(@floor(2.7)); // 2

    @println(@floor(-2.5)); // -3
}
```

### `@max`

Get the larger of two numbers.

```kirby
fun main(): unit {
    @println(@max(3, 7)); // 7

    @println(@max(-1, -5)); // -1
}
```

### `@min`

Get the smaller of two numbers.

```kirby
fun main(): unit {
    @println(@min(3, 7)); // 3

    @println(@min(-1, -5)); // -5
}
```

### `@pow`

Raise a number to a power. It is an error to raise `0` to a negative power, or a negative number to a fractional power.

```kirby
fun main(): unit {
    @println(@pow(2, 10)); // 1024

    @println(@pow(9, 0.5)); // 3
}
```

### `@round`

Round a number to the nearest whole number. Halves round away from zero.

```kirby
fun main(): unit {
    @println(@round(2.4)); // 2

    @println(@round(2.5)); // 3

    @println(@round(-2.5)); // -3
}
```

### `@sqrt`

Get the square root of a number. A negative number is an error. When the argument is a constant, such as `@sqrt(-1)`, the error is reported before the program runs.

```kirby
fun main(): unit {
    @println(@sqrt(16)); // 4

    @println(@sqrt(2.25)); // 1.5
}
```

### `@trunc`

Remove a number's fractional part, moving toward zero.

```kirby
fun main(): unit {
    @println(@trunc(2.7)); // 2

    @println(@trunc(-2.7)); // -2
}
```

## Numbers

### `@number_to_string`

Convert a number of any type to a string.

```kirby
fun main(): unit {
    @println(@number_to_string(123)); // 123
    @println(@number_to_string(255u8)); // 255
}
```

### `@parse_float`

Parse a number such as `1.5` or `-2` into an `f64`. It returns a `Result[f64, string]`: `Ok` with the number, or `Err` with what was wrong with the text.

```kirby
fun main(): unit {
    @println(@parse_float("1.5")); // Ok(1.5)
    @println(@parse_float("42")); // Ok(42)
    @println(@parse_float("2.5e-4")); // Ok(0.00025)
    @println(@parse_float("abc")); // Err(expected a number such as 1.5 or 2.5e-4 but got "abc")
}
```

### `@parse_int`

Parse a string of digits (with an optional sign `+` or `-`) into an `i64`. It returns a `Result[i64, string]`: `Ok` with the number, or `Err` with what was wrong with the text.

```kirby
fun main(): unit {
    @println(@parse_int("123")); // Ok(123)
    @println(@parse_int("-45")); // Ok(-45)
    @println(@parse_int("12x")); // Err(expected a whole number but got "12x")
}
```

## Random

### `@rand`

Get a random number.

```kirby
fun main(): unit {
    @println(@rand()); // for example, 1145892349
}
```

### `@rand01`

Get a random number from 0 to 1.

```kirby
fun main(): unit {
    @println(@rand01()); // for example, 0.22301528985752506
}
```

### `@rand_between`

Get a random whole number from min to max, as an `i64`. Both `min` and `max` can be returned, and every number in the range is equally likely.

```kirby
fun main(): unit {
    @println(@rand_between(1, 10)); // for example, 3
}
```

## Strings

### `@bool_to_string`

Convert a boolean to a string.

```kirby
fun main(): unit {
    @println(@bool_to_string(true)); // true
}
```

### `@str_contains`

Returns if a string contains another string.

```kirby
fun main(): unit {
    @println(@str_contains("hello world", "lo wo")); // true
    @println(@str_contains("hello", "xyz")); // false
}
```

### `@str_ends_with`

Returns if a string ends with another string.

```kirby
fun main(): unit {
    @println(@str_ends_with("hello", "lo")); // true
    @println(@str_ends_with("hello", "he")); // false
}
```

### `@str_index_of`

Get the position where a string first appears in another string, counting from 0. It returns an `Option[i64]`: `Some` with the position, or `None` if it does not appear.

```kirby
fun main(): unit {
    @println(@str_index_of("hello world", "world")); // Some(6)
    @println(@str_index_of("hello", "xyz")); // None
}
```

### `@str_to_bytes`

Convert a string to a list of `u8` bytes, one element per byte, in order. The elements are `u8`, so bytes 128..255 are preserved.

```kirby
fun main(): unit {
    let bytes: [u8] = @str_to_bytes("AB");
    @println(bytes[0]); // 65
    @println(bytes[1]); // 66
}
```

### `@str_is_empty`

Returns if a string's length is zero or not.

```kirby
fun main(): unit {
    @println(@str_is_empty("")); // true
    @println(@str_is_empty("Hello World")); // false
}
```

### `@str_len`

Get the number of bytes in a string, as an `i64`.

```kirby
fun main(): unit {
    @println(@str_len("Hello, World!")); // 13
    @println(@str_len("")); // 0
}
```

### `@str_repeat`

Repeat a string a number of times. The count must be a whole number, zero or more.

```kirby
fun main(): unit {
    @println(@str_repeat("ab", 3)); // ababab
    @println(@str_repeat("ab", 0)); // (empty string)
}
```

### `@str_replace`

Replace the first place a string appears in another string. Returns the string unchanged if it does not appear, or if the string to replace is empty.

```kirby
fun main(): unit {
    @println(@str_replace("a-b-c", "-", "+")); // a+b-c
}
```

### `@str_replace_all`

Replace every place a string appears in another string. Returns the string unchanged if it does not appear, or if the string to replace is empty.

```kirby
fun main(): unit {
    @println(@str_replace_all("a-b-c", "-", "+")); // a+b+c
}
```

### `@str_slice`

Get the part of a string from `start` up to, but not including, `end`. Both are whole positions from 0 to the length of the string. It is an error if either is outside the string, is not a whole number, or if `start` is after `end`.

```kirby
fun main(): unit {
    @println(@str_slice("hello world", 0, 5)); // hello
    @println(@str_slice("hello world", 6, 11)); // world
}
```

### `@str_concat`

Concatenate a list of strings into one string. Every element must already be a string.

```kirby
fun main(): unit {
    @println(@str_concat(["Hello", ", ", "World"])); // Hello, World
    @println(@str_concat([])); // an empty string
}
```

### `@str_split`

Split a string into a list of strings at each place the separator appears. An empty separator splits the string into single character strings.

```kirby
fun main(): unit {
    @println(@str_split("a,b,c", ",")); // [a, b, c]
    @println(@str_split("abc", "")); // [a, b, c]
}
```

### `@str_starts_with`

Returns if a string starts with another string.

```kirby
fun main(): unit {
    @println(@str_starts_with("hello", "he")); // true
    @println(@str_starts_with("hello", "lo")); // false
}
```

### `@str_to_lower`

Change the letters `A` to `Z` in a string to lower case. Other characters are not changed.

```kirby
fun main(): unit {
    @println(@str_to_lower("Hello, World!")); // hello, world!
}
```

### `@str_to_upper`

Change the letters `a` to `z` in a string to upper case. Other characters are not changed.

```kirby
fun main(): unit {
    @println(@str_to_upper("Hello, World!")); // HELLO, WORLD!
}
```

### `@str_trim`

Remove spaces, tabs, and newlines from both ends of a string.

```kirby
fun main(): unit {
    @println("[" + @str_trim("  hello  ") + "]"); // [hello]
}
```

## System

### `@exit`

Exit with an exit code. A call to `@exit` has the type `never`, so it fits wherever any other type is expected.

```kirby
fun main(): unit {
    var exit_code = 1;

    @exit(exit_code);
}
```

#### Valid Exit Codes

Exit codes must be from `0` to `255`.

A number written directly in the call is checked before the program runs.

```kirby
fun main(): unit {
    @exit(-1); // Error: function @exit expects argument 1 to be a non-negative number but got -1.
}
```

A number held in a variable is checked while the program runs.

```kirby
fun main(): unit {
    let exit_code = -1;

    @exit(exit_code); // function @exit expects argument 1 to be greater than or equal to 0 but got -1.
}
```

### `@version`

Get the current version of the Kirby language.

```kirby
fun main(): unit {
    @println(@version()); // for example, 0.4.0
}
```

## Types/Values

### `@typeof`

Get the name of a value's type, as a string. A number gives its number type, such as `i64`, `u8` or `f64`. `()` gives `"nil"`.

```kirby
struct Food {}

fun main(): unit {
    @println(@typeof(true)); // bool
    @println(@typeof(123)); // i64
    @println(@typeof(1.5)); // f64
    @println(@typeof("Hello World")); // string
    @println(@typeof(nil)); // nil
    @println(@typeof(())); // nil

    let items: [i64] = [1, 2];
    @println(@typeof(items)); // list
    @println(@typeof([1, 2])); // array

    @println(@typeof(main)); // function
    @println(@typeof(Food)); // struct

    let food = Food {};

    @println(@typeof(food)); // instance
}
```

### `@is`

Returns whether a value is of the named type.

The second argument is a name that `@typeof` returns, such as `"bool"`, `"string"`, `"i64"`, `"function"` or `"nil"`. There is no name that matches every number type, so use `@is_number` for that.

```kirby
fun main(): unit {
    @println(@is(true, "bool")); // true
    @println(@is(12345, "i64")); // true
    @println(@is(12345, "string")); // false
}
```

### `@is_bool`

Returns if a value is a bool or not.

```kirby
fun main(): unit {
    @println(@is_bool(false)); // true

    @println(@is_bool(123)); // false
}
```

### `@is_function`

Returns if a value is a function or not.

```kirby
fun sum(a: i64, b: i64): i64 = a + b;

fun main(): unit {
    @println(@is_function(@ceil)); // true
    @println(@is_function(sum)); // true
    @println(@is_function(123)); // false
}
```

### `@is_nil`

Returns if a value is `nil` or not.

```kirby
fun main(): unit {
    @println(@is_nil(nil)); // true
    @println(@is_nil(123)); // false
}
```

### `@is_number`

Returns if a value is a number or not.

```kirby
fun main(): unit {
    @println(@is_number(123)); // true
    @println(@is_number("Hello World")); // false
}
```

### `@is_string`

Returns if a value is a string or not.

```kirby
fun main(): unit {
    @println(@is_string("Hello World")); // true
    @println(@is_string(123)); // false
}
```
