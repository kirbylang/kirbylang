# Projects

A project in Kirby is still an early concept.

## New Project

```shell
mkdir my_project
cd my_project

krb init
```

This creates the project config file: `kirby.project.toml`.

```toml
# bin = "bin/main.krb"
# examples = "examples"
```

## Config

The project's config file

Remove the `#` in front of a setting to use it.

```toml
bin = "bin/main.krb"
examples = "examples"
```

`krb config` prints the file, and `krb config <key>` prints one setting.

```shell
krb config bin

# bin/main.krb

krb config examples

# examples
```

## Run

By default `krb run` (no file being passed) will run what's configured at `krb config bin`. Like any file that is run, it needs a `fun main(): unit`.

```shell
krb run
```

To pass arguments to that file, put `--` in place of the path:
`krb run -- one two`.

## Library

Code that several programs share goes in `src/lib.krb`. If the file exists, it is
loaded after the standard library, so a program can use what it declares without
importing it.

```kirby
// src/lib.krb
fun greeting(): string {
    return "hello";
}
```

```kirby
// bin/main.krb
fun main(): unit {
    @println(greeting());
}
```

It is loaded for the `bin` file (`bin/main.krb` when the setting isn't given) and
for the `.krb` files directly inside the `examples` folder, by `krb run`,
`krb example`, `krb compile` and `krb build`. It isn't loaded for other files, or
by `krb exec` or `krb repl`. Run `krb` from the folder that holds
`kirby.project.toml`.

A built program carries the library with it, so it doesn't need `src/lib.krb` to
run.

The file holds only declarations and can't declare a name that the program also
declares. A top-level `let` or `var` in a program can't use a value from the
library.

## Examples

`krb example <name>` runs `<name>.krb` from the `examples` folder. The folder is
`examples` when the setting isn't given.

```shell
krb example hello
```
