#ifndef kirby_lsp_indent_h
#define kirby_lsp_indent_h

#include <stdbool.h>

#include "lsp_selection.h"

// The blanks at the start of the line that has the byte `offset`
LspByteRange lspIndentationOf(const char *text, int offset);

// Whether only blanks are before the byte `offset` on its line
bool lspStartsLine(const char *text, int offset);

#endif
