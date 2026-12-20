#include "lsp_definition.h"
#include "lsp_check_info.h"

typedef struct {
  const char *text;
  int offset;
  LspTextRange *range;
  bool found;
} Lookup;

static void find(const TypeInfo *info, int fileId, void *context) {
  Lookup *lookup = context;
  InfoRef hit = typeInfoFindAt(info, fileId, lookup->offset);

  if (hit.index < 0 || hit.table != INFO_USE)
    return;

  Span name = info->defs[info->uses[hit.index].def].nameSpan;

  *lookup->range =
      lspTextRangeFromBytes(lookup->text, name.startLine, name.startColumn,
                            name.endLine, name.endColumn);
  lookup->found = true;
}

bool lspDefinition(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   LspTextRange *range) {
  Lookup lookup = {.text = text,
                   .offset = lspByteOffsetFromPosition(text, position),
                   .range = range};

  lspCheckWithInfo(fileSource, root, path, find, &lookup);
  return lookup.found;
}
