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
  run [path] [args...]
                         Run a file. Without a path, runs the "bin" file
                         from kirby.project.toml. Extra args are passed
                         to the script
  example <name> [args...]
                         Run <name>.krb from the project's examples
                         directory ("examples" in kirby.project.toml,
                         defaults to "examples")
  config                 Print config in 'kirby.project.toml'
  config [key]           Print config by key
                         Supported: name, bin, examples
  repl                   Start the interactive REPL
  exec <source>          Run source code given as a string
  compile <path>         Compile a file without running it
  check                  Check the project's src, bin and examples
                         without running them
  build <path> -o <output> [--runtime <path>]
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
krb run                           # runs the project's "bin" file
krb run -- arg1 arg2              # passes args to the project's "bin"
krb example hello                 # runs examples/hello.krb
krb docs                          # Open the Kirby docs
krb config                        # print kirby.project.toml
krb config name                   # print 'name' kirby.project.toml
krb config bin                    # print 'bin' kirby.project.toml
krb config examples               # print 'examples' kirby.project.toml
krb repl
krb compile path/to/file.krb
krb check                         # checks the whole project
krb build path/to/file.krb -o app # builds ./app, which runs the file
krb parse path/to/file.krb
krb exec '@println("Hello World");'
```

`krb` finds the project by looking for `kirby.project.toml` in the folder of the
file it's given, then in each folder above it. When there is no file, or none of
those folders has one, it looks in the current folder and each folder above it.
The nearest one is used, and the paths in it start from its folder.
`krb init` doesn't look: it creates the project in the current folder.

`krb compile` on a file in the project's `src` checks it together with the rest of
`src`.

`libs` in `kirby.project.toml` is not used any more, and is an error. See
[Moving from libs](../book/src/modules.md#moving-from-libs).

`krb check` checks every file in `src`, `bin` and `examples` of the project, and in the
folders inside them. It leaves out `tests`, as a test can have a mistake on purpose. The files in `src` are checked together. Each of the
others is a program, so it needs a `main` and is checked on its own. When `src` has an
error, the programs that use it are left out. The status is 0 when there is no error.

## Language Server

`krb lsp` talks to an editor with the Language Server Protocol on stdin and
stdout.

It keeps the text of each file the editor has open, including changes that are
not saved, and checks the file whenever it is opened or changed. The errors are
sent to the editor as diagnostics, the same errors `krb compile` finds in that
file. An error found in another file of the project is shown at the top of the file
being checked, with the other file's name, line and column.

On hover it checks the file again and shows the type of what is under the
pointer. A variable or parameter, at its declaration or where it is used, shows
as `name: type`. Other declarations start with their kind: `struct Counter`,
`enum Shape`, `variant Shape::Dot`, `field count: i64`, `trait Priced`,
`type alias Tally = Counter`, `type parameter T: Display`, `fun next: fun () => i64` and
`method Counter::next: fun () => i64`. A built-in type shows as
`builtin type i64`. A name from the standard library or another file shows the
same way, with its module, such as `struct shop::money::Money`. The name of a
module shows as `module shop::money`. A method of a built-in type starts with
its owner, such as `method string::len: fun () => i64`, or `method [T]::len: fun () => i64` for a list.
Any other expression shows its type.
A keyword also shows its description. `self` is a parameter of its method, so it
shows as `self: Counter`, and `Self` shows the struct or enum it stands for, such
as `struct Counter`. Where `Self` stands for neither, as in a trait, only the
description is shown.

On go to definition it checks the file again, and for a variable, parameter,
function, method, struct, enum, variant, field, trait, type alias or type parameter that is used, it answers with where it is
declared. `self` answers with the `self` in the method's parameter list, and
`Self` with the struct or enum. A built-in type is declared in no file, so it answers with nothing. A declaration in
another file of the project answers with that file, and a module with the start
of its file or with its `module` block. A declaration in the
standard library, which is built into `krb` and has no file, answers with a copy
the server writes to a cache folder as `stdlib-<version>.krb`, so two versions
of `krb` never share a file. The folder is the first of these that is set:
`KRB_LSP_CACHE_DIR`, `$XDG_CACHE_HOME/kirby`, then `~/Library/Caches/kirby` on
macOS or `~/.cache/kirby` elsewhere. If that file can't be written, it answers
with nothing. A name that refers to two declarations, such as the `x` of
`Point { x }`, which is a variable and a field, answers with both places.

The outline of a file (`textDocument/documentSymbol`) lists its functions,
structs with their fields, enums with their variants, traits with their methods,
type aliases, top level `let` and `var`, and the methods of each `impl`. It
leaves out parameters and local variables. It reads only the file, so it works
while the file or another one has errors.

Find references lists every place that refers to the name under the pointer. The
pointer can be on the declaration, on a use, or just after the name. A trait's
method and the methods that implement it count as one thing.

For a name declared in a file in `src`, the server also checks the other files of
the project that could use it: all of `src`, the `bin` file, and each file in the
`bin`, examples and `tests` folders that has a `use` line for the project. For a name
that is built in or from the standard library, it checks all of them but the ones in
`tests` without such a line. A file that is open but not saved is read as the editor
has it. No other file of the project is looked at. Nothing in the standard library is
listed.

Rename changes a name in all the places find references lists, and in the
declaration. `pricing::Price` keeps its path. A name that a
`use` line gives with `as` is left as it is. In `Point { x }`, a rename
started there renames the variable and writes `Point { x: left }`, and a rename
of the field writes `Point { left: x }`. When a rename makes a field and its
value or binding the same name, the shorthand is written: `Point { x: left }`
becomes `Point { left }`. `Self` stays `Self`.

An editor that takes `documentChanges` gets the version of each open file with
its edits, and a null version for a file that is not open.

Before it answers, the server makes the changes in memory and checks the files
again. It refuses the rename, and says why, when:

- a file it checks has an error,
- the new name is not a name, or the changed files have an error,
- a name would refer to something else than it did,
- the field or method is also used on a value whose type the checker does not
  know,
- the name is `self`, `Self`, the `main` a program starts at, or comes from the
  standard library, including a method such as `to_string`, or a function would
  become `main`,
- the name is one that a `use` line gives with `as`. Change it in that line.

Nothing happens on the name of a module. Rename its file, and then change the
`use` lines.

While you type, the server suggests what can be written at the cursor, and shows
the parameters of the function being called. In a `use` line it suggests the
project, its modules and their `pub` names. Elsewhere it suggests what the file can
use as it is, so a name of another module comes after a `use` line for it.

To have the parentheses of a chosen function written too, see
[Parentheses In Suggestions](../book/src/cli.md#parentheses-in-suggestions).

## Docs

`krb docs` opens <https://kirbylang.github.io/kirbylang/> in the default browser.

## Script Arguments

However a script is started, `@argv(0)` is the program and `@argv(1)` onward are
the script's own arguments.

| Started with              | `@argv(0)`               | `@argc()` for `a b` |
| ------------------------- | ------------------------ | ------------------- |
| `krb run file.krb a b`    | `file.krb`               | 3                   |
| `krb run -- a b`          | the project's `bin` file | 3                   |
| `krb example name a b`    | `<examples>/name.krb`    | 3                   |
| `krb exec '<code>' a b`   | `exec`                   | 3                   |
| `krb repl`                | `repl`                   | 1                   |
| `./app a b` (`krb build`) | `./app`, as it was typed | 3                   |
