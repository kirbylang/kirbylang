#ifndef kirby_lsp_overlay_h
#define kirby_lsp_overlay_h

#include "file_source.h"

// A file with another text, over the files as they are
typedef struct {
  const FileSource *under;
  const char *path;
  const char *text;
} LspOverlay;

/**
 * Reads the files of `overlay->under`, and `overlay->text` for the file at
 * `overlay->path`. `overlay` must outlive the result.
 */
FileSource lspOverlaySource(LspOverlay *overlay);

#endif
