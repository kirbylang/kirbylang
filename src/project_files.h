#ifndef kirby_project_files_h
#define kirby_project_files_h

#include <stdbool.h>

#include "file_source.h"
#include "project.h"

// A file in the src folder of a project
typedef struct {
  char *path;   // from the project's folder, such as `src/cart/discount.krb`
  char *module; // `shop::cart::discount`
} ProjectFile;

typedef struct {
  ProjectFile *items;
  int count;
  int capacity;
} ProjectFiles;

/**
 * Finds every .krb file under the src folder of the project in `root`, sorted
 * by path, and names its module. `name` is the project's name. A name that
 * starts with a `.` is left out, as editors use those for files of their own.
 * Returns false and fills `error` when a file or folder can't be a module's
 * name. Free the files with projectFilesFree() either way.
 */
bool projectFilesFind(const FileSource *fileSource, const char *root,
                      const char *name, ProjectFiles *files,
                      ProjectError *error);

void projectFilesFree(ProjectFiles *files);

// Whether a `use` line in `source` starts with something other than `std`,
// `self` and `super`, so that it needs a project
bool sourceUsesProject(const char *source);

#endif
