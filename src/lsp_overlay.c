#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_overlay.h"

static char *overlayRead(void *data, const char *path) {
  LspOverlay *overlay = data;

  if (strcmp(path, overlay->path) != 0)
    return fileSourceRead(overlay->under, path);

  size_t size = strlen(overlay->text) + 1;
  char *copy = malloc(size);

  if (copy == NULL) {
    fputs("Not enough memory to read a document.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  memcpy(copy, overlay->text, size);
  return copy;
}

static bool overlayExists(void *data, const char *path) {
  LspOverlay *overlay = data;

  return strcmp(path, overlay->path) == 0 ||
         fileSourceExists(overlay->under, path);
}

static char **overlayList(void *data, const char *folder, int *count) {
  return fileSourceList(((LspOverlay *)data)->under, folder, count);
}

FileSource lspOverlaySource(LspOverlay *overlay) {
  return (FileSource){overlayRead, overlayExists, overlay, overlayList};
}
