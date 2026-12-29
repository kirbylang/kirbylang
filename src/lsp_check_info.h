#ifndef kirby_lsp_check_info_h
#define kirby_lsp_check_info_h

#include "check_program.h"
#include "source_error.h"

/**
 * Checks the file at `path` as lspCollectErrors() does, but does not report its
 * errors, and calls `reader` with what the checker found about the file. The
 * check runs again on every call. See CheckedInfoReader for what `reader` can
 * rely on.
 */
void lspCheckWithInfo(const FileSource *fileSource, const char *root,
                      const char *path, CheckedInfoReader reader,
                      void *context);

/**
 * lspCheckWithInfo() that tells `sink` each error of the check, and fills
 * `problem` as checkProgram() does. `sink` can be NULL.
 */
void lspCheckWithInfoAndErrors(const FileSource *fileSource, const char *root,
                               const char *path, CheckedInfoReader reader,
                               void *context, SourceErrorSink sink,
                               void *sinkData, ProjectError *problem);

#endif
