# Change Log

## Next

- Modules
  - **Breaking:** The value of a top-level `let` or `var` can't use an operator that calls a method, such as `+` on a struct with `impl Add`. It ran code while the file loaded, and could fail because a name was not there yet
  - Add modules: a file in a project's `src` folder is a module, and `use shop::cart;` lets another file use its names. See the [Modules](https://kirbylang.github.io/kirbylang/modules.html) page
    - `name` in `kirby.project.toml` is the first part of the names of a project's modules. `krb init` writes it, and `krb config name` prints it
    - A top-level name is private to its module, unless it is marked `pub`
    - User traits must be imported with a `use` statement to call their methods
    - `pub use shop::money::Money;` also makes a name of another module a `pub` name of this one
  - A `module name { ... }` block is a module inside a file. `super::` and `self::` start a path at the module around the code and at its own
    - The standard library is split into the modules `std::option`, `std::result`, `std::ops`, `std::cmp`, `std::display`, `std::default`, `std::date` and `std::collections`. `Option`, `Result` and the traits need no `use` line, and a program can declare any of their names itself
    - **Breaking:** `Date` needs `use std::date::Date;`, and `ReducerFn` needs `use std::collections::ReducerFn;`
    - **Breaking:** A program can't add methods to a type from the standard library, or implement a standard trait for one. It can give it its own traits
    - **Breaking:** `use`, `module` and `super` are reserved words
    - New tokens: `TOKEN_USE`, `TOKEN_MODULE`, `TOKEN_SUPER`
    - New AST nodes: `NODE_USE`, `NODE_MODULE`
    - LSP offers complete, hover and go to declaration for modules
- **Breaking:** Calls to `@print`, `@println`, `@eprint`, `@eprintln`, `@typeof`, `@is`, `@is_bool`, `@is_function`, `@is_number` and `@is_string` are now type checked. A wrong number or type of arguments is a compile error, in place of a runtime error, and their results have a type, so a `match` arm that prints returns `unit`
- A private field or method can be used by all the code in its module, and not only in the `impl` blocks of its type. A program is one module, so a function in the same file can use them
  - The error for using one from elsewhere says which module it is private to, as in `Field 'cents' is private to src/money.krb.`
  - The language server suggests them in the program they are declared in
- Type check the body of a function, method or lambda when its signature has a type error, such as an unknown type or a missing return type. Before, the body was skipped, so type errors in it were reported only after the signature was fixed
  - Also type check the methods of an `impl` of an unknown type or trait
  - Hover and suggestions work in these bodies
- Fix passing a native that takes any integer, such as `@argv` or `@str_slice`, to a generic function, which was reported as a wrong type
- Fix a function or lambda not type checking a top-level `let` or `var` declared below it
  - **Breaking**: a global lambda can no longer use a lambda declared below it that has neither a written type nor a written return type
- Fix a top-level `let` or `fun` being reassigned from code compiled before it
- Fix the REPL remembering the names of a line that failed to compile, so declaring a `struct` or function again changed how the first one was type checked
- A `struct` or `enum` with no body yet no longer swallows the declaration after it
- A parse error after a string with a missing closing quote now says which line the string started on
- Add `krb check`, which checks every file in the `src`, `bin` and `examples` of a project without running any
- An error about a whole file, such as a missing `main`, says which file it is
- A half written method or `impl` header no longer takes the function or type after it
- The values given to an unknown struct or an unknown field are now type checked, so mistakes inside them are reported
- A file with parse errors now has each missing part marked in its syntax tree
- Better recovery from unfinished code: the parser keeps more of the code around a parse error, including when a `}` is missing
- The language server shows a file's own parse errors when a module it needs does not load
- **Breaking:** When a field and a method share a name, `value.name` is always the field and `value.name()` is always the method, inside and outside the `impl`. Before, it depended on where the code was and on whether the field was private
- **Breaking:** Using a private field outside its struct's module (creating, reading, writing or destructuring it) is now a compile error, in place of a runtime error
- `krb types <path>` prints the type of each expression of a file, and each declaration and use of a name, for tooling support
- Language Server
  - `krb lsp` CLI command for starting the language server
  - VS Code extension supports the language server
  - Hover and go to declaration support, including on `self` and `Self`
  - Hover shows nothing on a blank line, a comment or punctuation between statements. Before, it showed the type of the block around it
  - Outline of a file, also while the file or another one of its project has errors
  - Find all references to a name, across the files of a project: its programs, its examples, its tests and `src`. A trait's method and the methods that implement it are listed together
  - Rename a name across the files of a project. A rename is refused when it would not compile or would change what a name refers to, when a checked file has an error, and for names from the standard library. A field and value left with the same name are written as the shorthand, and editors that take `documentChanges` get the version of each open file
  - Suggest what can be written next while code is being typed
  - Show the parameters of a function while its call is being typed, with the one at the cursor marked
  - Hover and suggestions in a lambda whose call does not have all its arguments yet
  - Check `stdlib/stdlib.krb`, and the copy that go to definition opens, as the standard library. Before, they were checked as a program, so each `native` in them was an error
  - Extract the selected expression into a variable, named after what it holds. VS Code then opens a rename box on the new name
  - Move the selected statements of a function to a new function, or those of a method to a new private method. What they need becomes its parameters, and what is used after them is returned
  - Fill in the missing arms of a `match`, or the missing fields of a struct literal
  - VS Code setting `kirby.completion.addParentheses`, off by default, to write the parentheses of a chosen function too
  - Hover and go to definition on more names: a generic function or a struct or enum name used as a value, the parameters of a trait's method, the built-in type of an `impl`, an enum's `equals`, and a called variable whose type is not known
- `krb` looks for `kirby.project.toml` in the folders above the file it's given, then in the current folder and the folders above that, so commands work from inside a project
- Fix a crash when printing a tuple, list or array that holds an undefined variable
- Fix crashes after an unknown return type, in a trait method or in a function used as a value
- Fix a crash on a `match` pattern that is a `-` with no number after it
- Fix a crash on a path that starts with something other than a name, such as `load_cart()::items::total`
- **Breaking:** An undefined name is now a compile error, in place of a runtime error. So a REPL function can't use a name from a later line, and a project library can't use a name that only the program declares
- Report every error found in the source through one error record with its start and end position, for tooling support
- The language server shows type errors, hover and go to definition in a file that does not parse
- The language server also reports the mistakes in an unfinished statement, such as a wrong argument or an undefined name
- Fix a crash when a generic function is passed where a type parameter is expected
- Fix a crash on a `match` over a tuple that holds an undefined name

## 0.5.1

- Fix `./scripts/increment-version.sh` script so it updates `unit/version.c` test. Prior to this fix the release pipeline fails unit tests since the test wasn't updated

## 0.5.0

- Errors show where they happened as `[path:line:column]` in place of `[line N]`
- Compiled functions now keep a table of spans instead of line information
- Each bytecode instruction now records the line where its code starts, or the method name's line for a method call, which changes some lines in runtime errors and bytecode listings
- Compiled functions now record variable names, so a future debugger can show them
- Add span information for tooling support
  - Tokens now store the starting line, not their ending line. This mostly affected multiline strings
  - Tokens now carry column information
  - Every AST node now carry span information
