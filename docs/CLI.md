# CLI

## Building

The `krb` and `krb-runtime` binaries are produced using the build scripts.

| Command               | Folder           | Build                           |
| --------------------- | ---------------- | ------------------------------- |
| `just build`          | `build/debug`    | Debug. The tests and unit tests |
| `just build-release`  | `build/release`  | Optimized and stripped          |
| `just build-memcheck` | `build/memcheck` | Debug with AddressSanitizer     |

## Installing

| Debug/Release | Command                |
| ------------- | ---------------------- |
| Debug         | `just install`         |
| Release       | `just install-release` |

## Usage

```
kirby 0.4.0

Usage: krb [-h] [-v] <command> [args]

Commands:

  init                   Initialize a new Kirby project in the current directory
  run [-p] [path] [args...]
                         Run a file. Without a path, runs the "bin" file
                         from kirby.project.toml. Extra args are passed
                         to the script. -p (--project) loads the
                         project's libs for any file
  example <name> [args...]
                         Run <name>.krb from the project's examples
                         directory ("examples" in kirby.project.toml,
                         defaults to "examples")
  config                 Print config in 'kirby.project.toml'
  config [key]           Print config by key
                         Supported: bin, examples, libs
  repl                   Start the interactive REPL
  exec <source>          Run source code given as a string
  compile [-p] <path>    Compile a file without running it
  build [-p] <path> -o <output> [--runtime <path>]
                         Build a file into an executable that runs it.
                         The runtime is krb-runtime next to krb, unless
                         --runtime says otherwise
  lex <path>             Print the tokens of a file
  parse <path>           Print the AST of a file
  types <path>           Print the types, declarations and uses in a file
  docs                   Open the documentation in a browser
  lsp [--stdio]          Run the language server for editors

Examples:

krb --help                        # -h is the short option
krb --version                     # -v is the short option
krb init                          # initialize a new Kirby project
krb run path/to/file.krb          # runs the file
krb run -p tests/one.krb          # runs the file with the project's libs
krb run                           # runs the project's "bin" file
krb run -- arg1 arg2              # passes args to the project's "bin"
krb example hello                 # runs examples/hello.krb
krb docs                          # Open the Kirby docs
krb config                        # print kirby.project.toml
krb config bin                    # print 'bin' kirby.project.toml
krb config examples               # print 'examples' kirby.project.toml
krb config libs                   # print 'libs' kirby.project.toml
krb repl
krb compile path/to/file.krb
krb build path/to/file.krb -o app # builds ./app, which runs the file
krb parse path/to/file.krb
krb exec '@println("Hello World");'
```

`krb` finds the project by looking for `kirby.project.toml` in the folder of the
file it's given, then in each folder above it. When there is no file, or none of
those folders has one, it looks in the current folder and each folder above it.
The nearest one is used, and the paths in it start from its folder.
`krb init` doesn't look: it creates the project in the current folder.

`krb compile` on a library of the project checks it with the libraries listed
before it in `libs`, under its own prefix. `-p` is not needed for that.

## Language Server

`krb lsp` talks to an editor with the Language Server Protocol on stdin and
stdout.

It keeps the text of each file the editor has open, including changes that are
not saved. It checks the open files when one is opened or closed, and after an
edit once 250 ms pass with no other edit, so errors don't come and go while you
type. Hover and go to definition don't wait for that. The errors are
sent to the editor as diagnostics, the same errors `krb compile` finds in that
file. An error found in a library of the project is shown at the top of the file
being checked, with the library's name, line and column.

On hover it checks the file again and shows the type of what is under the
pointer. A variable or parameter, at its declaration or where it is used, shows
as `name: type`. Other declarations start with their kind: `struct Counter`,
`enum Shape`, `variant Shape::Dot`, `field count: i64`, `trait Priced`,
`type alias Tally = Counter`, `type parameter T: Display`, `fun next: fun () => i64` and
`method Counter::next: fun () => i64`. A built-in type shows as
`builtin type i64`. A name from the standard library or a project library shows
the same way, such as `trait Display`. A method of a built-in type starts with
its owner, such as `method string::len: fun () => i64`, or `method [T]::len: fun () => i64` for a list.
Any other expression shows its type.
A keyword also shows its description. `self` is a parameter of its method, so it
shows as `self: Counter`, and `Self` shows the struct or enum it stands for, such
as `struct Counter`. Where `Self` stands for neither, as in a trait, only the
description is shown.

On go to definition it checks the file again, and for a variable, parameter,
function, method, struct, enum, variant, field, trait, type alias or type parameter that is used, it answers with where it is
declared. `self` answers with the `self` in the method's parameter list, and
`Self` with the struct or enum. A built-in type is declared in no file, so it answers with nothing. A declaration in a
library of the project answers with the library's file. A declaration in the
standard library, which is built into `krb` and has no file, answers with a copy
the server writes to a cache folder as `stdlib-<version>.krb`, so two versions
of `krb` never share a file. The folder is the first of these that is set:
`KRB_LSP_CACHE_DIR`, `$XDG_CACHE_HOME/kirby`, then `~/Library/Caches/kirby` on
macOS or `~/.cache/kirby` elsewhere. If that file can't be written, it answers
with nothing. A name that refers to two declarations, such as the `x` of
`Point { x }`, which is a variable and a field, answers with both places. It has
no other editor features yet.

## Docs

`krb docs` opens <https://kirbylang.github.io/kirbylang/> in the default browser.

## Script Arguments

However a script is started, `@argv(0)` is the program and `@argv(1)` onward are
the script's own arguments.

| Started with              | `@argv(0)`               | `@argc()` for `a b` |
| ------------------------- | ------------------------ | ------------------- |
| `krb run file.krb a b`    | `file.krb`               | 3                   |
| `krb run -p file.krb a b` | `file.krb`               | 3                   |
| `krb run -- a b`          | the project's `bin` file | 3                   |
| `krb example name a b`    | `<examples>/name.krb`    | 3                   |
| `krb exec '<code>' a b`   | `exec`                   | 3                   |
| `krb repl`                | `repl`                   | 1                   |
| `./app a b` (`krb build`) | `./app`, as it was typed | 3                   |
