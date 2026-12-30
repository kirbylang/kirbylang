#ifndef kirby_lsp_edit_h
#define kirby_lsp_edit_h

#include "lsp_text_range.h"
#include "strbuf.h"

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

// A change to the bytes from `start` to `end` of a text
typedef struct {
  int start;
  int end;
  StrBuf newText;
} LspByteEdit;

// In the order of the text, and none overlap or touch
typedef struct {
  LspByteEdit *items;
  int count;
} LspByteEdits;

/**
 * Adds a change that starts at or after the end of the last one, and returns
 * its new text to append to. A change that touches the last one becomes part of
 * it. The result is valid until the next call.
 */
StrBuf *lspByteEditsAdd(LspByteEdits *edits, int start, int end);

void lspByteEditsFree(LspByteEdits *edits);

// `text` with the changes. The caller frees it.
char *lspEditedText(const char *text, const LspByteEdits *edits);

// The changes to `text`, the text of the file at `path`
LspFileEdits lspFileEditsFromBytes(const char *path, const char *text,
                                   const LspByteEdits *edits);

#endif
