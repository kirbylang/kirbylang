#ifndef kirby_lsp_edit_h
#define kirby_lsp_edit_h

#include "lsp_text_range.h"

// A change to one place in a file. It owns its strings.
typedef struct {
  char *path;
  LspTextRange range;
  char *newText;
} LspFileEdit;

// Sorted by file and then by place
typedef struct {
  LspFileEdit *items;
  int count;
} LspFileEdits;

void lspFileEditsFree(LspFileEdits *edits);

#endif
