#ifndef kirby_lsp_definition_h
#define kirby_lsp_definition_h

#include <stdbool.h>

#include "check_program.h"
#include "lsp_text_range.h"

// The most declarations one name can refer to: the name in `Point { x }` is a
// variable and a field
#define LSP_MAX_DEFINITIONS 2

// The declared names a name refers to, in the order the checker found them
typedef struct {
  LspTextRange ranges[LSP_MAX_DEFINITIONS];
  int count;
} LspDefinitions;

/**
 * Checks the file at `path` as lspHover() does, and finds the declarations of
 * the name at `position` in `text`, which is the text of the file. Returns
 * false, and leaves `definitions` alone, when the position is not on a use of a
 * name the checker found a declaration for. A declaration is not a use of
 * itself.
 */
bool lspDefinition(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   LspDefinitions *definitions);

#endif
