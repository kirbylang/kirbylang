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
# libs = ["src/lib.krb"]
```

## Config

The project's config file

Remove the `#` in front of a setting to use it.

```toml
bin = "bin/main.krb"
examples = "examples"
libs = ["src/lib.krb"]
```

`krb config` prints the file, and `krb config <key>` prints one setting. A file
that isn't valid TOML is an error for every other command that reads it.

```shell
krb config bin

# bin/main.krb

krb config examples

# examples

krb config libs

# src/lib.krb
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
by `krb exec` or `krb repl`, unless you pass `-p` (or `--project`). Run `krb` from
the folder that holds `kirby.project.toml`.

### Other Files In The Project

A file such as `tests/counter.krb` is not the `bin` file or an example, so it
runs without the libraries and can't use what they declare. Put `-p` before the
path to load them:

```shell
krb run -p tests/counter.krb
krb compile -p tests/counter.krb
krb build -p tests/counter.krb -o counter
```

`-p` is only read before the path. In `krb run -p tests/counter.krb -p`, the
script gets the second `-p` as its own argument.

`-p` is not the default because a file in the project may declare a name that a
library already declares, such as a script in `tools/`. Loading the libraries for
it would then fail. Without a `kirby.project.toml` in the current folder, `-p` is
an error.

A library file is not one of those programs, so `krb compile` on it checks it
alone, and fails if it uses another library. Compile the `bin` file to check
every library.

To load other files instead, list them in `libs`:

```toml
libs = ["src/money.krb", "src/shop.krb"]
```

They load in the order listed, so a file can use what the files before it declare.
Using a name from a later file is an error, so files that need each other's names
go in one file. Paths are relative to the folder that holds `kirby.project.toml`, and each one has
to be a file that exists. When `libs` is set, `src/lib.krb` only loads if it is in
the list, and `libs = []` loads nothing.

### Prefixes

An entry can also be a `[prefix, path]` pair. The names that file declares are
then written with the prefix everywhere else.

```toml
libs = [["logger", "src/logger.krb"]]
```

```kirby
// src/logger.krb
struct Logger {}

impl Logger {
    pub fun default(): Self {
        return Logger {};
    }

    pub fun log(self, line: string): unit {
        @println(line);
    }
}
```

```kirby
// bin/main.krb
fun main(): unit {
    let log: logger::Logger = logger::Logger.default();

    log.log("started");
}
```

- Inside the file, names are written without the prefix. A local, parameter or
  generic parameter with the same name wins.
- Files can share a prefix. As with any files, each sees the names of the ones
  listed before it.
- A prefix can have several parts, such as `app::logger`. Write it without
  spaces around `::`.
- Only declared names get the prefix. Fields and methods belong to their type.
- A struct, enum, trait or type alias can't have the same name as a prefix, and
  a declared name can't start with one.

A built program carries its libraries with it, so it doesn't need the files to
run.

A library holds only declarations and can't declare a name that the program or
another library also declares under the same prefix, or without one. A top-level `let` or `var` can't use a value from
another file.

## Examples

`krb example <name>` runs `<name>.krb` from the `examples` folder. The folder is
`examples` when the setting isn't given.

```shell
krb example hello
```
