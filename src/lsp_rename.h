#ifndef kirby_lsp_rename_h
#define kirby_lsp_rename_h

#include <stdbool.h>

#include "file_source.h"
#include "lsp_text_range.h"

// The file a rename is asked in, and where in it
typedef struct {
  const FileSource *fileSource;
  const char *root;
  const char *path;
  const char *text;
  LspTextPosition position;
} LspRenameQuery;

// A change to one place in a file
typedef struct {
  char *path;
  LspTextRange range;
  char *newText;
} LspRenameEdit;

// Sorted by file and then by place
typedef struct {
  LspRenameEdit *items;
  int count;
} LspRenameEdits;

void lspRenameEditsFree(LspRenameEdits *edits);

/**
 * Where the name at the position is written, without its library prefix.
 * Returns false when there is nothing there that can be renamed. `refusal` is
 * then NULL, or says why nothing could be looked at, and the caller frees it.
 */
bool lspPrepareRename(const LspRenameQuery *query, LspTextRange *range,
                      char **refusal);

/**
 * The changes that rename what is named at the position to `newName`, across
 * the files lspReferences() looks in. The changed files are checked, in memory,
 * before the changes are given. Returns false when there are none to give:
 * `refusal` says why, and the caller frees it, or is NULL when no name is at
 * the position.
 */
bool lspRename(const LspRenameQuery *query, const char *newName,
               LspRenameEdits *edits, char **refusal);

#endif
