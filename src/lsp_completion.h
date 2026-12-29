#ifndef kirby_lsp_completion_h
#define kirby_lsp_completion_h

#include "file_source.h"
#include "lsp_text_range.h"

// What a suggestion is, with the numbers the protocol gives them
typedef enum {
  LSP_COMPLETION_METHOD = 2,
  LSP_COMPLETION_FIELD = 5,
} LspCompletionKind;

typedef struct {
  char *label;
  LspCompletionKind kind;
  // Its type, as a hover writes it
  char *detail;
} LspCompletion;

typedef struct {
  LspCompletion *items;
  int count;
  int capacity;
  // The part of the word at the cursor that is before the cursor, and the whole
  // word. A suggestion can replace either.
  LspTextRange typed;
  LspTextRange word;
} LspCompletions;

/**
 * Lists every name that can be written at `position` of the open document
 * `text` of the file at `path`. The word at the cursor does not filter the
 * list. Files are read through `fileSource`, and libraries found from `root`.
 * Free the result with lspCompletionsFree().
 */
LspCompletions lspComplete(const FileSource *fileSource, const char *root,
                           const char *path, const char *text,
                           LspTextPosition position);

void lspCompletionsFree(LspCompletions *completions);

#endif
