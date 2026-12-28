#include <stdlib.h>
#include <string.h>

#include "hover_docs.h"
#include "lsp_check_info.h"
#include "lsp_hover.h"
#include "scanner.h"
#include "strbuf.h"
#include "types.h"

typedef struct {
  const char *text;
  int offset;
  LspHover *hover;
  bool found;
} Lookup;

// The declaration's name. It is read from the declaration, not from the open
// file, because the declaration can be in another file.
static void appendName(StrBuf *out, const InfoDef *def) {
  sb_appendf(out, "%.*s", def->name.length, internedNameChars(def->name));
}

// `Owner::` when the declaration is inside a struct, an enum or a built-in
// type, or the type a list, array or tuple impl is written for
static void appendOwnerPath(StrBuf *out, const TypeInfo *info,
                            const InfoDef *def) {
  if (def->owner != NULL) {
    sb_appendf(out, "%s::", def->owner);
    return;
  }

  if (def->parent.table != INFO_DEF || def->parent.index < 0)
    return;

  appendName(out, &info->defs[def->parent.index]);
  sb_append(out, "::");
}

// `type parameter T: Display + Source[U]`. A parameter that is a length reads
// `const parameter N`.
static void appendGenericParam(StrBuf *out, const InfoDef *def) {
  const Type *param = def->type;

  sb_append(out, param != NULL && param->as.genericParam.isLength
                     ? "const parameter "
                     : "type parameter ");
  appendName(out, def);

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
static void appendDeclaration(StrBuf *out, const TypeInfo *info,
                              const InfoDef *def) {
  switch (def->kind) {
  case DEF_STRUCT:
    sb_append(out, "struct ");
    appendName(out, def);
    return;
  case DEF_ENUM:
    sb_append(out, "enum ");
    appendName(out, def);
    return;
  case DEF_TRAIT:
    sb_append(out, "trait ");
    appendName(out, def);
    return;
  case DEF_TYPE_ALIAS:
    sb_append(out, "type alias ");
    appendName(out, def);
    sb_appendf(out, " = %s", typeToString(def->type));
    return;
  case DEF_GENERIC_PARAM:
    appendGenericParam(out, def);
    return;
  case DEF_BUILTIN:
    sb_appendf(out, "builtin type %.*s", def->name.length,
               internedNameChars(def->name));
    return;
  case DEF_VARIANT:
    sb_append(out, "variant ");
    appendOwnerPath(out, info, def);
    appendName(out, def);
    return;
  case DEF_FIELD:
    sb_append(out, "field ");
    break;
  case DEF_FUNCTION:
    sb_append(out, "fun ");
    break;
  case DEF_METHOD:
    sb_append(out, "method ");
    appendOwnerPath(out, info, def);
    break;
  default:
    break;
  }

  appendName(out, def);
  sb_appendf(out, ": %s", typeToString(def->type));
}

// The word at the offset that has a description, such as `match` or `@max`.
// Words inside strings and comments are not found.
static bool findDescribedWord(const char *text, int offset, Token *word,
                              const char **description) {
  Scanner scanner;
  initScanner(&scanner, text);

  for (;;) {
    Token token = scanToken(&scanner);

    if (token.type == TOKEN_EOF)
      return false;

    int start = (int)(token.start - text);

    if (offset < start)
      return false;

    if (offset < start + token.length) {
      *description = hoverDocFor(token.start, token.length);
      *word = token;
      return *description != NULL;
    }
  }
}

static bool spanIsWord(const Span *span, const Token *word) {
  return span->startLine == word->line && span->startColumn == word->column &&
         span->endLine == word->line &&
         span->endColumn == word->column + word->length;
}

// Shows each type that was never worked out as `_`
static void hideUnknownTypes(StrBuf *out) {
  size_t length = strlen(UNKNOWN_TYPE_NAME);
  char *found;

  while ((found = strstr(out->data, UNKNOWN_TYPE_NAME)) != NULL) {
    *found = '_';
    memmove(found + 1, found + length, strlen(found + length) + 1);
    out->len -= length - 1;
  }
}

// Writes what is at the offset. The types are only valid while the check's
// session is open, so the text is made here. A word that has a description
// adds it to what the word shows, or shows it alone when the checker found
// something larger than the word.
static void describe(const TypeInfo *info, int fileId,
                     const SourceFileSet *files, void *context) {
  (void)files;
  Lookup *lookup = context;
  InfoRef hit = typeInfoFindAt(info, fileId, lookup->offset);
  Token word;
  const char *description = NULL;
  bool hasDescription =
      findDescribedWord(lookup->text, lookup->offset, &word, &description);

  // An expression with no type at all has nothing to say
  if (hit.index >= 0 && (hit.table == INFO_EXPR || hit.table == INFO_PAT)) {
    Type *type = hit.table == INFO_EXPR ? info->exprs[hit.index].type
                                        : info->pats[hit.index].type;

    if (type != NULL && type->kind == TYPE_UNKNOWN)
      hit.index = -1;
  }

  // The smallest thing at a blank spot between statements is their block
  if (hit.index >= 0 && hit.table == INFO_EXPR &&
      info->exprs[hit.index].isBlock)
    hit.index = -1;

  if (hit.index < 0 && !hasDescription)
    return;

  StrBuf out;
  sb_init(&out);
  Span span = {0};

  if (hit.index >= 0) {
    sb_append(&out, "```kirby\n");

    if (hit.table == INFO_DEF) {
      const InfoDef *def = &info->defs[hit.index];

      appendDeclaration(&out, info, def);
      span = def->nameSpan;
    } else if (hit.table == INFO_USE) {
      const InfoUse *use = &info->uses[hit.index];

      appendDeclaration(&out, info, &info->defs[use->def]);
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
    hideUnknownTypes(&out);
  }

  if (hasDescription && hit.index >= 0 && spanIsWord(&span, &word)) {
    sb_append(&out, "\n\n---\n\n");
    sb_append(&out, description);
  } else if (hasDescription) {
    sb_free(&out);
    sb_init(&out);
    sb_append(&out, description);
    span = (Span){.startLine = word.line,
                  .startColumn = word.column,
                  .endLine = word.line,
                  .endColumn = word.column + word.length};
  }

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
