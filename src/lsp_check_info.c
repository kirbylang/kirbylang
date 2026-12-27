#include "lsp_check_info.h"
#include "source_error.h"

// The errors are published by the check of the document, not by a request
static void ignoreError(const SourceError *error, void *data) {
  (void)error;
  (void)data;
}

void lspCheckWithInfo(const FileSource *fileSource, const char *root,
                      const char *path, CheckedInfoReader reader,
                      void *context) {
  TypeInfo info;
  ProjectError problem = {0};

  typeInfoInit(&info);
  sourceErrorSetSink(ignoreError, NULL);
  checkProgramWithInfo(fileSource, root, path, SOURCE_LIBRARY_FILE, false,
                       &problem, /*checkBroken=*/true, &info, reader, context);
  sourceErrorSetSink(NULL, NULL);
  typeInfoFree(&info);
}