- **Breaking:** Remove `nil` from the language
- **Breaking:** If expressions without an else can't be used as the last line expression of a function (implicit return)
- **Breaking:** Fix bugs around `??` and `!` which now require `Option[T]` and `bool` respectively
- **Breaking:** Programs made with `krb build` before lines were counted from 0 must be built again
- **Breaking:** Several gaps in the definite assignment analysis fixed
- **Breaking:** Update more native functions to return `Option[T]` or `Result[T, E]`
  - | Fn                      | Now Returns              |
    | ----------------------- | ------------------------ |
    | `@getenv`               | `Option[string]`         |
    | `@parse_int`            | `Result[i64, string]`    |
    | `@parse_float`          | `Result[f64, string]`    |
    | `@read_file_to_string`  | `Result[string, string]` |
    | `@write_string_to_file` | `Result[unit, string]`   |
    | `@setenv`               | `Result[unit, string]`   |
    | `@str_index_of`         | `Option[i64]`            |
    | `@list_index_of`        | `Option[i64]`            |
    | `@list_pop`             | `Option[T]`              |

- Fixed `@write_string_to_file`, which never closed the file, and `@read_file_to_string`, which could crash when reading failed after the file was opened
- `Result` has the methods `expect`, `expect_err`, `map`, `map_err`, `unwrap_or` and `unwrap_or_else`, and implements `Display` (`Ok(4)`, `Err(7 is odd)`) and `Eq`. `expect(message)` stops the program with the message and the error
- **Breaking:** the error type of a `Result` has to implement `Display`, so `unwrap` and `expect` can show the error. `unwrap` stops with `Trying to unwrap Result::Err: ` and the error, where it stopped without it. A struct or enum used as an error needs an `impl Display`
- Fixed the message of `Option.unwrap` on `None`, which said `Tryung`
- A variant with no values, such as `Option::None`, takes its type arguments from the other arguments of a generic call, items of a list, fields of a generic struct literal, branches of an `if`/`else` or arms of a `match`: `[Option::None, Option::Some(1)]` needs no type
- **Breaking:** `@prompt` returns an `Option[string]`, `None` when the input has ended, and needs a message: `@prompt("")` shows none. `@stdin` returns a `string`, empty when nothing was sent, and takes no message
- A variant built in an `if`/`else` branch, a `match` arm or a block's last value takes its type arguments from the expected type, so `fun f(): Result[i64, string] = match (ok) { true => Result::Ok(1), false => Result::Err("no") };` works without a typed variable
- `Result[T, E]`, with variants `Err(E)` and `Ok(T)`
- **Breaking:** `@argv` returns an `Option[string]`
- `??` works on an `Option[T]`: `pages ?? 0` is the held value, or the fallback when the `Option` is `None`. The fallback has to be a `T`, and the result is a `T`. The fallback only runs when it is needed, and `a ?? b ?? 0` on Options gives the first one that holds a value.
- An enum can take type parameters, as in `enum Reading[T] { Missing, Value(T) }`, with bounds as on a struct (`enum Caption[T: Display]`). A type writes its arguments in brackets, `Reading[f64]`, and an alias can name one.
  - A variant takes its type arguments from where it is used, or from its values: `let a: Reading[f64] = Reading::Value(1)` holds `1.0`, and `Reading::Value("x")` is a `Reading[string]`. A variant that holds no value, such as `Reading::Missing`, needs a declared type, or the error is `Can't tell the type arguments of 'Reading'. Give the variable a type, such as 'Reading[i64]'.`
  - A `match` reads the values with the type arguments filled in, and checks every case. `impl Reading[T]` adds methods, takes its bounds from the enum, and `Self::Value(x)` builds a variant. A trait can be implemented for it, as in `impl[T: Display] Display for Reading[T]`.
- `Option[T]`, with variants `None` and `Some(T)`, is declared in `stdlib.krb`, so every program can use it. A program that declares its own `Option` gets `Already declared in this scope.`
- The messages about an impl's type parameters say "the type it is for" where they said "the struct", since an enum has them too.
- An enum is no longer a kind of struct at run time. `@typeof(Color)` gives `enum` for an enum's name, where it gave `struct`. The bytecode listing of a declaration shows `OP_ENUM` where it showed `OP_STRUCT`, and compiled units from an earlier version are refused.
- A trait can have type parameters, as in `trait Source[T] { fun next(self): T; }`, and an impl gives it arguments, as in `impl Source[i64] for Counter`. This works for structs, enums, primitive types, lists, arrays and tuples.
  - A bound can give the trait its arguments, as in `fun total[S: Source[i64]](source: S): i64`. An argument can be another parameter, as in `fun first[T, S: Source[T]](source: S): T`, and a call works out `T` from the impl.
  - **Breaking:** `impl Describe[i64] for Counter` was accepted and the `[i64]` was ignored. It is now an error, because the brackets hold the trait's arguments.
  - Not supported yet: bounds on a trait's parameters, a bound with arguments on a struct, alias or impl, and a trait with parameters as a supertrait.
- A trait call can name the trait's arguments after `::`, as in `Source::[i64].next(counter)`. The type has to implement the trait with those arguments.
- A struct or enum can implement a trait with type parameters once for each set of arguments, as in `impl Source[i64] for Counter` with `impl Source[string] for Counter`. A call picks the impl from its arguments or from the type the result is used as, as in `let n: i64 = counter.next();`. When neither decides, it is an error that shows the `Source::[i64].next(counter)` form. A bound such as `S: Source[i64]` picks the impl too.
  - Lists, arrays, tuples, primitives and generic structs still implement a trait once.
  - A trait's methods are named with the arguments in bytecode, as `Source[i64].next`.
- A generic struct can implement a trait, with the bounds on the impl: `impl[T: Display] Display for Box[T]`. `Box[Point]` has the trait's methods only if `Point` meets the bounds. An impl for only some arguments, such as `impl Display for Box[string]`, isn't supported yet.
- Tuples can have `impl` blocks in the standard library, which implements `Display`, `Eq` and `Ord` for tuples of up to 8 items
  - An impl names each item with its own type parameter, as in `impl[A: Eq, B: Eq] Eq for (A, B)`, and a one item tuple keeps its comma: `impl[A: Eq] Eq for (A,)`.
  - `Eq`: `equals` works, and a list of tuples has `==`, `contains` and `index_of` (they were errors).
  - `Ord`: `<`, `>`, `<=`, `>=` and `cmp` compare items in order, so `(1, 9) < (2, 0)` is `true`.
  - A tuple fills a bound such as `T: Eq` only if its items do
  - Each size is its own impl, so a tuple of 9 or more items has none.
  - A program can implement a trait it declares for a tuple, as in `impl[A: Display, B: Display] Describe for (A, B)`.
- `-p` (or `--project`) loads a project's `libs` for any file: `krb run -p tests/counter.krb`. It also works with `krb compile` and `krb build`. Without it, the libs load only for the project's `bin` file and its examples, as before. Using `-p` without a `kirby.project.toml` in the current folder is an error.
- User traits can be implemented on lists and arrays, as in `impl[T: Display] Describe for [T]` and `impl[T, const N] Describe for [T; N]`
- Trait bounds on lists and arrays, as in `impl[T: Display] [T]` and `impl[T: Eq] Eq for [T]`
  - An impl block's parameters can have bounds, and its methods are callable only when the items meet them.
  - `join`: `[90, 85, 70].join(", ")` is `90, 85, 70` when the items implement `Display`.
  - `Display`: `to_string()` and `$"{scores}"` give `[90, 85, 70]` when the items implement it.
  - `Eq`: `==` and `!=` compare items, so `[1, 2] == [1, 2]` is `true` (**breaking**, it was `false`).
  - `contains` and `index_of` use the item's `Eq` (**breaking**, items without `Eq` are an error).
  - `Ord`: `<`, `>`, `<=`, `>=` and `cmp` compare items in order, with a shorter list first.
  - A list fills a bound only if its items do, however nested, so `[[Cell]]` without `Display` is refused.
  - A trait impl for a list or array can have bounds, which it couldn't before.
