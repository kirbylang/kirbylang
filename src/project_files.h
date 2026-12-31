#ifndef kirby_project_files_h
#define kirby_project_files_h

#include <stdbool.h>

#include "file_source.h"
#include "project.h"

// A .krb file of a project
typedef struct {
  char *path;   // from the project's folder, such as `src/cart/discount.krb`
  char *module; // `shop::cart::discount`, or NULL for a file that is not in src
} ProjectFile;

typedef struct {
  ProjectFile *items;
  int count;
  int capacity;
} ProjectFiles;

/**
 * Finds every .krb file in `folder` of the project in `root`, and in the
 * folders inside it, sorted by path. A folder with a project of its own is left
 * out. So is a name that starts with a `.`, as editors use those for files of
 * their own. Free the files with projectFilesFree().
 */
void projectFilesIn(const FileSource *fileSource, const char *root,
                    const char *folder, ProjectFiles *files);

/**
 * Finds the files in src as projectFilesIn() does, and names the module of
 * each. `name` is the project's name. Returns false and fills `error` when a
 * file or folder can't be a module's name. Free the files either way.
 */
bool projectFilesFind(const FileSource *fileSource, const char *root,
                      const char *name, ProjectFiles *files,
                      ProjectError *error);

void projectFilesFree(ProjectFiles *files);

// Whether a `use` line in `source` starts with something other than `std`,
// `self` and `super`, so that it needs a project
bool sourceUsesProject(const char *source);

#endif
