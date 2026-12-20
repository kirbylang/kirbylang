#ifndef kirby_lsp_definition_h
#define kirby_lsp_definition_h

#include <stdbool.h>

#include "check_program.h"
#include "lsp_text_range.h"

/**
 * Checks the file at `path` as lspHover() does, and finds the declaration of
 * the name at `position` in `text`, which is the text of the file. `range` is
 * the declared name. Returns false, and leaves `range` alone, when the position
 * is not on a use of a name the checker found a declaration for. A declaration
 * is not a use of itself.
 */
bool lspDefinition(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   LspTextRange *range);

#endif
