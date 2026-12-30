#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "ast.h"
#include "common.h"
#include "compile_source.h"
#include "compiled_unit.h"
#include "error_position.h"
#include "namespaces.h"
#include "parser.h"
#include "project_libs.h"
#include "source_error.h"

static void fail(ProjectError *error, int exitCode, const char *message) {
  error->exitCode = exitCode;
  snprintf(error->message, sizeof error->message, "%s", message);
}

// Fails with `format` filled in with the path of a library
static void failAt(ProjectError *error, int exitCode, const char *format,
                   const char *path) {
  error->exitCode = exitCode;
  snprintf(error->message, sizeof error->message, format, path);
}

// The length of a path without the slashes at its end, keeping a lone "/"
static size_t lengthWithoutTrailingSlashes(const char *path) {
  size_t length = strlen(path);

  while (length > 1 && path[length - 1] == '/')
    length--;

  return length;
}

/* True if both paths are written the same way, or name the same existing file
 * or folder. The text is compared first so a file that is not saved yet, or
 * does not exist, can still be found. */
static bool isSameFile(const char *a, const char *b) {
  size_t length = lengthWithoutTrailingSlashes(a);

  if (length == lengthWithoutTrailingSlashes(b) && strncmp(a, b, length) == 0)
    return true;

  struct stat first;
  struct stat second;

  return stat(a, &first) == 0 && stat(b, &second) == 0 &&
         first.st_dev == second.st_dev && first.st_ino == second.st_ino;
}

/* True if path is a .krb file directly inside folder. */
static bool isKirbyFileIn(const char *path, const char *folder) {
  size_t length = strlen(path);

  if (length < 4 || strcmp(path + length - 4, ".krb") != 0)
    return false;

  // The folder part of path, or "." when it has none
  const char *slash = strrchr(path, '/');
  const char *start = slash == NULL ? "." : path;
  size_t parentLength = slash == NULL ? 1 : (size_t)(slash - path) + 1;
  char *parent = malloc(parentLength + 1);

  if (parent == NULL) {
    fprintf(stderr, "Not enough memory to run \"%s\".\n", path);
    exit(EXIT_CODE_OS_ERR);
  }

  memcpy(parent, start, parentLength);
  parent[parentLength] = '\0';

  bool inFolder = isSameFile(parent, folder);
  free(parent);
  return inFolder;
}

/* True if path is the project's "bin" file or one of its examples. */
static bool isProjectProgram(const KirbyProject *project, const char *root,
                             const char *path) {
  char *bin = projectPath(root, project->bin != NULL ? project->bin
                                                     : PROJECT_DEFAULT_BIN);
  char *examples =
      projectPath(root, project->examples != NULL ? project->examples
                                                  : PROJECT_DEFAULT_EXAMPLES);

  bool isProgram = isSameFile(path, bin) || isKirbyFileIn(path, examples);

  free(bin);
  free(examples);
  return isProgram;
}

/* The position of `path` in the project's libraries, or `count`. */
static int libIndex(const ProjectLib *entries, int count, const char *root,
                    const char *path) {
  for (int i = 0; i < count; i++) {
    char *location = projectPath(root, entries[i].path);
    bool same = isSameFile(path, location);
    free(location);

    if (same)
      return i;
  }

  return count;
}

void projectLibsFree(ProjectLibs *libs) {
  namespacesEnd();

  projectFree(&libs->project);
  compiledUnitsFree(&libs->units);
  *libs = (ProjectLibs){0};
}

static void addPrefixes(const ProjectLib *entries, int count) {
  for (int i = 0; i < count; i++) {
    if (entries[i].prefix != NULL)
      namespacesAdd(entries[i].prefix);
  }
}

void projectPrefixesBegin(const FileSource *fileSource, const char *root,
                          ProjectPrefixes *prefixes) {
  ProjectError ignored = {0};

  *prefixes = (ProjectPrefixes){0};

  if (projectLoad(fileSource, root, &prefixes->project, &ignored) &&
      projectCheckLibs(&prefixes->project, &ignored))
    addPrefixes(prefixes->project.libs, prefixes->project.libCount);
}

void projectPrefixesEnd(ProjectPrefixes *prefixes) {
  namespacesEnd();
  projectFree(&prefixes->project);
}

/* Reads the libraries in `entries` and compiles them together. The one at
 * `libs->pathIndex` is read from `path`, and named by it. Returns false on a
 * problem, with the sources freed. */
