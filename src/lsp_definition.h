#ifndef kirby_lsp_definition_h
#define kirby_lsp_definition_h

#include <stdbool.h>

#include "check_program.h"
#include "lsp_text_range.h"

// The most declarations one name can refer to: the name in `Point { x }` is a
// variable and a field
#define LSP_MAX_DEFINITIONS 2

// Where a name is declared
typedef struct {
  // The path of the file the name is declared in: the checked file or one of
  // the project's libraries. NULL when it is declared in the standard library,
  // which has no file of its own. Owned by the LspDefinitions.
  char *path;
  // The range of the name in that file, or in the standard library's text
  LspTextRange range;
} LspDefinition;

// The declared names a name refers to, in the order the checker found them
typedef struct {
  LspDefinition items[LSP_MAX_DEFINITIONS];
  int count;
} LspDefinitions;

void lspDefinitionsFree(LspDefinitions *definitions);

/**
 * Checks the file at `path` as lspHover() does, and finds the declarations of
 * the name at `position` in `text`, which is the text of the file. A
 * declaration can be in the file, in one of the project's libraries, or in the
 * standard library. A range in a library is counted in the text of the library
 * as `fileSource` gives it, so the editor's unsaved text is used. Returns
 * false, and leaves `definitions` alone, when the position is not on a use of
 * a name the checker found a declaration for. A declaration is not a use of
 * itself.
 */
bool lspDefinition(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   LspDefinitions *definitions);

#endif
