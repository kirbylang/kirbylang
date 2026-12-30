#include <string.h>

#include "lsp_fill_in.h"
#include "lsp_indent.h"
#include "lsp_names.h"

// Type checks wherever a value is needed, and says what is missing when it runs
#define PLACEHOLDER "@panic(\"not filled in\")"

static void appendRange(StrBuf *out, const char *text, LspByteRange range) {
  sb_append_bytes(out, text + range.start, (size_t)(range.end - range.start));
}

// Adds a new line, indented as the items of `braces` are
static void appendItemLine(StrBuf *out, const char *text,
                           const LspSelection *selection,
                           const LspBraces *braces) {
  bool hasLines = braces->first.end > braces->first.start &&
                  lspStartsLine(text, braces->first.start);
  LspByteRange step = selection->indentStep;

  sb_append(out, "\n");

  if (hasLines) {
    appendRange(out, text, lspIndentationOf(text, braces->first.start));
    return;
  }

  appendRange(out, text, lspIndentationOf(text, braces->range.start));

  if (step.end > step.start)
    appendRange(out, text, step);
  else
    sb_append(out, "  ");
}

// Where new items go: after the last thing in the braces, which can be a
// comment
static int endOfItems(const char *text, const LspBraces *braces) {
  int at = braces->close;

  while (at > braces->open + 1 &&
         (text[at - 1] == ' ' || text[at - 1] == '\t' || text[at - 1] == '\r' ||
          text[at - 1] == '\n'))
    at--;

  return at;
}

static bool hasNewLine(const char *text, int start, int end) {
  for (int i = start; i < end; i++) {
    if (text[i] == '\n')
      return true;
  }

  return false;
}

// Adds the comma that the last item needs, and returns where new items are
// written. When the closing brace is on the line of the last item, they replace
// the blanks between them.
static StrBuf *beginItems(const char *text, const LspBraces *braces,
                          LspByteEdits *edits) {
  int end = endOfItems(text, braces);

  if (braces->lastNeedsComma)
    sb_append(lspByteEditsAdd(edits, braces->last.end, braces->last.end), ",");

  return lspByteEditsAdd(
      edits, end, hasNewLine(text, end, braces->close) ? end : braces->close);
}

// Puts the closing brace on a line of its own
static void endLines(StrBuf *out, const char *text, const LspBraces *braces) {
  if (hasNewLine(text, endOfItems(text, braces), braces->close))
    return;

  sb_append(out, "\n");
  appendRange(out, text, lspIndentationOf(text, braces->range.start));
}

// Adds `pattern` without `prefix`, which the file's own names are written
// without
static void appendPattern(StrBuf *out, const char *pattern,
                          const char *prefix) {
  size_t length = prefix != NULL ? strlen(prefix) : 0;

  for (const char *at = pattern; *at != '\0'; at++) {
    bool startsName = at == pattern || strchr(" ([", at[-1]) != NULL;

    if (length > 0 && startsName && strncmp(at, prefix, length) == 0 &&
        strncmp(at + length, "::", 2) == 0)
      at += length + 2;

    sb_append_bytes(out, at, 1);
  }
}

// What the match at `range` leaves out, or NULL when it covers everything
static const InfoMatch *missingFrom(const TypeInfo *info, int fileId,
                                    LspByteRange range) {
  for (int i = 0; i < info->matchCount; i++) {
    const Span *span = &info->matches[i].span;

    if (span->fileId == fileId && span->startOffset == range.start &&
        span->endOffset == range.end)
      return &info->matches[i];
  }

  return NULL;
}

bool lspFillInArms(const char *text, const LspSelection *selection,
                   const TypeInfo *info, int fileId, const char *prefix,
                   LspByteEdits *edits, LspByteEdits *standIn) {
  const InfoMatch *match = NULL;
  const LspBraces *braces = NULL;

  for (int i = selection->matches.count - 1; match == NULL && i >= 0; i--) {
    braces = &selection->matches.items[i];
    match = missingFrom(info, fileId, braces->range);
  }

  if (match == NULL)
    return false;

  if (braces->last.end == braces->last.start)
    sb_append(lspByteEditsAdd(standIn, braces->close, braces->close),
              "_ => " PLACEHOLDER);

  StrBuf *out = beginItems(text, braces, edits);

  for (int i = 0; i < match->missingCount; i++) {
    appendItemLine(out, text, selection, braces);
    appendPattern(out, match->missing[i], prefix);
    sb_append(out, " => " PLACEHOLDER ",");
  }

  endLines(out, text, braces);
  return true;
}

