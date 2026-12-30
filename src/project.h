#ifndef kirby_project_h
#define kirby_project_h

#include <stdbool.h>

#include "file_source.h"

// Where things are in a project that doesn't say
#define PROJECT_DEFAULT_BIN "bin/main.krb"
#define PROJECT_DEFAULT_EXAMPLES "examples"
#define PROJECT_DEFAULT_LIB "src/lib.krb"

typedef struct {
  char *path;
  char *prefix; // NULL when the file's names are global
} ProjectLib;

typedef struct {
  char *name; // the first part of the project's module names, or NULL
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

// Returns false and fills `error` if the project has no "name", or one that
// can't start a module's name
bool projectCheckName(const KirbyProject *project, ProjectError *error);

/**
 * The name for a project in the folder at `path`, which the caller frees: the
 * folder's own name, with `_` in place of what a name can't hold. NULL when
 * that does not give a name.
 */
char *projectNameForFolder(const char *path);

// projectNameForFolder() for the current folder
char *projectNameForCurrentFolder(void);

// Returns false and fills `error` if "libs" holds something that isn't a lib
bool projectCheckLibs(const KirbyProject *project, ProjectError *error);

void projectFree(KirbyProject *project);

/**
 * The nearest folder at or above the file at `path` that holds a
 * kirby.project.toml, which the caller frees. NULL when there is none, or when
 * `path` is not absolute. The file is looked for through `fileSource`.
 */
char *projectFindRoot(const FileSource *fileSource, const char *path);

/**
 * The project folder `krb` should use: the nearest one at or above the folder
 * of the file at `path`, else the nearest at or above the current folder.
 * `path` can be NULL. The caller frees the result. It is NULL when the current
 * folder is the project folder or there is none, and written as "..", "../..",
 * and so on when the current folder is inside it.
 */
char *projectRootForCommand(const FileSource *fileSource, const char *path);

/**
 * `path` inside `root`. An absolute `path`, or a NULL `root`, gives `path`
 * itself. The caller frees the result.
 */
char *projectPath(const char *root, const char *path);

#endif
