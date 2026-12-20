#include <stdlib.h>
#include <string.h>

#include "lsp_hover.h"
#include "source_error.h"
#include "strbuf.h"
#include "types.h"

typedef struct {
  const char *text;
  int offset;
  LspHover *hover;
  bool found;
} Lookup;

static void appendNameAndType(StrBuf *out, const char *text,
                              const InfoDef *def) {
  sb_append_bytes(
      out, text + def->nameSpan.startOffset,
      (size_t)(def->nameSpan.endOffset - def->nameSpan.startOffset));
  sb_appendf(out, ": %s", typeToString(def->type));
}

// Writes what is at the offset. The types are only valid while the check's
// session is open, so the text is made here.
static void describe(const TypeInfo *info, int fileId, void *context) {
  Lookup *lookup = context;
  InfoRef hit = typeInfoFindAt(info, fileId, lookup->offset);

  if (hit.index < 0)
    return;

  StrBuf out;
  sb_init(&out);
  sb_append(&out, "```kirby\n");

  Span span;

  if (hit.table == INFO_DEF) {
    const InfoDef *def = &info->defs[hit.index];

    appendNameAndType(&out, lookup->text, def);
    span = def->nameSpan;
  } else if (hit.table == INFO_USE) {
    const InfoUse *use = &info->uses[hit.index];

    appendNameAndType(&out, lookup->text, &info->defs[use->def]);
    span = use->span;
  } else {
    const InfoExpr *expr = &info->exprs[hit.index];

    sb_append(&out, typeToString(expr->type));
    span = expr->span;
  }

  sb_append(&out, "\n```");

  lookup->hover->markdown = out.data;
  lookup->hover->range =
      lspTextRangeFromBytes(lookup->text, span.startLine, span.startColumn,
                            span.endLine, span.endColumn);
  lookup->found = true;
}

// The errors are published by the check of the document, not by a hover
static void ignoreError(const SourceError *error, void *data) {
  (void)error;
  (void)data;
}

bool lspHover(const FileSource *fileSource, const char *root, const char *path,
              const char *text, LspTextPosition position, LspHover *hover) {
  Lookup lookup = {.text = text,
                   .offset = lspByteOffsetFromPosition(text, position),
                   .hover = hover};
  TypeInfo info;
  ProjectError problem = {0};

  typeInfoInit(&info);
  sourceErrorSetSink(ignoreError, NULL);
  checkProgramWithInfo(fileSource, root, path, SOURCE_LIBRARY_FILE, false,
                       &problem, &info, describe, &lookup);
  sourceErrorSetSink(NULL, NULL);
  typeInfoFree(&info);
  return lookup.found;
}

void lspHoverFree(LspHover *hover) {
  free(hover->markdown);
  *hover = (LspHover){0};
}
