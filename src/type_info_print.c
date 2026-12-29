#include "type_info_print.h"

#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "compile_source.h"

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

// The name of a kind of declaration, as printed
static const char *defKindName(DefKind kind) {
  switch (kind) {
  case DEF_VARIABLE:
    return "variable";
  case DEF_PARAMETER:
    return "parameter";
  case DEF_FUNCTION:
    return "function";
  case DEF_STRUCT:
    return "struct";
  case DEF_ENUM:
    return "enum";
  case DEF_VARIANT:
    return "variant";
  case DEF_FIELD:
    return "field";
  case DEF_METHOD:
    return "method";
  case DEF_TRAIT:
    return "trait";
  case DEF_TYPE_ALIAS:
    return "type alias";
  case DEF_GENERIC_PARAM:
    return "generic parameter";
  case DEF_BUILTIN:
    return "builtin";
  }

  return "";
}

// One line to print, with the keys it is sorted by. Entries that start and end
// in the same place come in the order of the tables.
typedef struct {
  int startOffset;
  int endOffset;
  InfoRef entry;
} Line;

static int compareLines(const void *a, const void *b) {
  const Line *x = (const Line *)a;
  const Line *y = (const Line *)b;

  if (x->startOffset != y->startOffset)
    return x->startOffset < y->startOffset ? -1 : 1;

  if (x->endOffset != y->endOffset)
    return x->endOffset < y->endOffset ? -1 : 1;

  if (x->entry.table != y->entry.table)
    return x->entry.table < y->entry.table ? -1 : 1;

  return (x->entry.index > y->entry.index) - (x->entry.index < y->entry.index);
}

static void appendRange(StrBuf *out, Span span) {
  sb_appendf(out, "%d:%d-%d:%d", span.startLine, span.startColumn, span.endLine,
             span.endColumn);
}

// A definition is printed when it is in the file and the checker found its type
static bool isPrintedDef(const InfoDef *def, int fileId) {
  return def->hasPlace && def->nameSpan.fileId == fileId && def->type != NULL;
}

static void addLine(Line *lines, int *count, Span span, InfoTable table,
                    int index) {
  lines[(*count)++] = (Line){.startOffset = span.startOffset,
                             .endOffset = span.endOffset,
                             .entry = {.table = table, .index = index}};
}

// Where a declaration of another file is: `stdlib:` or the file's path, then
// the range
static void appendOtherFile(StrBuf *out, const SourceFileSet *files,
                            Span span) {
  const SourceFile *file = fileSetGet(files, span.fileId);

  if (file == NULL)
    sb_append(out, "?");
  else if (strcmp(file->name, STDLIB_SOURCE_NAME) == 0)
    sb_append(out, "stdlib");
  else
    sb_append(out, file->name);

  sb_append(out, ":");
  appendRange(out, span);
}

// Where the declaration a line refers to is, or its kind when it has no place
static void appendTarget(StrBuf *out, const InfoDef *def, int fileId,
                         const SourceFileSet *files) {
  if (!def->hasPlace)
    sb_append(out, defKindName(def->kind));
  else if (def->nameSpan.fileId == fileId)
    appendRange(out, def->nameSpan);
  else
    appendOtherFile(out, files, def->nameSpan);
}

void typeInfoPrint(StrBuf *out, const TypeInfo *info, int fileId,
                   const char *source, const SourceFileSet *files) {
  size_t room = (size_t)(info->exprCount + info->patCount + info->defCount +
                         info->useCount + 1);
  Line *lines = (Line *)malloc(sizeof(Line) * room);
  int count = 0;

  if (lines == NULL) {
    fprintf(stderr, "Out of memory for the type info output\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; i < info->exprCount; i++) {
    const InfoExpr *expr = &info->exprs[i];

    if (expr->span.fileId == fileId && expr->type != NULL)
      addLine(lines, &count, expr->span, INFO_EXPR, i);
  }

  for (int i = 0; i < info->patCount; i++) {
    const InfoPat *pat = &info->pats[i];

    if (pat->span.fileId == fileId && pat->type != NULL)
      addLine(lines, &count, pat->span, INFO_PAT, i);
  }

  for (int i = 0; i < info->defCount; i++) {
    if (isPrintedDef(&info->defs[i], fileId))
      addLine(lines, &count, info->defs[i].nameSpan, INFO_DEF, i);
  }

  for (int i = 0; i < info->useCount; i++) {
    const InfoUse *use = &info->uses[i];

    const InfoDef *def = &info->defs[use->def];

    if (use->span.fileId == fileId && def->type != NULL)
      addLine(lines, &count, use->span, INFO_USE, i);
  }

  qsort(lines, (size_t)count, sizeof(Line), compareLines);

  for (int i = 0; i < count; i++) {
    int index = lines[i].entry.index;

    switch (lines[i].entry.table) {
    case INFO_EXPR: {
      const InfoExpr *expr = &info->exprs[index];

      appendRange(out, expr->span);
      sb_append(out, " '");
      appendText(out, source, expr->span);
      sb_appendf(out, "' expr : %s\n", typeToString(expr->type));
      break;
    }
    case INFO_DEF: {
      const InfoDef *def = &info->defs[index];

      appendRange(out, def->nameSpan);
      sb_append(out, " '");
      appendText(out, source, def->nameSpan);
      sb_appendf(out, "' def %s whole ", defKindName(def->kind));
      appendRange(out, def->wholeSpan);

      if (def->implements > 0) {
        sb_append(out, " implements ");
        appendTarget(out, &info->defs[def->implements - 1], fileId, files);
      }

      sb_appendf(out, " : %s\n", typeToString(def->type));
      break;
    }
    case INFO_USE: {
      const InfoUse *use = &info->uses[index];

      appendRange(out, use->span);
      sb_append(out, " '");
      appendText(out, source, use->span);
      sb_append(out, "' use ");
      appendTarget(out, &info->defs[use->def], fileId, files);
      sb_append(out, "\n");
      break;
    }
    case INFO_PAT: {
      const InfoPat *pat = &info->pats[index];

      appendRange(out, pat->span);
      sb_append(out, " '");
      appendText(out, source, pat->span);
      sb_appendf(out, "' pat : %s\n", typeToString(pat->type));
      break;
    }
    }
  }

  free(lines);
}
