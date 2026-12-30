#include <stdlib.h>

#include "lsp_edit.h"

void lspFileEditsFree(LspFileEdits *edits) {
  for (int i = 0; i < edits->count; i++) {
    free(edits->items[i].path);
    free(edits->items[i].newText);
  }

  free(edits->items);
  *edits = (LspFileEdits){0};
}
