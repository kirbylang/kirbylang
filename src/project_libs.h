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
  // The prefix to compile the file with when it is itself a library, or NULL
  const char *pathPrefix;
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
 *
 * With `pathMayBeLib`, a `path` that is one of the project's libraries gets the
 * libraries listed before it, and `libs->pathPrefix` is set to its prefix. The
 * ones listed after it are only read for the names they declare.
 */
bool projectLibsCompileWithInfo(const FileSource *fileSource,
                                SourceFileSet *files, const char *root,
                                const char *path, bool forced,
                                bool pathMayBeLib, ProjectLibs *libs,
                                ProjectError *error, TypeInfo *info);

/**
 * Frees the list and the project, and forgets the registered prefixes. The
 * units are not freed.
 */
void projectLibsFree(ProjectLibs *libs);

// The registered prefixes of a project whose libraries are not compiled
typedef struct {
  KirbyProject project; // the registered prefixes point into it
} ProjectPrefixes;

/**
 * Registers the prefixes of the project in `root`, or in the current directory
 * when it is NULL, so that a file which names them can be parsed. Reads only
 * the project file. Registers none when there is no project or its file has a
 * mistake. Call projectPrefixesEnd() after parsing.
 */
void projectPrefixesBegin(const FileSource *fileSource, const char *root,
                          ProjectPrefixes *prefixes);

// Forgets the registered prefixes
void projectPrefixesEnd(ProjectPrefixes *prefixes);

#endif
