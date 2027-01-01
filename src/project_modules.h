#ifndef kirby_project_modules_h
#define kirby_project_modules_h

#include <stdbool.h>

#include "compiled_unit.h"
#include "project.h"
#include "source_file_set.h"
#include "type_info.h"

// The compiled modules of a project: the files in its src folder
typedef struct {
  CompiledUnits units;
  // The id of the first file. The others follow it in order
  int firstFileId;
  // The position of the file at `path` when it is itself a module, or -1
  int pathIndex;
  // One of them has an error, so there are no units
  bool hasErrors;
} ProjectModules;

/**
 * Compiles every file in the project's src folder, after the standard library,
 * when a `use` line of the file at `path` names the project. Otherwise there is
 * nothing to compile.
 *
 * The project is the one in `root`, or in the current folder when it is NULL,
 * and files are read through `fileSource`. Each file is added to `files`. Their
 * errors go to stderr, or to the source error sink. What the checker finds in
 * them is recorded in `info`, which the caller owns. NULL records nothing.
 *
 * With `pathMayBeModule`, `path` can also be one of the modules, and
 * `modules->pathIndex` then says which. The result is then true even when they
 * have errors, and `modules->units` is empty. With `checkBroken`, they are type
 * checked even when one does not parse, and with `info` as well, the result is
 * true for any file.
 *
 * Returns false and fills `error` on any problem, with everything already
 * freed. The message is empty when the errors were reported. Otherwise the
 * caller calls projectModulesFree() after compiling the program.
 */
bool projectModulesCompileWithInfo(const FileSource *fileSource,
                                   SourceFileSet *files, const char *root,
                                   const char *path, bool pathMayBeModule,
                                   bool checkBroken, ProjectModules *modules,
                                   ProjectError *error, TypeInfo *info);

void projectModulesFree(ProjectModules *modules);

#endif
