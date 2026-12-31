#include "lsp_check_info.h"
#include "lsp_check_stdlib.h"

// Like lspCheckWithInfoAndErrors(), for the source of the standard library
static void checkStdlib(const FileSource *fileSource, const char *path,
                        CheckedInfoReader reader, void *context,
                        SourceErrorSink sink, void *sinkData) {
  TypeInfo info;

  typeInfoInit(&info);
  sourceErrorSetSink(sink, sinkData);
  lspCheckStdlibFile(fileSource, path, &info, reader, context);
  sourceErrorSetSink(NULL, NULL);
  typeInfoFree(&info);
}

// The errors are published by the check of the document, not by a request
static void ignoreError(const SourceError *error, void *data) {
  (void)error;
  (void)data;
}

void lspCheckWithInfoAndErrors(const FileSource *fileSource, const char *root,
                               const char *path, CheckedInfoReader reader,
                               void *context, SourceErrorSink sink,
                               void *sinkData, ProjectError *problem) {
  if (lspIsStdlibFile(fileSource, root, path)) {
    checkStdlib(fileSource, path, reader, context,
                sink != NULL ? sink : ignoreError, sinkData);
    return;
  }

  TypeInfo info;

  typeInfoInit(&info);
  sourceErrorSetSink(sink != NULL ? sink : ignoreError, sinkData);
  checkProgramWithInfo(fileSource, root, path, SOURCE_LIBRARY_FILE, false,
                       problem, /*checkBroken=*/true, &info, reader, context);
  sourceErrorSetSink(NULL, NULL);
  typeInfoFree(&info);
}

void lspCheckWithInfo(const FileSource *fileSource, const char *root,
                      const char *path, CheckedInfoReader reader,
                      void *context) {
  ProjectError problem = {0};

  lspCheckWithInfoAndErrors(fileSource, root, path, reader, context, NULL, NULL,
                            &problem);
}