- A number, string, bool or unit can fill a type parameter bounded by a trait it implements. `fun announce[T: Display](value: T): string = value.to_string();` accepts `announce(42)` and `announce("Ada")`, and a trait you declare and implement for `i64` or `string` works the same way. It was the error `i64 implements Display, but a primitive can't be used with a bound yet, required by T.` A list or array can fill a bound once an impl exists for it, but the standard library has none yet, so `announce([1, 2])` is still `[i64; 2] doesn't implement Display, required by T.`. Bound the item type instead, as in `fun show_all[T: Display](items: [T])`.
- A `kirby.project.toml` that isn't valid TOML is now an error that says what is wrong. It was ignored, as if the project had no settings.
- An entry in `libs` can be a `[prefix, path]` pair, such as `["logger", "src/logger.krb"]`. What the file declares is then written with the prefix: `logger::Logger.default()`. The file itself uses its names without it. Files can share a prefix, listed so that each comes after the ones it uses, and a prefix can have several parts, such as `app::logger`.
- `libs` in `kirby.project.toml` lists the files to load instead of `src/lib.krb`, in order: `libs = ["src/money.krb", "src/shop.krb"]`. A listed file that is missing is an error, and so is using a name that a later file declares. `krb config libs` prints the list.
- A project's `src/lib.krb` is loaded after the standard library when `krb run`, `krb example`, `krb compile` or `krb build` is used on the project's `bin` file or a file in its `examples` folder.
- Trailing commas: Wherever commas separate items, a comma may also follow the last one. This includes arguments, parameters, literals, types and patterns.
- Printing a list, array or tuple writes each item with its `impl Display`, at any depth. `@println([Shape::Circle(2.0)])` printed `[Shape::Circle]` and a list of structs printed `[Player instance]`. It now prints `[circle of radius 2]` and `[Ada (120)]`. Items without a `Display` impl print as before.
- A type for code that never finishes: `never`. `fun fail(message: string): never { @panic(message); }` can say it always ends the program, and a call to it fits wherever another type is expected: `let label: string = if (ready) { "go" } else { fail("not ready") };`.
  - A function that returns `never` can't use `return`. Every path through it has to end with `@panic`, `@exit` or another `never` function, or it is `'fail' returns never, so every path has to stop the program.`
  - A call to a `never` function ends the path, so no value is needed after it: `if (n == 0) { return "zero"; } else { fail("not zero"); }` is a `string` on every path.
  - `@panic` and `@exit` return `never`.
  - `never` can only be written as a return type or a type argument, such as `[never]`. Writing it as the type of a variable, parameter, struct field, tuple item or type alias is `'never' can only be a return type or a type argument.` A variable with no written type, such as `let v = fail("x");`, can still get the type `never`.
  - A `never` value works as an operand, cast, index, `{}` placeholder in an interpolated string and `match` value: `1 + fail("x")` and `fail("x") as f64` compile. An operator still checks its other operand, so `true + fail("x")` is `got bool and never.` A `never` value has no fields, methods or items, so using one as if it had is an error.
  - A `never` value doesn't decide a type that a later value can: `pick(fail("x"), 7)` and `[fail("x"), 1]` are made of `i64`. An array, tuple or struct literal built from `never` fits anywhere, so `[[fail("x")], [1]]` compiles, and so does an `if` with `[fail("x")]` in one branch and `[1]` in the other.
  - A `never` argument meets any trait bound of a type parameter, so `show(fail("x"))` compiles for `fun show[T: Display](value: T)`.
  - A method that returns `never` can implement a trait method that returns another type. A `never` function fits a function type with the same parameters, such as in the branches of an `if`.
  - A `[never]` list or `Box[never]` can't be used as a `[i64]` or `Box[i64]`: `Expected [i64], got [never].` A type parameter takes it.
- Pattern matching: `match` picks the first arm whose pattern fits a value, as an expression or a statement. `match (n) { 0 => "zero", -1 => "minus one", _ => "many" }` is `"zero"` for `0`.
  - A pattern can be a number, a string, `true` or `false`, which fit an equal value; a name, which holds the value inside its arm; `_`, which fits anything; or an enum variant such as `Color::Red`, written in full (`Self::Red` inside an `impl`).
  - Tuple, struct, list and array patterns take a value apart as in a `let`, and can hold any of the patterns above: `(true, _)`, `Parcel { fragile: true, kilos }` and `["add", item]`. A list pattern fits a list with exactly that many items, or at least that many when it ends with `..`.
  - Every arm must produce the same type, as the branches of an `if` must, and a plain number takes the number type of the matched value, so `200 => ...` fits a `u8`. An arm can instead end with `return`, `break`, `continue` or `@panic`.
  - A `match` has to cover every value: `This match doesn't cover false. Add an arm for it or a '_' arm.` A number or a string needs a name or `_` arm, and the error names what is missing, such as `(false, _)`, `[_]` or `Color::Blue`. `[]` and `[first, ..]` cover every list.
  - An arm that earlier arms already cover is an error: `This arm can never run, because earlier arms already cover every value it fits.`
  - A literal of the wrong type is `This pattern is a string, but the value it is matched against is an i64.` An array pattern with the wrong number of items is `Expected an array with 2 items, got [i64; 3].`
  - A `let` or `var` takes no literal or variant pattern: `let (a, 1) = pair;` is `Expect a pattern.` and `let Color::Red = color;` is `A variant pattern can only be an arm of a match.`
