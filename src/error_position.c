#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "error_position.h"
#include "token.h"

static char *sourceName = NULL;
static const SourceFileSet *errorFiles = NULL;

void appendErrorPosition(StrBuf *out, const char *path, int line, int column) {
  sb_appendf(out, "[%s", path == NULL ? "<unknown>" : path);

  if (line != NO_LINE) {
    sb_appendf(out, ":%d", line + 1);

    if (column != NO_COLUMN) {
      sb_appendf(out, ":%d", column + 1);
    }
  }

  sb_appendf(out, "]");
}

void printErrorPosition(const char *path, int line, int column) {
  StrBuf out;
  sb_init(&out);
  appendErrorPosition(&out, path, line, column);
  fwrite(out.data, 1, out.len, stderr);
  sb_free(&out);
}

void errorSetSourceName(const char *name) {
  free(sourceName);
  sourceName = (char *)malloc(strlen(name) + 1);

  if (sourceName == NULL) {
    fprintf(stderr, "malloc failed in errorSetSourceName\n");
    exit(EXIT_CODE_OS_ERR);
  }

  strcpy(sourceName, name);
}

const char *errorSourceName(void) { return sourceName; }

void errorSetFiles(const SourceFileSet *files) { errorFiles = files; }

const char *errorFileName(int fileId) {
  const SourceFile *file =
      errorFiles != NULL ? fileSetGet(errorFiles, fileId) : NULL;

  return file != NULL ? file->name : sourceName;
}
