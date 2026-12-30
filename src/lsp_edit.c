#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_edit.h"

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to edit a document.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

void lspFileEditsFree(LspFileEdits *edits) {
  for (int i = 0; i < edits->count; i++) {
    free(edits->items[i].path);
    free(edits->items[i].newText);
  }

  free(edits->items);
  *edits = (LspFileEdits){0};
}

StrBuf *lspByteEditsAdd(LspByteEdits *edits, int start, int end) {
  LspByteEdit *last = edits->count > 0 ? &edits->items[edits->count - 1] : NULL;

  if (last != NULL && last->end == start) {
    last->end = end;
    return &last->newText;
  }

  edits->items = checkAllocated(
      realloc(edits->items, sizeof(LspByteEdit) * (size_t)(edits->count + 1)));

  LspByteEdit *added = &edits->items[edits->count++];

  *added = (LspByteEdit){.start = start, .end = end};
  sb_init(&added->newText);
  return &added->newText;
}

void lspByteEditsFree(LspByteEdits *edits) {
  for (int i = 0; i < edits->count; i++)
    sb_free(&edits->items[i].newText);

  free(edits->items);
  *edits = (LspByteEdits){0};
}

char *lspEditedText(const char *text, const LspByteEdits *edits) {
  StrBuf result;
  int copied = 0;

  sb_init(&result);

  for (int i = 0; i < edits->count; i++) {
    const LspByteEdit *edit = &edits->items[i];

    sb_append_bytes(&result, text + copied, (size_t)(edit->start - copied));
    sb_append(&result, edit->newText.data);
    copied = edit->end;
  }

  sb_append(&result, text + copied);
  return result.data;
}

static char *copyOf(const char *text) {
  char *copy = checkAllocated(malloc(strlen(text) + 1));

  return strcpy(copy, text);
}

LspFileEdits lspFileEditsFromBytes(const char *path, const char *text,
                                   const LspByteEdits *edits) {
  LspFileEdits result = {
      checkAllocated(malloc(sizeof(LspFileEdit) * (size_t)(edits->count + 1))),
      edits->count};

  for (int i = 0; i < edits->count; i++) {
    const LspByteEdit *edit = &edits->items[i];

    result.items[i] =
        (LspFileEdit){copyOf(path),
                      {lspTextPositionFromOffset(text, edit->start),
                       lspTextPositionFromOffset(text, edit->end)},
                      copyOf(edit->newText.data)};
  }

  return result;
}
