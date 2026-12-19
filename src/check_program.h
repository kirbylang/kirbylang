#ifndef kirby_check_program_h
#define kirby_check_program_h

#include <stdbool.h>

#include "compile_source.h"
#include "project.h"

/**
 * Checks the file at `path` the way `krb compile` does: compiles the standard
 * library, then the project's libraries, then the file, and throws the
 * results away. Nothing runs. It returns false if there is any error. It never
 * exits and keeps nothing between calls, so it can be called again and again.
 *
 * Errors in the source go to stderr, or to the source error sink. `error` says
 * the exit code `krb` should use, and has a message when something else went
 * wrong: a missing file, a bad project file, or a library that does not load.
 * The message is empty when the errors were all in the source.
 *
 * Files are read through `fileSource`. Libraries are found from `root`, or the
 * current directory when it is NULL. `path` is used as given. The project's
 * libraries are used when `path` is the project's "bin" file or one of its
 * examples, or always when `withLibs` is true.
 */
bool checkProgram(const FileSource *fileSource, const char *root,
                  const char *path, SourceKind kind, bool withLibs,
                  ProjectError *error);

#endif