- **Breaking**: `match` is a reserved word, so `var match = 1;` is now `Expect variable name.`
- A call to `@panic` ends the path it is on, as `return` does. A function can end with `@panic("...");` instead of a value, a variable that one branch assigns is assigned after the `if` when the other branch panics, and a branch or `match` arm that panics has no effect on the type of the `if` or `match`. A function you write that panics does not end the path of its caller.
- VS Code extension: `match` has hover text and a snippet, `=>` is highlighted as one operator, and a `_` arm is highlighted as a wildcard. A `_` inside a tuple, struct or array pattern of an arm is not highlighted yet.
- **Breaking**: the standard library method names `toString`, `isEmpty` and `toList` are now `to_string`, `is_empty` and `to_list`. `Display`'s method is `to_string`, so a type that implements `Display` has to name its method `to_string`, and `$"{x}"` and `@println(x)` call it by that name. The old names are no longer defined, so `n.toString()` is `Can't access '.toString' on a i64.` The entries below keep the names that were current when they were written
  - A unit test checks that every `fun` name in the standard library has no capital letter after a lower case letter or digit
- **Breaking**: native function names are snake_case. Each capital letter becomes an underscore and a lower case letter, so `@strConcat` is now `@str_concat`, `@parseInt` is `@parse_int`, `@listIsEmpty` is `@list_is_empty` and `@readFileToString` is `@read_file_to_string`. All 53 names with a capital letter changed, and a name that was already lower case, such as `@println` or `@rand01`, did not. The old names are no longer defined, so a call to one is `Undefined variable '@strConcat'.` The entries below this one keep the names that were current when they were written
  - A unit test checks that every native name is lower case words joined by single underscores
  - The VS Code hover files and snippets use the new names
- VS Code extension: the names in a pattern are highlighted as variables, as in `let [a, b, ..] = list;` and `let (a, (b, _)) = nested;`. The fields in `Point { x, y }` are highlighted as properties in struct literals and struct patterns, whether written as a shorthand or with a value, including the last field of a literal that spans several lines and has no trailing comma. A `_` in a pattern has its own scope, `variable.language.wildcard`
- `_` in a pattern takes a value without declaring a variable: `let (_, b) = pair;`, `let Point { x, y: _ } = point;` and `let [_, last] = scores;`. It can appear any number of times in one pattern and in nested patterns. A struct pattern still has to list every field, and a private field taken by `_` is still an error. Outside a pattern `_` is an ordinary name, so `let _ = 5;` still declares a variable. Before this, `_` in a pattern declared a variable called `_`, and a second one was an `Already declared in this scope.` error
  - One new AST node, `NODE_PATTERN_WILDCARD` (46)
- An array pattern can end with `..` to take an array with more items than the pattern names: `let [first, second, ..] = scores;` needs an array with at least 2 items. `..` has to be the last item and can't have a name. A shorter array is a type error, such as `Expected an array with at least 3 items, got [i64; 2].`
- A list pattern can end with `..` to take a list with more items than the pattern names: `let [first, second, ..] = scores;` needs a list with at least 2 items. `..` has to be the last item and can't have a name. A shorter list stops the program with `Expected a list with at least 2 items, got a list with 1 item.`
  - New token `TOKEN_DOT_DOT`, a `hasRest` field on `PatternArrayNode`, and new opcode `OP_CHECK_MIN_LENGTH` (55)
- Destructuring an array with a pattern: `let [a, b] = pair;` declares `a` and `b` from the first and second items. The pattern has to have as many items as the array. The length is part of an array's type, so a wrong pattern is a type error, such as `Expected an array with 3 items, got [i64; 2].` `[]` matches an array with no items. Array patterns nest with struct and tuple patterns
- Destructuring a list with a pattern: `let [a, b] = names;` declares `a` and `b` from the first and second items. The pattern has to have as many items as the list. The length of a list is only known when the program runs, so a list with a different length stops the program with `Expected a list with 3 items, got a list with 2 items.` `[]` matches an empty list. List patterns nest with struct and tuple patterns
  - One new AST node, `NODE_PATTERN_ARRAY`, takes the `[ ]` syntax for both, and new opcodes `OP_CHECK_LENGTH` (53) and `OP_GET_FIXED_INDEX` (54)
- Destructuring a tuple with a pattern: `let (a, b) = pair;` declares `a` and `b` from the items, `(a,)` is the pattern for a one item tuple, and the pattern has to have as many items as the tuple. Tuple patterns nest with each other and with struct patterns, as in `let Entry { key, pair: (a, b) } = entry;`
- Destructuring a struct with a pattern: `let Point { x, y } = point;` declares `x` and `y` from the fields, `var` makes them assignable, `Point { x: a }` names a variable `a`, and a field can hold another pattern, as in `Outer { inner: Box { value } }`. The pattern has to list every field
- Destructuring at the top level of a file: `let (a, b) = (1, 2);` declares a global for each name. The value has to be a comptime value, like any top-level `let` or `var`. The names of a `let` pattern count as comptime `let`s for the declarations after it, and the names of a `var` pattern don't. A pattern can't declare a name `main`
- A struct literal can leave out `: value` when a variable has the field's name: `Point { x, y }` is `Point { x: x, y: y }`, and it can be mixed with other fields, as in `Point { x, y: 2 }`
- A type error for an argument, struct field, assigned variable or return value says where the expected type was declared
  - An argument names the function and its position: with `fun move_to(x: i64, y: i64): unit {}`, the call `move_to(1, "up")` says `Expected i64, got string. Argument 2 of 'move_to' takes i64.`
  - A struct field names the field and the struct: with `struct Point { pub var x: i64; }`, `Point { x: "left" }` says `Expected i64, got string. Field 'x' of Point is i64.`
  - An assigned variable names the variable: after `var count = 0;`, `count = "many";` says `Expected i64, got string. 'count' is i64.`
  - A return value names the function: with `fun age(): i64 { "unknown" }`, the error says `Expected i64, got string. 'age' returns i64.`
  - Nothing is added when the declared type is written right there, such as `let y: i64 = "a";`
- A call with the wrong number of arguments names the function, such as `'move_to' expects 2 argument(s), got 1.` for `move_to(1)`. For `Trait.method(value)`, the value is counted as an argument
- `identity[i64](3)` is `Can't write type arguments on a call.` and says that the arguments, or the type the result is used as, fill the type parameters.
- A mismatch with a type set by a generic struct says so, such as `Expected i64, got string. 'T' is i64 in Box[T].`
- An array length that no value has set prints as `_` in type errors, such as `Expected [i64; _], got [string; 1].` and `Can't negate fun ([i64; _]) => [i64].`
- A type parameter that a generic function's own type leaves unfilled prints as `_` in type errors, such as `Expected fun (i64) => i64, got fun (_, _) => (_, _).` for `pairUp[T, U]` used as a value. A parameter written in its own declaration keeps its name
- Fix a generic function being accepted where a value that isn't a function is expected, such as `let n: i64 = firstItem;`, `firstItem + 1` and an argument of a plain function. They now report `Expected i64, got fun ([_]) => _.`
- Fix an array literal such as `[1, 2, "a"]` reporting its numbers instead of the item that differs
- A type mismatch caused by an earlier value filling a generic parameter or array length says what it was set to, such as `Expected i64, got string. 'T' was already set to i64.` or `Expected [i64; 3], got [i64; 2]. 'N' was already set to 3.` This includes mismatches inside literals and lambdas
- Fix long type error messages being cut off after 255 characters
- Fix a lambda being accepted where its written parameter or return types don't match the expected function type
- Fix a value being accepted when it gave one generic parameter two types, such as an `(i64, string)` passed as `(T, T)`
- A type mismatch caused by an earlier value filling a generic parameter names the parameter, such as `Expected i64, got string. 'T' was already set to i64.`
- Tuples: fixed size groups of values such as `(1, "a")` and `(1,)`, with types such as `(i64, string)`
  - Items are read by position, such as `pair.0`, and can't be assigned
  - Digits straight after a `.` are a whole number, so `pair.0.1` reads two positions
  - `@print`, `@println` and `@typeof` accept tuples
  - `==` and `!=` compare tuples item by item, when every item's type implements `Eq`
  - Numbers in a tuple literal take their item types from an expected type, the other side of `==`, or the other branch of an `if`/`else`
  - New AST nodes `NODE_TUPLE` and `NODE_TYPE_TUPLE`, and new opcodes `OP_TUPLE` and `OP_GET_TUPLE_ITEM`
  - VS Code extension: highlight the positions in `pair.0.1` separately instead of as the number `0.1`
- **Breaking**: `enum` is a reserved word
- Add enums, such as `enum Colors { Red, Green }`
  - A variant is written `Colors::Red`
  - Printing or interpolating an enum needs `impl Display`
  - `==` and `!=` work without an `impl Eq`, which can still replace them
  - Enums take `impl` and `impl Trait for` blocks. A static method can't have a variant's name
  - New token: `TOKEN_COLON_COLON`
  - New opcodes: `OP_VARIANT`, `OP_GET_VARIANT` and `OP_VARIANT_NUMBER`
