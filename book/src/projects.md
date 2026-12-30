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
name = "my_project"
# bin = "bin/main.krb"
# examples = "examples"
# libs = ["src/lib.krb"]
```

## Config

The project's config file

Remove the `#` in front of a setting to use it.

```toml
name = "my_project"
bin = "bin/main.krb"
examples = "examples"
libs = ["src/lib.krb"]
```

`name` starts with a lower case letter and has only lower case letters, digits
and `_`. `krb init` takes it from the folder. It can't be `std`, which is the
standard library.

`krb config` prints the file, and `krb config <key>` prints one setting. A file
that isn't valid TOML is an error for every other command that reads it.

```shell
krb config name

# my_project

krb config bin

# bin/main.krb

krb config examples

# examples

krb config libs

# src/lib.krb
```

## Finding The Project

`krb` commands work from any folder inside a project. When a command is given a
file, `krb` looks for `kirby.project.toml` in the file's folder, then in each
folder above it. When there is no file, such as `krb run` or `krb config`, or
none of those folders has one, it looks in the current folder and each folder
above it. The nearest one is used.

The paths in `kirby.project.toml` start from the folder it is in.

```shell
cd my_project/src

krb run              # runs my_project/bin/main.krb
krb example hello    # runs my_project/examples/hello.krb
```

`krb init` doesn't search: it creates the project in the current folder.

## Run

In a Kirby project `krb run` will run `bin/main.krb` (if found) or whatever `bin` is configured to in `kirby.project.toml`.

```shell
krb run
```

## Libraries

Libraries in a Kirby project are `*.krb` file for shared code.

```kirby
// src/mylib.krb
fun greeting(name: string): string = $"Hello {name}";
```

This library is then added to `kirby.project.toml`:

```toml
# Other config...

libs = [
  "src/mylib.krb"
]
```

This makes it available to use in `bin/*.krb` and `examples/*.krb` files:

```kirby
// bin/main.krb
fun main(): unit {
    @println(greeting("World"));
}
```

For other files in the project, you can load `libs` by passing `--project` or `-p` to `krb`:

```shell
krb run --project tests/mytest.krb
```

This will cause an error if there is no [project](#finding-the-project) to load them from.

### Autoloading `src/lib.krb`

If the `src/lib.krb` file is found, it's automatically loaded if `libs` hasn't been defined in `kirby.config.toml`.

If `libs` has been defined in `kirby.config.toml`, then you can manually add `"src/lib.krb"` to `libs`s.

### Prefixes

Libraries defined in `libs` and also be assigned a prefix to help with code organization.

An entry can also be a `[prefix, path]` pair. The names that file declares are
then written with the prefix everywhere else.

```toml
libs = [
  ["logger", "src/logger.krb"]
]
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
- Files can share a prefix. Every file sees the names of all the others, in
  whichever order they are listed.
- A prefix can have several parts, such as `app::logger`.
- Only declared names get the prefix. Fields and methods belong to their type.
- A struct, enum, trait or type alias can't have the same name as a prefix.

A built program carries its libraries with it, so it doesn't need the files to
run.

A library holds only declarations and can't declare a name that the program or
another library also declares under the same prefix, or without one. A top-level `let` or `var` can't use a value from
another file.

`krb compile` and the language server check a library together with the project's
other libraries, under its own prefix.

## Examples

`krb example <name>` runs `<name>.krb` from the `examples` folder. The folder is
`examples` when the setting isn't given.

```shell
krb example hello
```
