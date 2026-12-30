#ifndef kirby_lsp_collect_errors_h
#define kirby_lsp_collect_errors_h

#include "check_program.h"
#include "lsp_check_stdlib.h"

// One error from a check, with its own copy of the text
typedef struct {
  // The file checked, which is where the error is shown
  char *path;
  // Lines and columns start at 0 and count bytes. NO_LINE and NO_COLUMN when
  // the error has no place.
  int startLine;
  int startColumn;
  int endLine;
  int endColumn;
  char *message;
} LspCollectedError;

typedef struct {
  LspCollectedError *items;
  int count;
  int capacity;
} LspCollectedErrors;

void lspCollectedErrorsFree(LspCollectedErrors *errors);

/**
 * Checks the file at `path` as `checkProgram` does for a library file, and
 * adds every error to `errors`, in the order they were found. Every error is on
 * `path`. One found in another file, such as a library of the project, has no
 * place of its own, and its message says the file, line and column. A problem
 * that is not in the source, such as a broken project file, also has no place.
 * Errors are not printed.
 */
void lspCollectErrors(const FileSource *fileSource, const char *root,
                      const char *path, LspCollectedErrors *errors);

#endif
