#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "common.h"
#include "error_position.h"
#include "lsp_collect_errors.h"
#include "parser.h"
#include "source_error.h"
#include "token.h"

static void *checkedMalloc(size_t size) {
  void *memory = malloc(size);

  if (memory == NULL) {
    fputs("Not enough memory to collect errors.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return memory;
}

static char *copyOf(const char *text) {
  char *copy = checkedMalloc(strlen(text) + 1);
  strcpy(copy, text);
  return copy;
}

static void add(LspCollectedErrors *errors, LspCollectedError error) {
  if (errors->count == errors->capacity) {
    int capacity = errors->capacity == 0 ? 8 : errors->capacity * 2;
    LspCollectedError *items =
        realloc(errors->items, sizeof(LspCollectedError) * (size_t)capacity);

    if (items == NULL) {
      fputs("Not enough memory to collect errors.\n", stderr);
      exit(EXIT_CODE_OS_ERR);
    }

    errors->items = items;
    errors->capacity = capacity;
  }

  errors->items[errors->count++] = error;
}

typedef struct {
  LspCollectedErrors *errors;
  const char *path;
} Collector;

// The message of an error found in another file, saying where it is
static char *messageInOtherFile(const SourceError *error) {
  const char *format = error->startLine == NO_LINE ? "%s: %s" : "%s:%d:%d: %s";
  int size = error->startLine == NO_LINE
                 ? snprintf(NULL, 0, format, error->path, error->message)
                 : snprintf(NULL, 0, format, error->path, error->startLine + 1,
                            error->startColumn + 1, error->message);
  char *message = checkedMalloc((size_t)size + 1);

  if (error->startLine == NO_LINE)
    snprintf(message, (size_t)size + 1, format, error->path, error->message);
  else
    snprintf(message, (size_t)size + 1, format, error->path,
             error->startLine + 1, error->startColumn + 1, error->message);

  return message;
}

static void receive(const SourceError *sourceError, void *data) {
  Collector *collector = data;

  if (sourceError->path != NULL &&
      strcmp(sourceError->path, collector->path) != 0) {
    add(collector->errors,
        (LspCollectedError){.path = copyOf(collector->path),
                            .startLine = NO_LINE,
                            .startColumn = NO_COLUMN,
                            .endLine = NO_LINE,
                            .endColumn = NO_COLUMN,
                            .message = messageInOtherFile(sourceError)});
    return;
  }

  add(collector->errors, (LspCollectedError){
                             .path = copyOf(collector->path),
                             .startLine = sourceError->startLine,
                             .startColumn = sourceError->startColumn,
                             .endLine = sourceError->endLine,
                             .endColumn = sourceError->endColumn,
                             .message = copyOf(sourceError->message),
                         });
}

void lspCollectedErrorsFree(LspCollectedErrors *errors) {
  for (int i = 0; i < errors->count; i++) {
    free(errors->items[i].path);
    free(errors->items[i].message);
  }

  free(errors->items);
  *errors = (LspCollectedErrors){0};
}

// Parses only. Names from a library that did not load would look undefined
static void parseDocument(const FileSource *fileSource, const char *path) {
  char *source = fileSourceRead(fileSource, path);

  if (source == NULL)
    return;

  errorSetSourceName(path);

  int count = 0;
  bool hadError = false;
  Span end = {0};
  AstNode **ast = parse(source, 0, &count, &hadError, &end);

  astFreeAll();
  free(ast);
  free(source);
}

// An editor can open other files of a project, such as `kirby.project.toml`.
// Their type errors would mean nothing
static bool isKirbySource(const char *path) {
  size_t length = strlen(path);
  return length >= 4 && strcmp(path + length - 4, ".krb") == 0;
}

void lspCollectErrors(const FileSource *fileSource, const char *root,
                      const char *path, LspCollectedErrors *errors) {
  Collector collector = {errors, path};

  if (lspIsStdlibFile(fileSource, root, path)) {
    sourceErrorSetSink(receive, &collector);
    lspCheckStdlibFile(fileSource, path, NULL, NULL, NULL);
    sourceErrorSetSink(NULL, NULL);
    return;
  }

  ProjectError problem = {0};

  sourceErrorSetSink(receive, &collector);
  checkProgramWithInfo(fileSource, root, path, SOURCE_LIBRARY_FILE, false,
                       &problem, isKirbySource(path), NULL, NULL, NULL);

  if (problem.message[0] != '\0')
    parseDocument(fileSource, path);

  sourceErrorSetSink(NULL, NULL);

  if (problem.message[0] != '\0') {
    add(errors, (LspCollectedError){.path = copyOf(path),
                                    .startLine = NO_LINE,
                                    .startColumn = NO_COLUMN,
                                    .endLine = NO_LINE,
                                    .endColumn = NO_COLUMN,
                                    .message = copyOf(problem.message)});
  }
}