- Enum variants can have numbers, such as `enum(u16) Status { Ok = 200, Created }`
  - A variant can be cast to a whole number type that holds every variant's number. Any other cast of an enum is a compile error
- Enum variants can hold values: `Circle(f64)` holds them by position and `Rect { width: f64, height: f64 }` holds them by name
  - A variant takes one or more values, up to 255, with an optional trailing comma. An enum can mix these with plain variants, and a variant can hold its own enum, as in `Link(i32, Chain)`
  - Build a variant with the brackets it was declared with: `Shape::Circle(2.0)` or `Shape::Rect { width: 3.0, height: 4.0 }`. Named values can be written in any order and run in the order written. A variant with values can't be used without them, so `let make = Shape::Circle;` is `Variant 'Circle' holds values. Build it as 'Shape::Circle(f64)'.`
  - Read the values with `match`: `Shape::Circle(radius) => ...` or `Shape::Rect { width, height } => ...`. A pattern lists every value, and each can be a name, `_`, a literal or another pattern, such as `Shape::Rect { width, height: 0.0 }`. A pattern with the wrong brackets or count shows the right one: `Variant 'Color' holds 3 values, but this pattern has 2. Match it as 'Shape::Color(_, _, _)'.`
  - A `match` has to cover the values inside a variant, not only the variant, and it follows an enum that holds itself all the way down. `Shape::Circle(0.0)` alone is `This match doesn't cover Shape::Circle(_). Add an arm for it or a '_' arm.`
  - `==` and `!=` work when every value can be compared: numbers, `bool`, `string`, `unit`, tuples of those, and structs or enums that implement `Eq`. Two values are equal when they are the same variant and every value is equal, using a value's own `impl Eq` when it has one. Such an enum also satisfies a `T: Eq` bound and has an `equals` method. Whether an enum gets one is decided where it is declared, so in the REPL an `impl Eq` for a value's type has to come before the enum that holds it
  - A value that can't be compared, such as a list or a struct with no `impl Eq`, stops the generated comparison. Write `impl Eq` for the enum, which replaces it. The error names the cause: `Shape needs 'impl Eq for Shape' to support '==', because variant 'Owned' holds a Handle, which doesn't implement Eq.`
  - An enum with values can't have numbers (`Enums with values can't have explicit numbers.`) and can't be cast with `as`
  - `krb parse` prints `(variant Circle (values f64))` and `(variant Rect (named width f64 height f64))` in an enum, and a pattern as `(pattern-variant Shape::Rect (value width width) (value height h))`. New opcodes: `OP_NEW_VARIANT`, `OP_TEST_VARIANT` and `OP_GET_VARIANT_VALUE`
- The error for a declaration inside a block now names `enum` too
- **Breaking**: remove `@instanceOf`
- **Breaking**: a trait or type alias can't be named like a built-in type. It was accepted and then ignored
- Allow a method of a built-in type to be used as a value, as in `let length = "abc".len;`
- Fix a method used as a value in a generic function. On a struct it could run the type's own method instead of the trait's, and on a number it was a runtime error
- Allow a program to implement its own traits on `string`, `bool`, `unit` and the number types, as in `impl Describe for i64`. Only the standard library can implement the builtin traits for them
- Allow two traits to give one type instance methods of the same name. A call such as `value.label()` is then ambiguous and is an error, so write `Named.label(value)`. It was an error to implement the second trait
- **Breaking**: `cmp` on floats sorts `NaN` below every number and level with `NaN`. It returned `0`, which means equal. In a generic function, where `<` and the other ordering operators use `cmp`, `NaN < 1.0` is now `true`
- Change where a source build puts `krb`: `build/debug` for `just build` and `build/release` for `just build-release`, which is now optimized. `just install` installs the debug build and `just install-release` the release build. Neither builds, so run `just build` or `just build-release` first
- Change a bad array length, such as `[i64; n]`, to report one error, `Array length must be a whole number, as in '[i64; 3]'.`, in place of a syntax error that was often followed by a second one
- Change type mismatch errors to say "type parameter" before a type that is one. `Expected string, got string.` is now `Expected type parameter string, got string.`
- **Breaking**: a struct can't be named like a built-in type: `unit`, `bool`, `string` or a number type such as `i64`. It was accepted, but the name in a type annotation still meant the built-in type
- Fix a syntax error hiding the errors in a `type` declaration that follows it
- Change `@listSlice`, `@arrSlice` and the `slice` method to return an empty list when `start` equals `end`, as `@strSlice` does. It was an error
- Fix `<=` and `>=` being `true` when a float is `NaN`. Every direct comparison with `NaN` is now `false`. Generic code ordering values through `Ord` is unchanged. New opcodes `OP_LESS_EQUAL` (45) and `OP_GREATER_EQUAL` (46)
- Fix a number literal not taking the number type of an argument, as it does in `5 == x`. With a `u8` named `x`, `Eq.equals(5, x)`, `5.equals(x)` and `5.max(x)` were type errors
- `krb --help` lists the `docs` command, and no longer shows `krb docs 'search terms'`, which `krb docs` ignored
- **Breaking**: a type parameter now hides any type of the same name inside its declaration. A struct or alias was already hidden, and now a type such as `string` or `i64` is too, as in `fun id[string](x: string): string`. A parameter given type arguments, such as `Box[i64]` where `Box` is a parameter, is an error even when a struct or alias has that name
- **Breaking**: `Self` can't be the name of a type parameter. It was accepted and ignored, and is reported as `'Self' can't be the name of a type parameter.`
- **Breaking**: `const` is a reserved word. In the standard library it declares an array length as a parameter, as in `native fun @arrConcat[T, const N, const M](a: [T; N], b: [T; M]): [T];`, in place of the fixed names `N` and `M`
- **Breaking**: a list or array impl declares its parameters after `impl`, as in `impl[T] [T]` and `impl[T, const N] [T; N]`. Only the standard library writes these
- **Breaking**: a method can't declare a type parameter with the same name as one of its impl's, such as `fun with[T]` in `impl Box[T]`. It is reported as `Generic parameter 'T' is already declared.`
- Fix a standard library method being able to return one array length as another, such as a `[T; M]` as a `[T; N]`
- Fix a false type error in an array method with four or more type parameters of its own
- A type alias of a struct, including a generic alias, can be used in a struct literal and to call a static method
  - `type Alias = Struct;`: `Alias { n: 1 }` and `Alias.make()`.
  - An alias of a primitive type can call its static methods, such as `type Meters = i64;`: `Meters.default()`
- **Breaking**: a struct literal can't name a type parameter, such as `T { n: 1 }` inside `fun f[T]`, even when a struct is also called `T`
- VS Code extension: highlight `const` and trait names in list and array impls, and update the impl snippets and array native hovers
- VS Code extension: highlight `impl` blocks for primitives, lists and arrays, `native` declarations, built-in type names, every number suffix and method calls on literals, and add snippets for them, a `native` hover and an `@strToBytes` snippet
- **Breaking**: `native` is a reserved word. The standard library declares the types of natives with it, such as `native fun @listPop[T](list: [T]): T;`
- Fix a false `Can't tell what 'T' is from the arguments.` error when a generic function calls an array method such as `concat` on its own `[T; n]`
- Fix the compiler crashing on a function with many more than 255 parameters or generic parameters, or a call with many more than 255 arguments. It now reports the existing limit error
- Add natives for fixed size arrays: `@arrLen`, `@arrContains`, `@arrEqual`, `@arrCopy`, `@arrReverse`, `@arrJoin`, `@arrSlice`, `@arrConcat` and `@arrToList`. Their signatures name the array's length with the placeholders `N` and `M`, such as `fun ([T; N]) => [T; N]` for `@arrCopy`, which native signatures can use but user code can't. `@arrSlice`, `@arrConcat` and `@arrToList` return lists. There is no `@arrIsEmpty`, `@arrPush` or other function that changes an array's length, and a list native given an array (or the other way round) is a compile error
- A literal such as `[1, 2, 3]` now makes a fixed size array `[i64; 3]` unless a list type is expected. An empty literal `[]` is an error unless a type is expected (`Can't tell the item type of an empty literal.`), so write `let xs: [i64] = [];`, and a literal given directly to a list parameter of a native, such as `@listLen([])`, is still a list. Arrays have their own heap object `ObjArray` and their own bytecode `OP_ARRAY` (43), and `OP_ARRAY` (38) is renamed `OP_LIST`. Indexing works on arrays, an array literal with the wrong number of items for its type is an error, and a number literal index past the end of an array is a compile error (`Index 2 is out of range for [i64; 2].`). **Breaking**: a list native such as `@listPush` no longer accepts an unannotated literal held in a variable, so write `let xs: [i64] = [1, 2, 3];`, and `var xs = [];` needs a type too
- Parse and type check the fixed size array type `[T; n]`, such as `[i64; 3]`. The length is a whole number literal and is part of the type, so `[i64; 3]`, `[i64; 4]` and `[i64]` are all different types. New AST node `NODE_TYPE_ARRAY` (`TypeArrayNode`), and the message for an unclosed list type is now `Expect ']' after list element type.`
- Rename the growable `[T]` type from array to list. Its natives start with `@list` instead of `@arr` (`@arrPush` is now `@listPush`, and so on), and the old names are no longer defined. `@typeof` of a `[T]` value is now `"list"`. The compiler's `TYPE_ARRAY`, `NODE_TYPE_ARRAY` and `typeArray` are now `TYPE_LIST`, `NODE_TYPE_LIST` and `typeList`, and the heap object `ObjArray` is now `ObjList`
- CMake finds readline with `find_library` and uses `-DCMAKE_PREFIX_PATH`. On
  macOS it prefers Homebrew's readline to the system `libedit`, which shows no
  prompt or echo for piped input
