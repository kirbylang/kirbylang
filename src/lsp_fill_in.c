#include <string.h>

#include "lsp_fill_in.h"
#include "lsp_indent.h"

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
