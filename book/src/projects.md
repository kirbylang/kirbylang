# Projects

A project in Kirby is a collection of [modules](./modules.md).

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
```

## Config

The project's config file

Remove the `#` in front of a setting to use it.

```toml
name = "my_project"
bin = "bin/main.krb"
examples = "examples"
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

## Modules

The files in `src` hold the code that the project's programs share. Each is a
[module](./modules.md), which a `use` line brings into another file.

```kirby
// src/greeting.krb
pub fun hello(name: string): string = $"Hello {name}";
```

```kirby
// bin/main.krb
use my_project::greeting;

fun main(): unit {
    @println(greeting::hello("World"));
}
```

## Check

`krb check` checks every file in `src`, `bin` and `examples`, without running any.
It leaves out `tests`, as a test can have a mistake on purpose.

```shell
krb check
```

## Examples

`krb example <name>` runs `<name>.krb` from the `examples` folder. The folder is
`examples` when the setting isn't given.

```shell
krb example hello
```
