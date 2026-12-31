#include <stdio.h>
#include <stdlib.h>

#include "check_program.h"
#include "common.h"
#include "compiled_unit.h"
#include "compiler.h"
#include "project_libs.h"
#include "stdlib_source.h"
#include "typecheck.h"

static void freeUnit(CompiledUnit *unit) {
  freeCompiledUnit(unit);
  free(unit);
}

/* Compiles the program after the libraries are in place. */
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
  CompiledUnit *unit =
      compileSourceWithInfo(source, files, kind, path, /*prefix=*/NULL,
                            /*typecheck=*/true, info, checkBroken);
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

bool checkProgramWithInfo(const FileSource *fileSource, const char *root,
                          const char *path, SourceKind kind, bool withLibs,
                          ProjectError *error, bool checkBroken, TypeInfo *info,
                          CheckedInfoReader reader, void *context) {
  bool ok = false;

  typchkSessionBegin();

  SourceFileSet files;
  fileSetInit(&files);

  CompiledUnit *stdlib = compileSourceWithInfo(
      KIRBY_STDLIB, &files, SOURCE_STDLIB, STDLIB_SOURCE_NAME, NULL,
      /*typecheck=*/true, info, /*checkBroken=*/false);

  if (stdlib == NULL) {
    error->exitCode = EXIT_CODE_COMPILER_ERR;
    snprintf(error->message, sizeof error->message,
             "Could not load the standard library.");
  } else {
    freeUnit(stdlib);

    ProjectLibs libs;

    if (projectLibsCompileWithInfo(fileSource, &files, root, path, withLibs,
                                   kind == SOURCE_LIBRARY_FILE, checkBroken,
                                   &libs, error, info)) {
      if (libs.pathIndex < 0) {
        ok = checkFile(fileSource, &files, path, kind, error, checkBroken, info,
                       reader, context) &&
             !libs.hasErrors;
      } else {
        ok = !libs.hasErrors;
        error->exitCode = EXIT_CODE_COMPILER_ERR;
        error->message[0] = '\0';

        if (reader != NULL && info != NULL)
          reader(info, libs.firstFileId + libs.pathIndex, &files, context);
      }

      projectLibsFree(&libs);
    }
  }

  fileSetFree(&files);
  compilerSessionEnd();
  typchkSessionEnd();
  return ok;
}

bool checkProgram(const FileSource *fileSource, const char *root,
                  const char *path, SourceKind kind, bool withLibs,
                  ProjectError *error) {
  return checkProgramWithInfo(fileSource, root, path, kind, withLibs, error,
                              /*checkBroken=*/false, NULL, NULL, NULL);
}
