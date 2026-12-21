#ifndef kirby_lsp_hover_h
#define kirby_lsp_hover_h

#include <stdbool.h>

#include "check_program.h"
#include "lsp_text_range.h"

// What the editor shows for a position
typedef struct {
  // Markdown with a `kirby` code block. Owned by the hover.
  char *markdown;
  // The text the markdown is about
  LspTextRange range;
} LspHover;

/**
 * Checks the file at `path` as lspCollectErrors() does, and finds what is at
 * `position` in `text`, which is the text of the file. A declaration's name and
 * a use of it show `name: type`, and any other expression shows its type. The
 * check runs again on every call. Returns false, and leaves `hover` alone, when
 * nothing is at the position.
 */
bool lspHover(const FileSource *fileSource, const char *root, const char *path,
              const char *text, LspTextPosition position, LspHover *hover);

void lspHoverFree(LspHover *hover);

#endif
