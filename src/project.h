#ifndef kirby_project_h
#define kirby_project_h

#include <stdbool.h>

#include "file_source.h"

typedef struct {
  char *path;
  char *prefix; // NULL when the file's names are global
} ProjectLib;

typedef struct {
  char *bin;
  char *examples;
  ProjectLib *libs; // NULL when "libs" isn't set
  int libCount;
  bool libsInvalid; // "libs" is set, but an entry isn't a path or a pair
  char *badPrefix;  // a prefix in "libs" that isn't a name
} KirbyProject;

// Why a project could not be used. `krb` prints the message and exits with the
// code.
typedef struct {
  int exitCode;
  char message[512];
} ProjectError;

/**
 * Reads kirby.project.toml in `root`, or in the current directory when `root`
 * is NULL. A folder with no such file gives an empty project. Returns false
 * and fills `error` if the file isn't valid TOML. Free the project with
 * projectFree().
 */
bool projectLoad(const FileSource *fileSource, const char *root,
                 KirbyProject *project, ProjectError *error);

// Returns false and fills `error` if "libs" holds something that isn't a lib
bool projectCheckLibs(const KirbyProject *project, ProjectError *error);

void projectFree(KirbyProject *project);

/**
 * `path` inside `root`. An absolute `path`, or a NULL `root`, gives `path`
 * itself. The caller frees the result.
 */
char *projectPath(const char *root, const char *path);

#endif