static bool compileEntries(const FileSource *fileSource, SourceFileSet *files,
                           const char *root, const char *path,
                           const ProjectLib *entries, int count,
                           bool checkBroken, ProjectLibs *libs,
                           ProjectError *error, TypeInfo *info) {
  char **texts = calloc((size_t)count + 1, sizeof(char *));
  Source *sources = calloc((size_t)count + 1, sizeof(Source));
  bool ok = true;

  if (texts == NULL || sources == NULL) {
    fprintf(stderr, "Not enough memory to load the project's libraries.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  int found = 0;
  int pathIndex = libs->pathIndex;

  for (int i = 0; ok && i < count; i++) {
    bool isPath = i == pathIndex;
    char *location = projectPath(root, entries[i].path);
    char *text = fileSourceRead(fileSource, isPath ? path : location);
    free(location);

    if (text == NULL) {
      // The file at `path` can be checked without the ones that are missing
      if (pathIndex >= 0 && !isPath)
        continue;

      failAt(error, EXIT_CODE_OS_ERR,
             "Could not open \"%s\", listed in \"libs\".", entries[i].path);
      ok = false;
      break;
    }

    if (isPath)
      libs->pathIndex = found;

    texts[found] = text;
    sources[found++] = (Source){.text = text,
                                .name = isPath ? path : entries[i].path,
                                .prefix = entries[i].prefix,
                                .kind = SOURCE_LIBRARY_FILE};
  }

  if (ok) {
    libs->firstFileId = files->count;
    ok = compileSources(sources, found, files, /*typecheck=*/true, info,
                        checkBroken, &libs->units);

    if (!ok)
      fail(error, EXIT_CODE_COMPILER_ERR, "Could not load the project's libs.");
  }

  for (int i = 0; i < found; i++)
    free(texts[i]);

  free(texts);
  free(sources);
  return ok;
}

bool projectLibsCompile(const FileSource *fileSource, SourceFileSet *files,
                        const char *root, const char *path, bool forced,
                        ProjectLibs *libs, ProjectError *error) {
  return projectLibsCompileWithInfo(fileSource, files, root, path, forced,
                                    /*pathMayBeLib=*/false,
                                    /*checkBroken=*/false, libs, error, NULL);
}

bool projectLibsCompileWithInfo(const FileSource *fileSource,
                                SourceFileSet *files, const char *root,
                                const char *path, bool forced,
                                bool pathMayBeLib, bool checkBroken,
                                ProjectLibs *libs, ProjectError *error,
                                TypeInfo *info) {
  *libs = (ProjectLibs){.pathIndex = -1};

  char *projectFile = projectPath(root, "kirby.project.toml");
  bool hasProject = fileSourceExists(fileSource, projectFile);
  free(projectFile);

  if (!hasProject) {
    if (forced) {
      fail(error, EXIT_CODE_OS_ERR,
           "Could not open \"kirby.project.toml\". -p loads the libs of a "
           "project, and there is none at or above the file or the current "
           "folder.");
      return false;
    }

    return true;
  }

  KirbyProject project;

  if (!projectLoad(fileSource, root, &project, error))
    return false;

  bool isProgram = isProjectProgram(&project, root, path);
  ProjectLib defaultLib = {.path = PROJECT_DEFAULT_LIB};
  ProjectLib *entries = project.libs;
  int count = project.libCount;

  if (entries == NULL) {
    char *location = projectPath(root, defaultLib.path);

    if (fileSourceExists(fileSource, location)) {
      entries = &defaultLib;
      count = 1;
    }

    free(location);
  }

  int index =
      pathMayBeLib && !isProgram ? libIndex(entries, count, root, path) : count;
  bool isLib = index < count;

  if (!forced && !isProgram && !isLib) {
    projectFree(&project);
    return true;
  }

  if (!projectCheckLibs(&project, error)) {
    projectFree(&project);
    return false;
  }

  // All of them first, so any file can name any prefix
  addPrefixes(entries, count);

  libs->project = project;
  libs->pathIndex = isLib ? index : -1;

  if (!compileEntries(fileSource, files, root, path, entries, count,
                      isLib && checkBroken, libs, error, info)) {
    // The errors of the file itself are the answer about it
    if (isLib && error->exitCode == EXIT_CODE_COMPILER_ERR)
      return true;

    projectLibsFree(libs);
    return false;
  }

  return true;
}
