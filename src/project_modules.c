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
#include "modules.h"
#include "parser.h"
#include "project_files.h"
#include "project_modules.h"
#include "source_error.h"

// Fails with `format` filled in with the path of a file
static void failAt(ProjectError *error, int exitCode, const char *format,
                   const char *path) {
  error->exitCode = exitCode;
  snprintf(error->message, sizeof error->message, format, path);
}

/* True if both paths are written the same way, or name the same existing file.
 * The text is compared first so a file that is not saved yet, or does not
 * exist, can still be found. */
static bool isSameFile(const char *a, const char *b) {
  if (strcmp(a, b) == 0)
    return true;

  struct stat first;
  struct stat second;

  return stat(a, &first) == 0 && stat(b, &second) == 0 &&
         first.st_dev == second.st_dev && first.st_ino == second.st_ino;
}

/* The position of the file at `path` among the project's files, or -1. */
static int fileIndex(const ProjectFiles *files, const char *root,
                     const char *path) {
  for (int i = 0; i < files->count; i++) {
    char *location = projectPath(root, files->items[i].path);
    bool same = isSameFile(path, location);
    free(location);

    if (same)
      return i;
  }

  return -1;
}

/* Compiles every file of the project's src together. Returns false on a problem
 * other than an error in one of them. */
static bool compileFiles(const FileSource *fileSource, SourceFileSet *files,
                         const char *root, const char *path,
                         const ProjectFiles *found, bool checkBroken,
                         ProjectModules *modules, ProjectError *error,
                         TypeInfo *info) {
  char **texts = calloc((size_t)found->count + 1, sizeof(char *));
  Source *sources = calloc((size_t)found->count + 1, sizeof(Source));
  bool ok = true;

  if (texts == NULL || sources == NULL) {
    fprintf(stderr, "Not enough memory to load the project.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; ok && i < found->count; i++) {
    const ProjectFile *file = &found->items[i];
    const char *name = i == modules->pathIndex ? path : file->path;
    char *location = projectPath(root, file->path);

    texts[i] =
        fileSourceRead(fileSource, i == modules->pathIndex ? path : location);
    free(location);
    ok = texts[i] != NULL;

    if (!ok)
      failAt(error, EXIT_CODE_OS_ERR, "Could not open \"%s\".", file->path);

    sources[i] = (Source){.text = texts[i],
                          .name = name,
                          .module = file->module,
                          .kind = SOURCE_LIBRARY_FILE};
  }

  if (ok) {
    modules->firstFileId = files->count;

    // Each error says which file it is in
    if (!compileSources(sources, found->count, files, /*typecheck=*/true, info,
                        checkBroken, &modules->units)) {
      error->exitCode = EXIT_CODE_COMPILER_ERR;
      error->message[0] = '\0';
      modules->hasErrors = true;
    }
  }

  for (int i = 0; i < found->count; i++)
    free(texts[i]);

  free(texts);
  free(sources);
  return ok;
}

void projectModulesFree(ProjectModules *modules) {
  compiledUnitsFree(&modules->units);
  *modules = (ProjectModules){0};
}

bool projectModulesCompileWithInfo(const FileSource *fileSource,
                                   SourceFileSet *files, const char *root,
                                   const char *path, bool pathMayBeModule,
                                   bool checkBroken, ProjectModules *modules,
                                   ProjectError *error, TypeInfo *info) {
  *modules = (ProjectModules){.pathIndex = -1};

  char *projectFile = projectPath(root, "kirby.project.toml");
  bool hasProject = fileSourceExists(fileSource, projectFile);
  KirbyProject project = {0};

  free(projectFile);

  if (hasProject && !projectLoad(fileSource, root, &project, error))
    return false;

  modulesSetProject(hasProject, project.name);

  char *source = fileSourceRead(fileSource, path);
  bool usesModules = source != NULL && sourceUsesProject(source);
  bool mayBeModule = pathMayBeModule && project.name != NULL;

  free(source);

  // Without a project, the `use` line is an error of the file
  if (!hasProject || (!usesModules && !mayBeModule)) {
    projectFree(&project);
    return true;
  }

  if (!projectCheckName(&project, error)) {
    projectFree(&project);
    return !usesModules;
  }

  ProjectFiles found;
  bool ok = projectFilesFind(fileSource, root, project.name, &found, error);

  if (ok && mayBeModule)
    modules->pathIndex = fileIndex(&found, root, path);

  bool isModule = modules->pathIndex >= 0;

  if (ok && (usesModules || isModule)) {
    ok = compileFiles(fileSource, files, root, path, &found, checkBroken,
                      modules, error, info);

    // A tool can still ask what is known about a file that uses them
    if (modules->hasErrors && !isModule && !(checkBroken && info != NULL))
      ok = false;
  }

  projectFilesFree(&found);
  projectFree(&project);
  return ok;
}
