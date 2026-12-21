#ifndef kirby_project_libs_h
#define kirby_project_libs_h

#include <stdbool.h>

#include "compiled_unit.h"
#include "project.h"
#include "source_file_set.h"
#include "type_info.h"

// The compiled libraries of a project, in the order they load
typedef struct {
  CompiledUnit **units;
  int count;
  KirbyProject project; // the registered prefixes point into it
} ProjectLibs;

/**
 * Compiles the libraries for the program at `path`, after the standard
 * library, and registers their prefixes for the program. They are the files in
 * "libs", or src/lib.krb if there is one when "libs" isn't set. Files are
 * found from `root`, or the current directory when it is NULL, and read
 * through `fileSource`. Each library is added to `files`. Errors in a library
 * go to stderr, or to the source error sink.
 *
 * Only the project's "bin" file and its examples get the libraries, unless
 * `forced` is true, which also makes a missing kirby.project.toml an error.
 *
 * Returns false and fills `error` on any problem, with everything already
 * freed. Otherwise the caller calls projectLibsFree() after compiling the
 * program, and owns the units.
 */
bool projectLibsCompile(const FileSource *fileSource, SourceFileSet *files,
                        const char *root, const char *path, bool forced,
                        ProjectLibs *libs, ProjectError *error);

/**
 * Like projectLibsCompile(), and also records what the checker finds in each
 * library in `info`, which the caller owns. NULL records nothing.
 */
bool projectLibsCompileWithInfo(const FileSource *fileSource,
                                SourceFileSet *files, const char *root,
                                const char *path, bool forced,
                                ProjectLibs *libs, ProjectError *error,
                                TypeInfo *info);

/**
 * Frees the list and the project, and forgets the registered prefixes. The
 * units are not freed.
 */
void projectLibsFree(ProjectLibs *libs);

#endif