- Fix a trait impl replacing a struct's own method of the same name, including a private one, when the trait impl was loaded after it, such as on a later REPL line. The own method now keeps the name, and `Trait.method(value)` calls the trait's
- Add `krb init` to initialize a new Kirby project
- Add `krb config` to view the project's `kirby.project.toml` configuration
  - `krb config bin` Prints the `bin` value
  - `krb config examples` Prints the `examples` value
- Add `krb build <path> -o <output>` to build a file into a single executable
  - The executable is a copy of `krb-runtime`, which has the VM but no
    compiler, with the compiled program attached. `krb-runtime` is installed
    next to `krb`. `--runtime <path>` names a different one
  - Compiled code has a byte form for the first time: it starts with `KRBC`
    and records the Kirby version, and a different version refuses to load it
- Change `@argc` and `@argv` so a script sees the same arguments however it is
  started
  - `@argv(0)` is the program and `@argv(1)` onward are the script's own
    arguments, so `krb run file.krb a b` and a built `./app a b` both have an
    `@argc()` of 3
  - `@argv(0)` is the path given to `krb run`, the path of the example for
    `krb example`, `exec` for `krb exec` and `repl` for `krb repl`
  - Before, a script also saw `krb`, the command and the path, so its first
    argument was `@argv(3)`. The `cat`, `env` and `fib` examples are updated
  - `krb exec <source>` now passes the arguments after the source to the script
- Fix `if`/`else` and lambdas failing as an implicit return, and a nested
  block's last expression wrongly returning from the whole function. Blocks
  and `if` now have one parser each, and only a function body returns its value
- Fix `@randBetween` almost never returning `min`, and losing precision with very large numbers
- Add immutable struct fields `struct Box { let value: f64 }`
- Add new native function `@now()` that returns the current unix timestamp
- Add `Date` struct to `stdlib.krb`
  - Has `new(timestamp)`, `now()`, `from_parts(...)` and `from(text)` static
    methods, and a `get_` method for the timestamp and each part
- Allow number literals to have `f64` or `F64` suffix e.g. `123f64`, `456F64`
- New CLI subcommand `krb docs` which opens `https://kirbylang.github.io/kirbylang/` in the default browser
- VS Code extension: fix wrong or missing details in several native function hovers
- Add `u8` number type
- Add the number types `i8`, `i16`, `i32`, `u16`, `u32`, `u64` and `f32`, and
  suffixes for every number type, such as `7i32` and `1.5f32`
- Add `as` keyword for casting between number types (`u8` <-> `f64`)
  - New opcode: `OP_CAST`
- An array index that is not a whole number, such as `array[1.5]` or
  `array[-0.5]`, is now a runtime error instead of being truncated to a whole
  number
- Make `i64` the default number type. A whole number literal such as `42` is
  `i64`, and a literal with a decimal point such as `1.5` is `f64`
  - A whole number literal still takes the expected type, so
    `let x: f64 = 42;` works
  - Dividing two integers drops the remainder: `7 / 2` is `3`
  - An `f64` array index is a type error. Cast it with `as i64`
  - `@argc`, `@now` and `@randBetween` return an `i64`, and `@exit`,
    `@strRepeat` and `@randBetween` take an `i64`
  - `Date` in `stdlib.krb` uses `i64` for its timestamp and parts
- Replace `@len` with `@strLen` and `@arrLen` to improve builtin function typechecking
- `@strIndexOf` returns `-1` when the string is not found
- Replace `@parseNumber` with `@parseInt` and `@parseFloat`
- `Ord`'s `cmp` returns an `i64`
- Whole number literals become `f64` where an `f64` is expected, including inside arithmetic, `if`/`else` branches and arrays. `let x: f64 = 7 / 2;` and `[1, 2.5]` no longer need `.0` on every number
- Dividing whole number literals where an `f64` is expected now divides as floats: `let x: f64 = 7 / 2;` is `3.5`, while `let x = 7 / 2;` is still `3`. Integer variables still divide as integers
- Clearer error when a number is too large for its type: `Integer literal 300 doesn't fit in u8, which holds 0 to 255.`
- Array types are written `[T]`, such as `let names: [string] = [];` or `fun total(numbers: [i64]): i64`. The `Array` type is removed
- Array natives are type checked by their element type: `@arrContains([1, 2], 2.0)` and `@arrPush(numbers, 2.5)` are type errors instead of quietly giving a wrong answer, and `@arrPop` gives the element type
- `@strSplit` returns an array of `string` and `@strToBytes` an array of `u8`
- `@strSlice`, `@strReplace` and `@strReplaceAll` are type checked
- Integer math that overflows its type is a runtime error instead of wrapping around: `255u8 + 1u8` stops with `Integer overflow: 255 + 1 doesn't fit in u8, which holds 0 to 255.`
- Fix a crash when a file's last instruction ends in an operand equal to `OP_RETURN`'s number
  - The compiler mistook it for a return and left out the script's final return, so the VM ran past the end of the bytecode
