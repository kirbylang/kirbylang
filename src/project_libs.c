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

/* Records what a library declares. False when it can't be parsed. */
static bool expectLib(const char *source, const char *path,
                      const char *prefix) {
  int count = 0;
  bool hadError = false;
  Span end = {0};
  errorSetSourceName(path);
  // The tree is only read for declarations, so its file id is never read
  AstNode **ast = parse(source, 0, &count, &hadError, &end);

  if (!hadError)
    namespacesExpect(ast, count, prefix);

  astFreeAll();
  free(ast);
  return !hadError;
}

static void freeUnits(CompiledUnit **units, int count) {
  for (int i = 0; i < count; i++) {
    freeCompiledUnit(units[i]);
    free(units[i]);
  }
}

void projectLibsFree(ProjectLibs *libs) {
  namespacesEnd();

  projectFree(&libs->project);
  free(libs->units);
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

/* Reads the libraries in `entries` and compiles the first `loadCount`. The
 * rest only say which names they declare, so one that can't be parsed is
 * skipped. Returns false on a problem, with the units and sources freed. */
static bool compileEntries(const FileSource *fileSource, SourceFileSet *files,
                           const char *root, const ProjectLib *entries,
                           int count, int loadCount, ProjectLibs *libs,
                           ProjectError *error, TypeInfo *info) {
  char **sources = calloc((size_t)count + 1, sizeof(char *));
  bool ok = sources != NULL;

  if (!ok) {
    fprintf(stderr, "Not enough memory to load the project's libraries.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; ok && i < count; i++) {
    char *location = projectPath(root, entries[i].path);
    sources[i] = fileSourceRead(fileSource, location);
    free(location);

    if (i >= loadCount) {
      if (sources[i] != NULL) {
        sourceErrorSetMuted(true);
        expectLib(sources[i], entries[i].path, entries[i].prefix);
        sourceErrorSetMuted(false);
      }
    } else if (sources[i] == NULL) {
      failAt(error, EXIT_CODE_OS_ERR,
             "Could not open \"%s\", listed in \"libs\".", entries[i].path);
      ok = false;
    } else if ((entries[i].prefix != NULL || count > 1) &&
               !expectLib(sources[i], entries[i].path, entries[i].prefix)) {
      // A lone library without a prefix has no later file to check against
      failAt(error, EXIT_CODE_COMPILER_ERR, "Could not load \"%s\".",
             entries[i].path);
      ok = false;
    }
  }

  libs->units = malloc(sizeof(CompiledUnit *) * (size_t)(count + 1));

  if (libs->units == NULL) {
    fprintf(stderr, "Not enough memory to load the project's libraries.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; ok && i < loadCount; i++) {
    CompiledUnit *unit = compileSourceWithInfo(
        sources[i], files, SOURCE_LIBRARY_FILE, entries[i].path,
        entries[i].prefix, /*typecheck=*/true, info, /*checkBroken=*/false);

    if (unit == NULL) {
      failAt(error, EXIT_CODE_COMPILER_ERR, "Could not load \"%s\".",
             entries[i].path);
      ok = false;
    } else {
      libs->units[libs->count++] = unit;
    }
  }

  for (int i = 0; i < count; i++)
    free(sources[i]);

  free(sources);

  if (!ok) {
    freeUnits(libs->units, libs->count);
    libs->count = 0;
  }

  return ok;
}

bool projectLibsCompile(const FileSource *fileSource, SourceFileSet *files,
                        const char *root, const char *path, bool forced,
                        ProjectLibs *libs, ProjectError *error) {
  return projectLibsCompileWithInfo(fileSource, files, root, path, forced,
                                    /*pathMayBeLib=*/false, libs, error, NULL);
}

bool projectLibsCompileWithInfo(const FileSource *fileSource,
                                SourceFileSet *files, const char *root,
                                const char *path, bool forced,
                                bool pathMayBeLib, ProjectLibs *libs,
                                ProjectError *error, TypeInfo *info) {
  *libs = (ProjectLibs){0};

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

  int loadCount = count;

  if (pathMayBeLib && !isProgram)
    loadCount = libIndex(entries, count, root, path);

  bool isLib = loadCount < count;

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

  if (isLib)
    libs->pathPrefix = entries[loadCount].prefix;

  if (!compileEntries(fileSource, files, root, entries, count, loadCount, libs,
                      error, info)) {
    projectLibsFree(libs);
    return false;
  }

  return true;
}
