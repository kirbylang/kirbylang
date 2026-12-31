#ifndef kirby_lsp_check_stdlib_h
#define kirby_lsp_check_stdlib_h

#include <stdbool.h>

#include "check_program.h"

/**
 * True if the file at `path` is the source of the standard library: it is
 * `stdlib/stdlib.krb` of the project in `root`, or it has the same text as the
 * library built into `krb`, as the copy in the cache folder does.
 */
bool lspIsStdlibFile(const FileSource *fileSource, const char *root,
                     const char *path);

/**
 * Checks the standard library at `path` in place of the built-in one, so it may
 * use what a program can't, such as `native`. Errors go to the source error
 * sink. `info` and `reader` are as in checkProgramWithInfo(), or NULL.
 */
void lspCheckStdlibFile(const FileSource *fileSource, const char *path,
                        TypeInfo *info, CheckedInfoReader reader,
                        void *context);

#endif
