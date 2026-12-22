#ifndef kirby_lsp_h
#define kirby_lsp_h

#include <stdio.h>

#include "file_source.h"
#include "lsp_reader.h"

/* Serves the Language Server Protocol on stdin and stdout until the client
 * sends `exit` or stdin closes. Files are read from the disk. Returns the exit
 * code: 0 if `shutdown` came first, 1 otherwise. */
int lspServe(void);

/* The same on the streams `in` and `out`, which the caller opens and closes.
 * Files are read through `fileSource` instead of from the disk. It must outlive
 * the call. */
int lspServeOn(FILE *in, FILE *out, const FileSource *fileSource);

/* The same with messages from `input`, which can stand in for a stream and its
 * timing */
int lspServeInput(LspInput input, FILE *out, const FileSource *fileSource);

#endif
