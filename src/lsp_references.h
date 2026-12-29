#ifndef kirby_lsp_references_h
#define kirby_lsp_references_h

#include <stdbool.h>

#include "check_program.h"
#include "lsp_text_range.h"

// The places a name is written, in the order of the text and with no repeats
typedef struct {
  LspTextRange *items;
  int count;
} LspReferences;

void lspReferencesFree(LspReferences *references);

/**
 * Checks the file at `path` as lspHover() does, and finds every place in the
 * file that refers to what is named at `position` in `text`, which is the text
 * of the file. The position can be on a declaration or a use, or just after its
 * last letter. A trait's method and the methods that implement it count as one
 * thing. With `includeDeclaration`, the declarations that are in the file are
 * listed too. Returns false, and leaves `references` alone, when there is no
 * declared name at the position.
 */
bool lspReferences(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   bool includeDeclaration, LspReferences *references);

#endif
