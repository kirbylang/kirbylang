# Tests

The language's E2E tests are file based. A test is a `.argv` file, and the
other files that belong to it are named after it:

| Example File    | Description                                              |
| --------------- | -------------------------------------------------------- |
| `test.krb.argv` | Arguments for `krb`, one per line. This file is the test |
| `test.krb`      | The program the arguments refer to, if any (`$file`)     |
| `test.krb.out`  | Expected `stdout` output                                 |
| `test.krb.err`  | Expected `stderr` output                                 |
| `test.krb.exit` | Expected exit code                                       |
| `test.krb.in`   | Text sent to `stdin`, which is empty without this file   |
| `test.krb.env`  | Environment Variables                                    |

## The `.argv` File

Each line is one argument for `krb`, subcommand included. A line is expanded
like text inside double quotes:

- `$file` is the path of the test's program: the path of the `.argv` file
  without `.argv`, such as `./tests/run/new_test.krb`
- `$(...)` runs a command, so `$(cat $file)` is the contents of the program
- Nothing is split, so a line with spaces is one argument and quotes are plain
  characters
- A blank line is an empty argument
- `\$` is a literal `$`

Run a file:

```
run
$file
```

Run the contents of a file as a string:

```
exec
$(cat $file)
```

`$(...)` removes trailing newlines, so the source `exec` receives has no final
newline. The bytecode listing in the `.err` snapshot shows that, and it differs
from `krb run` on the same file.

A test does not need a program. An `.argv` file with its snapshots is enough,
such as `exec` followed by a line of source.

If a line cannot be expanded, that test fails and the rest still run.

## Running In Another Folder

`krb run` with no path and `krb example` read `kirby.project.toml` from the
current folder. A test runs them from a project by putting a `cd` in its `.env`.
`BIN` is an absolute path and is exported, so it still runs after the `cd`. The
project the tests use is in `tests/fixtures/project`.

```
cd tests/fixtures/project
```

## Normalizing Output

`tests/.normalize.sed` holds `sed -E` rules. They are applied to `stdout` and
`stderr` before they are compared, or written by `--update`. Output that changes
with every release, such as the version in the usage text, the REPL's banner and
the project's banner, is written as `<version>` in the snapshots. The file the
language server writes the standard library to is written as
`<stdlib cache file>`, because its path holds the version and the folder. A test
that makes the server write it sets `KRB_LSP_CACHE_DIR` in its `.env` to a
folder of its own under `tests/.tmp`, which git ignores.

## Writing A Test

1. Create a new file in the [`tests/run`](./run) directory: `./tests/run/new_test.krb`
2. Create `./tests/run/new_test.krb.argv` with the arguments for `krb`:

   ```
   run
   $file
   ```

3. Add test kirby code. A program run with `krb run` holds only declarations and
   needs a `fun main(): unit`. A program run with `exec` is a snippet and needs
   neither.
4. Implement feature being tested
5. [Update snapshots](#update-snapshots) which will create `./tests/run/new_test.krb.out`, `./tests/run/new_test.krb.err`, `./tests/run/new_test.krb.exit` files
6. Validate new snapshots. Confirm no other snapshots updated.
7. Commit snapshots if everything is verified

## Run Tests

The tests are run using the [tests.sh](../scripts/tests.sh) script.

```shell
./scripts/tests.sh
```

### Filtering Tests

Only run the tests whose name contains a pattern.

#### Patterns

For the path `run/lists/list_index_of.krb`, a pattern would be `list_index_of`.

```
./scripts/tests.sh list_index_of
```

### Configuration

| Variable      | Default                     | Description                      |
| ------------- | --------------------------- | -------------------------------- |
| `BIN`         | `./build/debug/kirby-test`  | The program the tests run        |
| `TESTS_DIR`   | `./tests`                   | The folder that holds the tests  |
| `JOBS`        | The number of CPUs          | How many tests run at a time     |
| `DIFF_LINES`  | `30`, or `0` in CI          | Lines shown per diff. `0` is all |
| `FAILURE_LOG` | `./build/test-failures.log` | Where whole diffs are saved      |

The `.err` snapshots hold the bytecode listing, so `BIN` must be a build that
prints it, such as `kirby-test`. The release build `krb` does not.

### Output

A passing run prints only the totals. A failed run prints the diff of each
failed test, then ends with the names of the failed tests and a command that
runs them again.

Each diff is cut to 30 lines in the terminal. The whole diffs are saved in
`build/test-failures.log`. In CI, where `CI` is set, they are not cut.

To list every test, passing ones too, and show whole diffs:

```shell
./scripts/tests.sh --verbose
```

### Parallel Runs

Tests run at the same time, one per CPU. A test must not depend on another test,
or write a file that another test reads or writes.

To run one test at a time:

```shell
./scripts/tests.sh --jobs 1
```

Press Ctrl-C to stop a run. It names the tests that were still running, which is
how to find a test that hangs.

## Language Server Tests

The tests in [`tests/lsp`](./lsp) send messages to `krb lsp`. Each message is
sent after a header that gives its length in bytes, so the `.in` file is not
written by hand. Write the messages in a `.jsonl` file, one per line, and run:

```shell
./scripts/new-lsp-test.sh tests/lsp/new_test.jsonl
```

This writes `new_test.jsonl.in`, and `new_test.jsonl.argv` if it is missing. The
`.jsonl` file is the test's `$file`. Run the script again after changing it.
Then [update the snapshots](#update-snapshots).

End the messages with a `shutdown` request and an `exit` notification, so the
exit code shows that the server stopped cleanly. A test that needs input the
script cannot make, such as a broken header, has its own `.in` and `.argv`
files and no `.jsonl`.

## Packaged Programs

`krb build` turns a program into an executable.
`./scripts/tests-packaged.sh` runs a small set of the tests again as built
programs and compares them with the same snapshots. The list is in the script.

```shell
./scripts/tests-packaged.sh
```

`./scripts/test-build.sh` tests `krb build` itself: its arguments, its errors,
and damaged programs.

## Update Snapshots

Run all tests and update any changed snapshot files. The files that changed are
listed.

```shell
./scripts/tests.sh --update
```
