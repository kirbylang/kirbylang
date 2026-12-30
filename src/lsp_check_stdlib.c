#include <stdlib.h>
#include <string.h>

#include "compiled_unit.h"
#include "compiler.h"
#include "lsp_check_stdlib.h"
#include "project.h"
#include "stdlib_source.h"
#include "typecheck.h"

static bool isSamePath(const char *left, const char *right) {
  char *tidyLeft = filePathTidied(left);
  char *tidyRight = filePathTidied(right);
  bool same = strcmp(tidyLeft, tidyRight) == 0;

  free(tidyLeft);
  free(tidyRight);
  return same;
}

bool lspIsStdlibFile(const FileSource *fileSource, const char *root,
                     const char *path) {
  char *inProject = projectPath(root, STDLIB_SOURCE_NAME);
  bool isStdlib = isSamePath(path, inProject);
  free(inProject);

  if (isStdlib)
    return true;

  char *text = fileSourceRead(fileSource, path);
  isStdlib = text != NULL && strcmp(text, KIRBY_STDLIB) == 0;
  free(text);
  return isStdlib;
}

void lspCheckStdlibFile(const FileSource *fileSource, const char *path,
                        TypeInfo *info, CheckedInfoReader reader,
                        void *context) {
  char *source = fileSourceRead(fileSource, path);

  if (source == NULL)
    return;

  Source stdlib = {.text = source, .name = path, .kind = SOURCE_STDLIB};
  SourceFileSet files;
  CompiledUnits units;

  typchkSessionBegin();
  fileSetInit(&files);

  compileSources(&stdlib, 1, &files, /*typecheck=*/true, info,
                 /*checkBroken=*/true, &units);

  if (reader != NULL && info != NULL)
    reader(info, /*fileId=*/0, &files, context);

  compiledUnitsFree(&units);
  free(source);
  fileSetFree(&files);
  compilerSessionEnd();
  typchkSessionEnd();
}
