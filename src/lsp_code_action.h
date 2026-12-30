#ifndef kirby_lsp_code_action_h
#define kirby_lsp_code_action_h

#include "file_source.h"
#include "lsp_edit.h"
#include "lsp_text_range.h"

// The kinds of change an editor can ask for. Each is a bit.
typedef enum {
  LSP_ACTION_QUICK_FIX = 1 << 0,
  LSP_ACTION_EXTRACT = 1 << 1,
} LspActionKind;

// A change that can be made to the selected code
typedef struct {
  const char *title;
  LspActionKind kind;
  LspFileEdits edits;
  // Where the new name is after the edits, when they add one to rename
  bool hasName;
  LspTextPosition name;
} LspAction;

typedef struct {
  LspAction *items;
  int count;
} LspActions;

typedef struct {
  const FileSource *fileSource;
  const char *root;
  const char *path;
  const char *text;
  LspTextRange range;
  // The kinds to look for, as LspActionKind bits
  int kinds;
} LspActionQuery;

/**
 * The changes that apply to `query->range` of the open document `query->text`.
 * The file is checked in memory with each change, and one that would add an
 * error is left out. Free the result with lspActionsFree().
 */
LspActions lspCodeActions(const LspActionQuery *query);

void lspActionsFree(LspActions *actions);

#endif
