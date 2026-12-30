#ifndef kirby_project_libs_h
#define kirby_project_libs_h

#include <stdbool.h>

#include "compiled_unit.h"
#include "project.h"
#include "source_file_set.h"
#include "type_info.h"

// The compiled libraries of a project
typedef struct {
  CompiledUnits units;
  KirbyProject project; // the registered prefixes point into it
  // The id of the first library. The others follow it in order
  int firstFileId;
  // The position of the file at `path` when it is itself a library, or -1
  int pathIndex;
  // One of them has an error, so there are no units
  bool hasErrors;
} ProjectLibs;

/**
 * When a `use` line of the program at `path` names the project, compiles every
 * file in the project's src folder, and no libraries.
 *
 * Otherwise compiles the libraries for the program at `path`, after the
 * standard library, and registers their prefixes for the program. They are the
 * files in "libs", or src/lib.krb if there is one when "libs" isn't set. Files
 * are found from `root`, or the current directory when it is NULL, and read
 * through `fileSource`. Each library is added to `files`. Errors in a library
 * go to stderr, or to the source error sink.
 *
 * Only the project's "bin" file and its examples get the libraries, unless
 * `forced` is true, which also makes a missing kirby.project.toml an error.
 *
 * Returns false and fills `error` on any problem, with everything already
 * freed. Otherwise the caller calls projectLibsFree() after compiling the
 * program.
 */
bool projectLibsCompile(const FileSource *fileSource, SourceFileSet *files,
                        const char *root, const char *path, bool forced,
                        ProjectLibs *libs, ProjectError *error);

/**
 * Like projectLibsCompile(), and also records what the checker finds in each
 * library in `info`, which the caller owns. NULL records nothing.
 *
 * With `pathMayBeLib`, `path` can be one of the project's libraries, and
 * `libs->pathIndex` then says which. The result is true even when the libraries
 * have errors, and `libs->units` is then empty. With `checkBroken`, such
 * libraries are type checked even when one does not parse.
 */
bool projectLibsCompileWithInfo(const FileSource *fileSource,
                                SourceFileSet *files, const char *root,
                                const char *path, bool forced,
                                bool pathMayBeLib, bool checkBroken,
                                ProjectLibs *libs, ProjectError *error,
                                TypeInfo *info);

/**
 * Frees the units and the project, and forgets the registered prefixes.
 */
void projectLibsFree(ProjectLibs *libs);

#endif