static Type *typeNamedIn(const TypeInfo *info, int fileId, LspByteRange name) {
  Span span = {.startOffset = name.start, .endOffset = name.end};

  return name.end > name.start ? lspTypeNamedAt(info, fileId, span) : NULL;
}

static bool isWritten(const char *text, const LspLiteral *literal,
                      InternedName field) {
  for (int i = 0; i < literal->fields.count; i++) {
    LspByteRange name = literal->fields.items[i];

    if (name.end - name.start == field.length &&
        memcmp(text + name.start, internedNameChars(field),
               (size_t)field.length) == 0)
      return true;
  }

  return false;
}

typedef struct {
  const char *prefix;
  InternedName name;
  // The first declaration with the name, which hides the others, or NULL
  const InfoDef *found;
} VariableSearch;

static void matchVariable(const TypeInfo *info, int def, void *context) {
  VariableSearch *search = context;
  int length;
  const char *name = lspNameInFile(search->prefix, &info->defs[def], &length);

  if (search->found == NULL && length == search->name.length &&
      memcmp(name, internedNameChars(search->name), (size_t)length) == 0)
    search->found = &info->defs[def];
}

// Whether `field`, of the type `type`, can be given the variable with its name.
// The type of a field with a type parameter is only known afterwards.
static bool hasVariableFor(const TypeInfo *info, int fileId, const char *prefix,
                           int offset, InternedName field, Type *type) {
  VariableSearch search = {.prefix = prefix, .name = field};

  typeInfoForEachVisibleName(info, fileId, offset, matchVariable, &search);

  const InfoDef *found = search.found;
  bool isVariable = found != NULL && (found->kind == DEF_VARIABLE ||
                                      found->kind == DEF_PARAMETER);

  return isVariable && found->type != NULL && type != NULL &&
         (typeGenericParamCount(type) > 0 || typesEqual(found->type, type));
}

bool lspFillInFields(const char *text, const LspSelection *selection,
                     const TypeInfo *info, int fileId, const char *prefix,
                     bool usesVariables, LspByteEdits *edits,
                     bool *hasVariable) {
  const LspLiteral *literal = &selection->literal;
  const LspBraces *braces = &literal->braces;
  Type *type = typeNamedIn(info, fileId, literal->typeName);

  if (type == NULL || type->kind != TYPE_STRUCT)
    return false;

  Type *declaration = typeStructDeclaration(type);
  Type *target = typeNamedIn(info, fileId, literal->implTarget);
  bool isInside = target != NULL && target->kind == TYPE_STRUCT &&
                  typeStructDeclaration(target) == declaration;
  const StructData *data = typeStructData(declaration);
  bool onLines = hasNewLine(text, braces->open, braces->close);
  StrBuf fields;
  int count = 0;

  sb_init(&fields);

  for (int i = 0; i < data->fieldCount; i++) {
    InternedName name = data->fields[i].name;
    Token token = internedNameToToken(name);

    if (isWritten(text, literal, name))
      continue;

    if (!isInside && !typeStructFieldIsPublic(type, token)) {
      sb_free(&fields);
      return false;
    }

    if (onLines)
      appendItemLine(&fields, text, selection, braces);
    else
      sb_append(&fields, count > 0 ? ", " : " ");

    sb_appendf(&fields, "%.*s", name.length, internedNameChars(name));

    if (usesVariables &&
        hasVariableFor(info, fileId, prefix, braces->range.start, name,
                       typeStructFieldLookup(type, token)))
      *hasVariable = true;
    else
      sb_append(&fields, ": " PLACEHOLDER);

    sb_append(&fields, onLines ? "," : "");
    count++;
  }

  if (count > 0) {
    StrBuf *out = beginItems(text, braces, edits);

    sb_append(out, fields.data);

    if (onLines)
      endLines(out, text, braces);
    else
      sb_append(out, " ");
  }

  sb_free(&fields);
  return count > 0;
}
