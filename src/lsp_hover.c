#include <stdlib.h>
#include <string.h>

#include "lsp_check_info.h"
#include "lsp_hover.h"
#include "strbuf.h"
#include "types.h"

typedef struct {
  const char *text;
  int offset;
  LspHover *hover;
  bool found;
} Lookup;

static void appendName(StrBuf *out, const char *text, Span nameSpan) {
  sb_append_bytes(out, text + nameSpan.startOffset,
                  (size_t)(nameSpan.endOffset - nameSpan.startOffset));
}

// `Owner::` when the declaration is inside a struct or an enum
static void appendOwnerPath(StrBuf *out, const char *text, const TypeInfo *info,
                            const InfoDef *def) {
  if (def->parent.table != INFO_DEF || def->parent.index < 0)
    return;

  appendName(out, text, info->defs[def->parent.index].nameSpan);
  sb_append(out, "::");
}

// `type parameter T: Display + Source[U]`. A parameter that is a length reads
// `const parameter N`.
static void appendGenericParam(StrBuf *out, const char *text,
                               const InfoDef *def) {
  const Type *param = def->type;

  sb_append(out, param != NULL && param->as.genericParam.isLength
                     ? "const parameter "
                     : "type parameter ");
  appendName(out, text, def->nameSpan);

  for (int i = 0; param != NULL && i < param->as.genericParam.boundCount; i++) {
    InternedName trait = param->as.genericParam.boundTraits[i];

    sb_append(out, i == 0 ? ": " : " + ");
    sb_appendf(out, "%.*s", trait.length, internedNameChars(trait));

    int argCount = param->as.genericParam.boundArgCounts == NULL
                       ? 0
                       : param->as.genericParam.boundArgCounts[i];

    for (int j = 0; j < argCount; j++)
      sb_appendf(out, "%s%s%s", j == 0 ? "[" : ", ",
                 typeToString(param->as.genericParam.boundArgs[i][j]),
                 j == argCount - 1 ? "]" : "");
  }
}

// How a declaration reads in a hover: its kind, then its name and type
static void appendDeclaration(StrBuf *out, const char *text,
                              const TypeInfo *info, const InfoDef *def) {
  switch (def->kind) {
  case DEF_STRUCT:
    sb_append(out, "struct ");
    appendName(out, text, def->nameSpan);
    return;
  case DEF_ENUM:
    sb_append(out, "enum ");
    appendName(out, text, def->nameSpan);
    return;
  case DEF_TRAIT:
    sb_append(out, "trait ");
    appendName(out, text, def->nameSpan);
    return;
  case DEF_TYPE_ALIAS:
    sb_append(out, "type alias ");
    appendName(out, text, def->nameSpan);
    sb_appendf(out, " = %s", typeToString(def->type));
    return;
  case DEF_GENERIC_PARAM:
    appendGenericParam(out, text, def);
    return;
  case DEF_BUILTIN:
    sb_appendf(out, "builtin type %.*s", def->name.length,
               internedNameChars(def->name));
    return;
  case DEF_VARIANT:
    sb_append(out, "variant ");
    appendOwnerPath(out, text, info, def);
    appendName(out, text, def->nameSpan);
    return;
  case DEF_FIELD:
    sb_append(out, "field ");
    break;
  case DEF_FUNCTION:
    sb_append(out, "fun ");
    break;
  case DEF_METHOD:
    sb_append(out, "method ");
    appendOwnerPath(out, text, info, def);
    break;
  default:
    break;
  }

  appendName(out, text, def->nameSpan);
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

    appendDeclaration(&out, lookup->text, info, def);
    span = def->nameSpan;
  } else if (hit.table == INFO_USE) {
    const InfoUse *use = &info->uses[hit.index];

    appendDeclaration(&out, lookup->text, info, &info->defs[use->def]);
    span = use->span;
  } else if (hit.table == INFO_PAT) {
    const InfoPat *pat = &info->pats[hit.index];

    sb_append(&out, typeToString(pat->type));
    span = pat->span;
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

bool lspHover(const FileSource *fileSource, const char *root, const char *path,
              const char *text, LspTextPosition position, LspHover *hover) {
  Lookup lookup = {.text = text,
                   .offset = lspByteOffsetFromPosition(text, position),
                   .hover = hover};

  lspCheckWithInfo(fileSource, root, path, describe, &lookup);
  return lookup.found;
}

void lspHoverFree(LspHover *hover) {
  free(hover->markdown);
  *hover = (LspHover){0};
}
