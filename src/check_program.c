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
static bool checkFile(const FileSource *fileSource, const char *path,
                      SourceKind kind, ProjectError *error) {
  char *source = fileSourceRead(fileSource, path);

  if (source == NULL) {
    error->exitCode = EXIT_CODE_OS_ERR;
    snprintf(error->message, sizeof error->message,
             "Could not open file \"%s\".", path);
    return false;
  }

  CompiledUnit *unit =
      compileSource(source, kind, path, NULL, /*typecheck=*/true);
  free(source);

  error->exitCode = EXIT_CODE_COMPILER_ERR;
  error->message[0] = '\0';

  if (unit == NULL)
    return false;

  freeUnit(unit);
  return true;
}

bool checkProgram(const FileSource *fileSource, const char *root,
                  const char *path, SourceKind kind, bool withLibs,
                  ProjectError *error) {
  bool ok = false;

  typchkSessionBegin();

  CompiledUnit *stdlib =
      compileSource(KIRBY_STDLIB, SOURCE_STDLIB, STDLIB_SOURCE_NAME, NULL,
                    /*typecheck=*/true);

  if (stdlib == NULL) {
    error->exitCode = EXIT_CODE_COMPILER_ERR;
    snprintf(error->message, sizeof error->message,
             "Could not load the standard library.");
  } else {
    freeUnit(stdlib);

    ProjectLibs libs;

    if (projectLibsCompile(fileSource, root, path, withLibs, &libs, error)) {
      for (int i = 0; i < libs.count; i++)
        freeUnit(libs.units[i]);

      ok = checkFile(fileSource, path, kind, error);
      projectLibsFree(&libs);
    }
  }

  compilerSessionEnd();
  typchkSessionEnd();
  return ok;
}
