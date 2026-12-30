#include <stdlib.h>
#include <string.h>

#include "lsp_extract_variable.h"
#include "lsp_names.h"

static int skipBlanks(const char *text, int at) {
  while (text[at] != '\0' && strchr(" \t\r\n", text[at]) != NULL)
    at++;

  return at;
}

// Adds what separates a new statement from the one at `statement`: a new line
// with the same indentation, or a space when it does not start its line
static void appendSeparator(StrBuf *out, const char *text, int statement) {
  int lineStart = statement;

  while (lineStart > 0 && strchr(" \t", text[lineStart - 1]) != NULL)
    lineStart--;

  if (lineStart > 0 && text[lineStart - 1] != '\n') {
    sb_append(out, " ");
    return;
  }

  sb_append(out, "\n");
  sb_append_bytes(out, text + lineStart, (size_t)(statement - lineStart));
}

// The expression is all of a statement that nothing uses the value of
static bool isWholeStatement(const char *text, const LspSelection *selection) {
  const LspStatement *statement = &selection->statement;
  int end = selection->range.end;

  if (end < statement->range.end && text[skipBlanks(text, end)] == ';')
    end = skipBlanks(text, end) + 1;

  return statement->isDiscarded &&
         statement->range.start == selection->range.start &&
         statement->range.end == end;
}

bool lspExtractVariable(const char *text, const LspSelection *selection,
                        const TypeInfo *info, int fileId, const char *prefix,
                        LspByteEdits *edits, int *nameAt) {
  LspByteRange selected = selection->range;
  const LspStatement *statement = &selection->statement;
  Span span = {.startOffset = selected.start, .endOffset = selected.end};
  Type *type = lspTypeOfExpression(info, fileId, span);

  if (type == NULL || !typeIsFullyKnown(type) || type->kind == TYPE_UNIT ||
      type->kind == TYPE_NEVER)
    return false;

  char *wanted = lspNameFor(text, selection, info, fileId, type);
  char *name = lspFreeName(info, fileId, prefix, selection->declaration.start,
                           selection->declaration.end, wanted);
  StrBuf *out =
      lspByteEditsAdd(edits, statement->range.start, statement->range.start);

  sb_append(out, statement->needsBraces ? "{ let " : "let ");
  *nameAt = statement->range.start + (int)out->len;
  sb_appendf(out, "%s: %s = ", name, typeToString(type));

  if (isWholeStatement(text, selection)) {
    if (text[skipBlanks(text, selected.end)] != ';')
      sb_append(lspByteEditsAdd(edits, selected.end, selected.end), ";");
  } else {
    sb_append_bytes(out, text + selected.start,
                    (size_t)(selected.end - selected.start));
    sb_append(out, ";");

    if (statement->needsBraces)
      sb_append(out, " ");
    else
      appendSeparator(out, text, statement->range.start);

    out = lspByteEditsAdd(edits, selected.start, selected.end);

    if (selection->isShorthand) {
      sb_append_bytes(out, text + selected.start,
                      (size_t)(selected.end - selected.start));
      sb_append(out, ": ");
    }

    sb_append(out, name);
  }

  if (statement->needsBraces)
    sb_append(
        lspByteEditsAdd(edits, statement->range.end, statement->range.end),
        " }");

  free(name);
  free(wanted);
  return true;
}
