#ifndef kirby_lsp_references_h
#define kirby_lsp_references_h

#include <stdbool.h>

#include "check_program.h"
#include "lsp_text_range.h"

// A place a name is written
typedef struct {
  // The file: a full path, when the checked path is one
  char *path;
  LspTextRange range;
} LspReference;

// Sorted by file and then by place, with no repeats
typedef struct {
  LspReference *items;
  int count;
} LspReferences;

void lspReferencesFree(LspReferences *references);

/**
 * Checks the file at `path` as lspHover() does, and finds every place that
 * refers to what is named at `position` in `text`, which is the text of the
 * file. The position can be on a declaration or a use, or just after its last
 * letter. A trait's method and the methods that implement it count as one
 * thing. With `includeDeclaration`, the declarations are listed too.
 *
 * A name declared in a library, in the standard library or built in is also
 * looked for in the project's "bin" file, its examples and its last library.
 * Nothing in the standard library is listed. Returns false, and leaves
 * `references` alone, when there is no declared name at the position.
 */
bool lspReferences(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   bool includeDeclaration, LspReferences *references);

#endif