- Implement function and struct generics, without trait bounds, in the typechecker. This was only in the parser before.
- The `let` keyword on immutable struct fields is now optional `struct Box[T] { value: T; }`
- Fix `@rand`, `@rand01` and `@randBetween` returning nearly the same value on every run on systems whose `rand()` changes little between close seeds, such as macOS. Random numbers now come from `arc4random` on macOS, and from `random` seeded with the time (with nanoseconds) and the process ID elsewhere
- Change to require that the top level of a Kirby file must only be declarations. Any assigned values must be comptime values (literal values or references to already declared items e.g. function or let)
- Trait Bounds
  - Functions, structs, and type aliases can define traits a type parameter must implement
    - `fun sum[T: Add](a: T, b: T): T = a + b;`
    - `struct Addable[T: Add] { value: T }`
    - `type Summable[T: Display] = [T];`
  - Multiple bounds can be defined on a type parameter: `[T: Add + Eq]`
  - New builtin traits: `Add`, `Sub`, `Mul`, `Div`, `Mod` and `Neg`
  - Super trait methods are supported on bounded type parameters e.g. `[T: Ord]` can call `t.toString()`
  - Calling a static trait method through a bound, such as `T.default()`, is now a compile error: `Can't call a static method on type parameter 'T'.` It was a runtime error, `Undefined variable 'T'.`
  - **Breaking:** `==` and `!=` now require struct to implement the `Eq` trait. Comparing against identity is no longer available
- Primitive Impls
  - Add methods on primitive types: `"abc".len()`, `2.5.floor()`, `xs.push(1)`
    - Works on `string`, `bool`, `unit`, every number type, lists and arrays
    - You can't write your own: `impl f64 { ... }` is an error
  - Add `Display`, `Eq`, `Ord`, `Default` and the operator traits to primitive types, so `7.toString()` and `a.cmp(b)` work
  - Allow calling a static trait method on a primitive's type name: `f64.default()`
  - Add `Trait.method(value)` to call a trait's method by name: `Display.toString(point)`
    - Runs the trait's method even when the type has its own method with the same name
  - Fix a type's own method running instead of the trait's method of the same name, through a type parameter's bound, an operator, or printing a struct
  - Add a compile error when two traits give a struct the same method name, or a method is both an instance and a static method
  - Change the error for a primitive passed to a bounded type parameter to say why: `string implements Display, but a primitive can't be used with a bound yet, required by T.` It used to say `string doesn't implement Display`
  - Fix `@listSlice`, `@arrSlice` and the `slice` method rejecting a `start` of `0`. Their errors for a negative position now name the right argument

## 0.4.0

