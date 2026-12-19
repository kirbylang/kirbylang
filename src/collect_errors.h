#ifndef kirby_collect_errors_h
#define kirby_collect_errors_h

#include "check_program.h"

// One error from a check, with its own copy of the text
typedef struct {
  char *path;
  // Lines and columns start at 0 and count bytes. NO_LINE and NO_COLUMN when
  // the error has no place.
  int startLine;
  int startColumn;
  int endLine;
  int endColumn;
  char *message;
} CollectedError;

typedef struct {
  CollectedError *items;
  int count;
  int capacity;
} CollectedErrors;

void collectedErrorsFree(CollectedErrors *errors);

/**
 * Checks the file at `path` as `checkProgram` does for a library file, and
 * adds every error to `errors`, in the order they were found. A problem that is
 * not in the source, such as a broken project file, is an error on `path` with
 * no place. Errors are not printed.
 */
void collectErrors(const FileSource *fileSource, const char *root,
                   const char *path, CollectedErrors *errors);

#endif
