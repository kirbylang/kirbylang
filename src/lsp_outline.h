#ifndef kirby_lsp_outline_h
#define kirby_lsp_outline_h

#include "file_source.h"
#include "lsp_text_range.h"

// The numbers the Language Server Protocol gives each kind of symbol
typedef enum {
  LSP_SYMBOL_METHOD = 6,
  LSP_SYMBOL_FIELD = 8,
  LSP_SYMBOL_ENUM = 10,
  LSP_SYMBOL_INTERFACE = 11,
  LSP_SYMBOL_FUNCTION = 12,
  LSP_SYMBOL_VARIABLE = 13,
  LSP_SYMBOL_CONSTANT = 14,
  LSP_SYMBOL_OBJECT = 19,
  LSP_SYMBOL_ENUM_MEMBER = 22,
  LSP_SYMBOL_STRUCT = 23,
  LSP_SYMBOL_TYPE_PARAMETER = 26,
} LspSymbolKind;

typedef struct {
  char *name;
  LspSymbolKind kind;
  // The whole declaration
  LspTextRange range;
  // The name alone, which is inside `range`
  LspTextRange nameRange;
  // Position of the entry this one is listed under, or -1. It is always lower
  // than this entry's own.
  int parent;
} LspOutlineEntry;

// What a file declares, in the order written
typedef struct {
  LspOutlineEntry *items;
  int count;
  int capacity;
} LspOutline;

/**
 * Reads the declarations of `text` from its syntax tree, so it works while the
 * file or a library has errors. The project in `root` only gives the prefixes
 * of its libraries. `root` can be NULL. Parameters, local names, and
 * declarations with no name are left out. Free the outline with
 * lspOutlineFree().
 */
LspOutline lspOutline(const FileSource *fileSource, const char *root,
                      const char *text);

void lspOutlineFree(LspOutline *outline);

#endif