- Decouple compiler, GC, and VM
- Build `stdlib/stdlib.krb` into the binary, so `krb` runs from any directory
- Structs
  - [Accessibility modifiers `pub`](https://github.com/kirbylang/kirbylang/issues/9)
    - New token: `TOKEN_PUB`
    - New operand for `OP_FIELD`: `flag` where `0` is false, `1` is true
  - Hoist structs during compilation
  - Deprecate the call syntax e.g. `Point()`
- [`continue` keyword](https://github.com/kirbylang/kirbylang/issues/13)
- [String interpolation](https://github.com/kirbylang/kirbylang/issues/15): `$"Hello {name}!"`
  - New tokens: `TOKEN_INTERP_STRING`, `TOKEN_INTERP_START`, `TOKEN_INTERP_MIDDLE`, `TOKEN_INTERP_END`
  - New AST node: `NODE_INTERP_STRING`
  - Placeholders can be a `string`, `f64`, `bool`, or a type that implements
    `Display`, which converts with its `toString()`
  - `{{` and `}}` write literal braces: `$"{{{n}}}" // {n}`
    - A single `}` is an error: `$"Hello }" // Error at '$"Hello }"': Single '}' in interpolated string. Write '}}' for a literal '}'.`
  - Compiles to `@strConcat([...])`. No new opcode.
- Three or more strings joined with `+` compile to one `@strConcat([...])`
  instead of an `OP_ADD` per `+`
- Unit literal expression: `()`.
- Numbers print with as many digits as they need and no more: `10`, not
  `10.000000`, and `0.1 + 0.2` as `0.30000000000000004`. Numbers from `1e-6` up
  to `1e21` print in plain decimal form, others in exponent form (`1e-7`,
  `1e+21`). `print`, `@numberToString`, and printed arrays all use this format.
- New native functions:
  - `@assert(condition, message)`
  - `@panic(message)`
  - `@boolToString(b)`
  - Output: `@print(value)`, `@println(value)`, `@eprint(value)`,
    `@eprintln(value)`. They write a value the way `print` does, using a
    struct's `Display` impl when it has one
  - Math: `@floor(n)`, `@round(n)`, `@trunc(n)`, `@abs(n)`, `@sqrt(n)`, `@pow(base, exponent)`, `@min(a, b)`, `@max(a, b)`
  - Arrays: `@arrJoin(array, separator)`
    - Every element must already be a string. There is no implicit conversion
      to string, so joining numbers means mapping `@numberToString` first
  - Strings: `@strConcat(strings)`, `@strContains(s, sub)`, `@strIndexOf(s, sub)`, `@strSlice(s, start, end)`, `@strSplit(s, sep)`, `@strTrim(s)`, `@strToUpper(s)`, `@strToLower(s)`, `@strStartsWith(s, prefix)`, `@strEndsWith(s, suffix)`, `@strRepeat(s, count)`, `@strReplace(s, old, new)`, `@strReplaceAll(s, old, new)`
- Native functions are now prefixed with `@` (e.g. `len(x)` becomes `@len(x)`)
  - `@` is now a reserved character in declarations and assignment expressions
    - This prevents native functions from being reassigned
  - `__version__()` is now `@version()`
- Initial implementation of types and typechecker
  - Limitations
    - Generic types are ignored
  - Native function signatures
    - Calls to a native with a signature are checked like any other call
    - `@clock`, `@version`, `@exit`, `@rand`, `@rand01`, `@randBetween`,
      `@ceil`, `@readFileToString`, `@writeStringToFile`, `@numberToString`,
      `@boolToString`,
      `@fileExists`, `@getenv`, `@setenv`, `@argc`, `@parseNumber`, `@strIsEmpty`,
      `@assert`, `@panic`, `@floor`, `@round`, `@trunc`, `@abs`, `@sqrt`,
      `@pow`, `@min`, `@max`, `@strContains`, `@strStartsWith`,
      `@strEndsWith`, `@strTrim`, `@strToUpper`, `@strToLower`, `@strRepeat`,
      `@strSplit`
    - Still unchecked, pending generics: `@len`, `@typeof`, `@instanceOf`,
      `@is`, `@isNumber`, `@isFunction`, `@isBool`, `@isString`, `@isNil`,
      `@strConcat`, `@print`, `@println`, `@eprint`, `@eprintln`, and the `@arr*`
      family
    - Still unchecked, pending `Option[T]`: `@argv`, `@prompt`, `@stdin`,
      `@strIndexOf`
    - Still unchecked, pending more than two parameters: `@strSlice`,
      `@strReplace`, `@strReplaceAll`
  - Primitive types
    - `string`
    - `bool`
    - `unit`, written `()` as a value
    - `f64`
  - Complex Types
    - `fun (f64) => f64`
    - `Struct`
    - `Array`
  - Generic types
    - Parses but the generic types are ignored
    - `fun [T, U] (T) => U`
    - `Struct[T]`
    - `type MapFn[T, U] = fun [T, U] (T) => U;`
  - Type aliases
    - `type number = f64`;
  - Bindings
    - `var age: f64 = 100;`
    - `let name = "Kirby";`
  - Functions
    - `fun map(value: f64): f64 { ... }`
  - Lambdas
    - `let sum: fun (f64, f64) => f64 = fun (a: f64, b: f64): f64 { a + b };`
  - Struct fields
    - `struct Box { pub let value: f64; }`
  - Traits
    - `trait Display { fun toString(self): string; }`
    - Supertraits: `trait Ord: Eq { ... }`
    - `Self` type inside `impl` blocks
    - Traits can only be implemented once on a struct
    - A trait name can only be declared once, and can't reuse a builtin
      trait's name (`Display`/`Eq`/`Ord`/`Default`)
    - Builtin traits, always in scope: `Display`, `Eq`, `Ord`, `Default`
    - A circular supertrait chain (`trait A: A {}`, or `trait A: B {} trait B: A {}`) is a compile error
    - Require structs to implement `Eq` trait for `==`/`!=`
    - `print` uses a struct's `Display` impl: it prints what `toString()`
      returns
    - Limitations
      - `impl Trait for` a primitive type (`f64`, `string`, `bool`, `unit`) isn't supported yet -- needs the same static call-resolution work operator overloading does
      - No real operator overloading yet. `Eq` is only a typecheck. `==` still runs identity equality
- [Definite Assignment Analysis](https://en.wikipedia.org/wiki/Definite_assignment_analysis)
- Projects
  - Directories with `kirby.project.krb` in the root
  - `bin = "bin/main.krb"` for `krb run`
  - `examples = "examples"` for `krb example NAME`
- `krb` revamping
  - Subcommands
    - `krb run [path] [args...]`
    - `krb example <name> [args...]`
    - `krb exec <source>`
    - `krb repl`
    - `krb compile <path>`
    - `krb parse <path>`
    - `krb lex <path>`
- Removal of the `print` statement. Replaced by the builtin `@print`, `@println`, `@eprint`, `@eprintln` functions

- Refine shadow binding rules

  | Binding  | Shadowed By | Result                                              |
  | -------- | ----------- | --------------------------------------------------- |
  | `var`    | `fun`       | Invalid.<br>This is an effect of function hoisting. |
  | `var`    | `let`       | Valid                                               |
  | `var`    | `struct`    | Invalid.<br>This is an effect of struct hoisting.   |
  | `var`    | `var`       | Valid                                               |
  | `fun`    | `fun`       | Invalid                                             |
  | `fun`    | `let`       | Invalid                                             |
  | `fun`    | `struct`    | Invalid                                             |
  | `fun`    | `var`       | Invalid                                             |
  | `let`    | `let`       | Invalid                                             |
  | `let`    | `var`       | Invalid                                             |
  | `let`    | `fun`       | Invalid                                             |
  | `let`    | `struct`    | Invalid                                             |
  | `struct` | `let`       | Invalid                                             |
  | `struct` | `var`       | Invalid                                             |
  | `struct` | `fun`       | Invalid                                             |
  | `struct` | `struct`    | Invalid                                             |

## 0.3.0

- Support for escape characters in strings: `\n`, `\r`, `\t`, `\"`, `\\`
- Function body expressions: `fun sum(a, b) = a + b;`
- Function implicit returns: `fun sum(a, b) { a + b }`
- Move all functions in stdlib.krb to native functions
  - `is`
  - `isBool`
  - `isNumber`
  - `isFunction`
  - `isString`
  - `isNil`
  - `strIsEmpty`
- Block expressions: `var sum = { 5 + 10 };`
  - New bytecode op: `OP_CLOSE_BLOCK_EXPR n`
- If expressions
  - `@println(if (true) "Hello" else "World"); // Hello`
  - `@println(if (value > 9000) "Over 9000!" else if (value == 42) "Life, Universe, Everything" else "Error"); // Error`
  - `@println(if (false) 123); // nil`
- Lambdas
  - `var sum = fun (a, b) { a + b };`
- A shared library is now generated on build: `libkirby.{so,dylib,dll}`
- Transition from a single-pass to a multi-pass compiler
  - Introduce `lex` function which produces `TokenStream`
  - Introduce `parse` function which consumes `TokenStream` and produces `AstNode**`
  - Update `compile` function to consume `AstNode**` to produce bytecode
  - Forward referencing functions (use before declaring)
  - Add `break` statement in `for` and `while` loops
- Replace `class` with `struct` + `impl`
  - Struct initializers e.g. `Point { x: 1, y: 0 }`
  - All methods for structs are defined in the `impl` block
  - Instance methods accept `self` as the first argument. Otherwise it's a static method.
  - Constructors are declared as static methods. No more `init` constructor.
  - New function type: `TYPE_STATIC_METHOD` (Removes old `TYPE_INITIALIZER`)
  - New tokens: `TOKEN_IMPL`, `TOKEN_COLON`
  - Renamed token: `TOKEN_STRUCT` -> `TOKEN_CLASS`
  - Renamed token: `TOKEN_THIS` -> `TOKEN_SELF`
  - Renamed bytecode OP: `OP_CLASS` -> `OP_STRUCT`
  - New bytecode OP: `OP_STRUCT_INIT`
- Add support for shebangs `#!/usr/bin/env krb run`
- Add immutable bindings `let`

## 0.2.0

- Modulo operator: `%`
  - New token: `TOKEN_MODULO`
  - New bytecode op: `OP_MODULO`
- Short forms of `and`, `or`: `&&` and `||`
- Nullish coalescing operator (`??`)
  - New tokens: `TOKEN_QUESTION_QUESTION`
  - New bytecode OPs: `OP_JUMP_IF_NOT_NIL`
- Class field declarations
  - Class fields are no longer dynamically defined. They must be declared before use.
  - New bytecode OP: `OP_FIELD`
- Native function: `numberToString(number)`
- Arrays
  - New tokens: `TOKEN_LEFT_BRACKET`, `TOKEN_RIGHT_BRACKET`
  - New bytecode OPs: `OP_ARRAY`, `OP_INDEX_GET`, `OP_INDEX_SET`
  - New native functions:
    - `arrPush(array, value)`
    - `arrPop(array)`
    - `arrInsert(array, index, value)`
    - `arrRemove(array, index)`
    - `arrClear(array)`
    - `arrContains(array, value)`
    - `arrCopy(array)`
    - `arrIsEmpty(array)`
    - `arrEqual(a, b)`
    - `arrSlice(array, start, end)`
    - `arrConcat(a, b)`
    - `arrReverse(array)`
  - Update `len` native function to return array lengths as well

## 0.1.0

These are the documented changes to the language/syntax from the original Lox language.

- No class inheritance
- Native functions added
  - `exit`
  - `version`
  - `rand`
  - `rand01`
  - `randBetween`
  - `ceil`
  - `readFileToString`
  - `writeStringToFile`
  - `fileExists`
  - `getenv`
  - `setenv`
  - `len`
  - `typeof`
  - `argc`
  - `argv`
  - `prompt`
  - `stdin`
  - `instanceOf`
  - `parseNumber`
