#include "lsp_indent.h"

LspByteRange lspIndentationOf(const char *text, int offset) {
  while (offset > 0 && text[offset - 1] != '\n')
    offset--;

  LspByteRange blanks = {offset, offset};

  while (text[blanks.end] == ' ' || text[blanks.end] == '\t')
    blanks.end++;

  return blanks;
}

bool lspStartsLine(const char *text, int offset) {
  return lspIndentationOf(text, offset).end == offset;
}
