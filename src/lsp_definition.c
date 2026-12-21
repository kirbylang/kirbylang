#include "lsp_definition.h"
#include "lsp_check_info.h"

typedef struct {
  const char *text;
  int offset;
  LspDefinitions *definitions;
  bool found;
} Lookup;

static void find(const TypeInfo *info, int fileId, void *context) {
  Lookup *lookup = context;
  int uses[LSP_MAX_DEFINITIONS];
  int count = typeInfoFindUsesAt(info, fileId, lookup->offset, uses,
                                 LSP_MAX_DEFINITIONS);

  int written = 0;

  for (int i = 0; i < count; i++) {
    Span name = info->defs[info->uses[uses[i]].def].nameSpan;

    // A declaration in another file is not a place in this one
    if (name.fileId != fileId)
      continue;

    lookup->definitions->ranges[written++] =
        lspTextRangeFromBytes(lookup->text, name.startLine, name.startColumn,
                              name.endLine, name.endColumn);
  }

  lookup->definitions->count = written;
  lookup->found = written > 0;
}

bool lspDefinition(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   LspDefinitions *definitions) {
  Lookup lookup = {.text = text,
                   .offset = lspByteOffsetFromPosition(text, position),
                   .definitions = definitions};

  lspCheckWithInfo(fileSource, root, path, find, &lookup);
  return lookup.found;
}
