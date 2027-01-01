#ifndef kirby_check_program_h
#define kirby_check_program_h

#include <stdbool.h>

#include "compile_source.h"
#include "project.h"
#include "type_info.h"

/**
 * Checks the file at `path` the way `krb compile` does: compiles the standard
 * library, then the modules the file uses, then the file, and throws the
 * results away. Nothing runs. It returns false if there is any error. It never
 * exits and keeps nothing between calls, so it can be called again and again.
 *
 * Errors in the source go to stderr, or to the source error sink. `error` says
 * the exit code `krb` should use, and has a message when something else went
 * wrong: a missing file, a bad project file, or a module's name that can't be
 * one. The message is empty when the errors were all in the source.
 *
 * Files are read through `fileSource`. The project is the one in `root`, or
 * in the current folder when it is NULL. `path` is used as given. A
 * SOURCE_LIBRARY_FILE that is one of the project's modules is checked together
 * with the others.
 */
bool checkProgram(const FileSource *fileSource, const char *root,
                  const char *path, SourceKind kind, ProjectError *error);

/**
 * Called after the file is compiled, while the checker's session is still
 * open, so the `Type` pointers in `info` are valid. `fileId` is the id of the
 * checked file in the spans. `files` names every file of the run, the standard
 * library and the project's modules as well, so any span's `fileId` can be
 * looked up in it. The `Type` pointers and `files` are not valid after it
 * returns.
 */
typedef void (*CheckedInfoReader)(const TypeInfo *info, int fileId,
                                  const SourceFileSet *files, void *context);

/**
 * Checks as checkProgram() does, and records what the checker finds about the
 * file in `info`, which the caller initialized and frees. `reader` is called
 * once with it if the file could be read, whether or not it has errors. Without
 * an `info` or a `reader`, nothing is read. With `checkBroken`, the file is
 * type checked even when it does not parse.
 */
bool checkProgramWithInfo(const FileSource *fileSource, const char *root,
                          const char *path, SourceKind kind,
                          ProjectError *error, bool checkBroken, TypeInfo *info,
                          CheckedInfoReader reader, void *context);

#endif
