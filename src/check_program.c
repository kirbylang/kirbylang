#include <stdio.h>
#include <stdlib.h>

#include "ast.h"
#include "check_program.h"
#include "common.h"
#include "compiled_unit.h"
#include "compiler.h"
#include "error_position.h"
#include "parser.h"
#include "project_modules.h"
#include "stdlib_source.h"
#include "typecheck.h"

static void freeUnit(CompiledUnit *unit) {
  freeCompiledUnit(unit);
  free(unit);
}

/* Compiles the program after the modules it uses. */
static bool checkFile(const FileSource *fileSource, SourceFileSet *files,
                      const char *path, SourceKind kind, ProjectError *error,
                      bool checkBroken, TypeInfo *info,
                      CheckedInfoReader reader, void *context) {
  char *source = fileSourceRead(fileSource, path);

  if (source == NULL) {
    error->exitCode = EXIT_CODE_OS_ERR;
    snprintf(error->message, sizeof error->message,
             "Could not open file \"%s\".", path);
    return false;
  }

  int fileId = files->count;
  CompiledUnit *unit = compileSourceWithInfo(
      source, files, kind, path, /*typecheck=*/true, info, checkBroken);
  free(source);

  if (reader != NULL && info != NULL)
    reader(info, fileId, files, context);

  error->exitCode = EXIT_CODE_COMPILER_ERR;
  error->message[0] = '\0';

  if (unit == NULL)
    return false;

  freeUnit(unit);
  return true;
}

/* Reports the parse errors of a file whose modules did not load. Without them,
 * their names would look undefined. */
static void parseOnly(const FileSource *fileSource, SourceFileSet *files,
                      const char *path) {
  char *source = fileSourceRead(fileSource, path);

  if (source == NULL)
    return;

  int count = 0;
  bool hadError = false;
  Span end = {0};

  errorSetSourceName(path);
  errorSetFiles(files);
  free(parse(source, fileSetAdd(files, path), &count, &hadError, &end));
  astFreeAll();
  errorSetFiles(NULL);
  free(source);
}

bool checkProgramWithInfo(const FileSource *fileSource, const char *root,
                          const char *path, SourceKind kind,
                          ProjectError *error, bool checkBroken, TypeInfo *info,
                          CheckedInfoReader reader, void *context) {
  bool ok = false;

  typchkSessionBegin();

  SourceFileSet files;
  fileSetInit(&files);

  CompiledUnit *stdlib = compileSourceWithInfo(
      KIRBY_STDLIB, &files, SOURCE_STDLIB, STDLIB_SOURCE_NAME,
      /*typecheck=*/true, info, /*checkBroken=*/false);

  if (stdlib == NULL) {
    error->exitCode = EXIT_CODE_COMPILER_ERR;
    snprintf(error->message, sizeof error->message,
             "Could not load the standard library.");
  } else {
    freeUnit(stdlib);

    ProjectModules modules;

    if (projectModulesCompileWithInfo(fileSource, &files, root, path,
                                      kind == SOURCE_LIBRARY_FILE, checkBroken,
                                      &modules, error, info)) {
      if (modules.pathIndex < 0) {
        ok = checkFile(fileSource, &files, path, kind, error, checkBroken, info,
                       reader, context) &&
             !modules.hasErrors;
      } else {
        ok = !modules.hasErrors;
        error->exitCode = EXIT_CODE_COMPILER_ERR;
        error->message[0] = '\0';

        if (reader != NULL && info != NULL)
          reader(info, modules.firstFileId + modules.pathIndex, &files,
                 context);
      }

      projectModulesFree(&modules);
    } else if (checkBroken) {
      parseOnly(fileSource, &files, path);
    }
  }

  fileSetFree(&files);
  compilerSessionEnd();
  typchkSessionEnd();
  return ok;
}

bool checkProgram(const FileSource *fileSource, const char *root,
                  const char *path, SourceKind kind, ProjectError *error) {
  return checkProgramWithInfo(fileSource, root, path, kind, error,
                              /*checkBroken=*/false, NULL, NULL, NULL);
}
