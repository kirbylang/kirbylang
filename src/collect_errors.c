#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "collect_errors.h"
#include "common.h"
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

static void add(CollectedErrors *errors, CollectedError error) {
  if (errors->count == errors->capacity) {
    int capacity = errors->capacity == 0 ? 8 : errors->capacity * 2;
    CollectedError *items =
        realloc(errors->items, sizeof(CollectedError) * (size_t)capacity);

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
  CollectedErrors *errors;
  const char *path;
} Collector;

static void receive(const SourceError *sourceError, void *data) {
  Collector *collector = data;
  const char *path =
      sourceError->path != NULL ? sourceError->path : collector->path;

  add(collector->errors, (CollectedError){
                             .path = copyOf(path),
                             .startLine = sourceError->startLine,
                             .startColumn = sourceError->startColumn,
                             .endLine = sourceError->endLine,
                             .endColumn = sourceError->endColumn,
                             .message = copyOf(sourceError->message),
                         });
}

void collectedErrorsFree(CollectedErrors *errors) {
  for (int i = 0; i < errors->count; i++) {
    free(errors->items[i].path);
    free(errors->items[i].message);
  }

  free(errors->items);
  *errors = (CollectedErrors){0};
}

void collectErrors(const FileSource *fileSource, const char *root,
                   const char *path, CollectedErrors *errors) {
  Collector collector = {errors, path};
  ProjectError problem = {0};

  sourceErrorSetSink(receive, &collector);
  checkProgram(fileSource, root, path, SOURCE_LIBRARY_FILE, false, &problem);
  sourceErrorSetSink(NULL, NULL);

  if (problem.message[0] != '\0') {
    add(errors, (CollectedError){.path = copyOf(path),
                                 .startLine = NO_LINE,
                                 .startColumn = NO_COLUMN,
                                 .endLine = NO_LINE,
                                 .endColumn = NO_COLUMN,
                                 .message = copyOf(problem.message)});
  }
}
