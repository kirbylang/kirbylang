# CLI

![GitHub Release](https://img.shields.io/github/v/release/kirbylang/kirbylang)

## Binaries

| File          | Description                                         |
| ------------- | --------------------------------------------------- |
| `krb`         | Main CLI                                            |
| `krb-runtime` | Kirby runtime used to build standalone executables. |

### Prerequisites

- Linux/MacOS

### Installation

Download the latest release: [https://github.com/kirbylang/kirbylang/releases](https://github.com/kirbylang/kirbylang/releases)

## REPL

Start an interactive prompt to run Kirby code.

```shell
krb repl
```

## Language Server

```shell
krb lsp
```

Editors start this and talk to it with the
[Language Server Protocol](https://microsoft.github.io/language-server-protocol/)
on stdin and stdout. It shows the errors of the open files, and shows the type
of a variable, a parameter, a function, a method, a struct, an enum, a variant, a field, a trait, a type alias, a type parameter, a built-in type or any other
expression when the pointer is over it, and goes from a use of one of these to
where it is declared. It also shows an outline of a file, finds every place in a
project that uses a name, and renames a name in all of them.

It also suggests what you can write next as you type, and shows the parameters of
the function you are calling.

A rename is refused, with the reason, when it would not compile or would change
what a name means, when a file of the project has an error, and for names from
the standard library.

### Parentheses In Suggestions

By default, choosing a suggested function or method writes only its name:

```kirby
add
```

Turn on `kirby.completion.addParentheses` to write the parentheses too, with the
cursor between them, ready for the first argument:

```kirby
add()
```

If the function takes no arguments, the cursor goes after the parentheses.

In VS Code, open the settings, search for `kirby` and tick **Kirby › Completion:
Add Parentheses**. Or add this line to `settings.json`:

```json
"kirby.completion.addParentheses": true
```

It takes effect right away.

In another editor, add this to the initialization options in its settings for
`krb lsp`, then restart the server:

```json
{ "completion": { "addParentheses": true } }
```

## Run A File

```shell
krb run path/to/file.krb
```

Kirby loads the file and then calls its `main` function. A file needs
`fun main(): unit` to be run. See [Programs](./programs.md).

Anything after the path is passed to the program, which reads it with `@argc` and
`@argv`.

Without a path, `krb run` runs the project's `bin` file. See
[Projects](./projects.md).

## Run Code From A String

```shell
krb exec '@println("Hello World");'
```

`krb exec` and the REPL run snippets. A snippet can hold statements and needs no
`main`.

## Build Standalone Executable

A standalone executable can be built from a `*.krb` file.

```shell
krb build path/to/file.krb -o ./out
./out
```

The executable needs neither `krb` nor the source file. `krb build` copies
`krb-runtime` from the folder `krb` is in, unless `--runtime <path>` names another
one.

## Other Commands

| Command                        | Description                            |
| ------------------------------ | -------------------------------------- |
| `krb init`                     | Create a [project](./projects.md)      |
| `krb config [bin\|examples]`   | Print the project's config             |
| `krb example <name> [args...]` | Run a file from the project's examples |
| `krb compile <path>`           | Compile a file without running it      |
| `krb check`                    | Check the files of the project         |
| `krb lex <path>`               | Print a file's tokens                  |
| `krb parse <path>`             | Print a file's syntax tree             |
| `krb types <path>`             | Print the type of each expression      |
| `krb docs`                     | Open this documentation in a browser   |
| `krb --help`, `krb --version`  | Print the usage summary or the version |
