#include "type_info_print.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"

#define MAX_TEXT_BYTES 15

static bool isCharBoundary(const char *text, size_t length, size_t index) {
  if (index == 0 || index >= length)
    return true;

  return ((unsigned char)text[index] & 0xC0) != 0x80;
}

// Writes `text`, or its first and last bytes around `...` when it is long. A
// cut never splits a multi-byte character.
static void appendShortened(StrBuf *out, const char *text, size_t length) {
  if (length <= MAX_TEXT_BYTES) {
    sb_append_bytes(out, text, length);
    return;
  }

  size_t prefix = (MAX_TEXT_BYTES - 3) / 2;

  while (!isCharBoundary(text, length, prefix))
    prefix++;

  size_t suffix = MAX_TEXT_BYTES - 3 - prefix;

  while (!isCharBoundary(text, length, length - suffix))
    suffix++;

  sb_append_bytes(out, text, prefix);
  sb_append(out, "...");
  sb_append_bytes(out, text + length - suffix, suffix);
}

// The source in `span`, with each newline turned into a space
static void appendText(StrBuf *out, const char *source, Span span) {
  size_t length = (size_t)(span.endOffset - span.startOffset);
  char *text = (char *)malloc(length + 1);

  if (text == NULL) {
    fprintf(stderr, "Out of memory for the type info output\n");
    exit(EXIT_CODE_OS_ERR);
  }

  memcpy(text, source + span.startOffset, length);

  for (size_t i = 0; i < length; i++) {
    if (text[i] == '\n')
      text[i] = ' ';
  }

  appendShortened(out, text, length);
  free(text);
}

// One line to print, with the keys it is sorted by
typedef struct {
  int startOffset;
  int endOffset;
  int entry;
} Line;

static int compareLines(const void *a, const void *b) {
  const Line *x = (const Line *)a;
  const Line *y = (const Line *)b;

  if (x->startOffset != y->startOffset)
    return x->startOffset < y->startOffset ? -1 : 1;

  if (x->endOffset != y->endOffset)
    return x->endOffset < y->endOffset ? -1 : 1;

  return (x->entry > y->entry) - (x->entry < y->entry);
}

void typeInfoPrint(StrBuf *out, const TypeInfo *info, int fileId,
                   const char *source) {
  Line *lines = (Line *)malloc(sizeof(Line) * (size_t)(info->exprCount + 1));
  int count = 0;

  if (lines == NULL) {
    fprintf(stderr, "Out of memory for the type info output\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; i < info->exprCount; i++) {
    const InfoExpr *expr = &info->exprs[i];

    if (expr->span.fileId != fileId || expr->type == NULL)
      continue;

    lines[count++] = (Line){.startOffset = expr->span.startOffset,
                            .endOffset = expr->span.endOffset,
                            .entry = i};
  }

  qsort(lines, (size_t)count, sizeof(Line), compareLines);

  for (int i = 0; i < count; i++) {
    const InfoExpr *expr = &info->exprs[lines[i].entry];
    const Span *span = &expr->span;

    sb_appendf(out, "%d:%d-%d:%d '", span->startLine, span->startColumn,
               span->endLine, span->endColumn);
    appendText(out, source, *span);
    sb_appendf(out, "' expr : %s\n", typeToString(expr->type));
  }

  free(lines);
}
