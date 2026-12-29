#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_check_info.h"
#include "lsp_completion.h"
#include "lsp_cursor.h"
#include "lsp_type_text.h"
#include "typecheck.h"

// A file with another text, over the files as they are
typedef struct {
  const FileSource *under;
  const char *path;
  const char *text;
} Overlay;

typedef struct {
  const LspCursor *cursor;
  LspCompletions *completions;
} Request;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to complete a name.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

static char *copyOf(const char *chars, size_t length) {
  char *copy = checkAllocated(malloc(length + 1));

  memcpy(copy, chars, length);
  copy[length] = '\0';
  return copy;
}

static char *overlayRead(void *data, const char *path) {
  Overlay *overlay = data;

  return strcmp(path, overlay->path) == 0
             ? copyOf(overlay->text, strlen(overlay->text))
             : fileSourceRead(overlay->under, path);
}

static bool overlayExists(void *data, const char *path) {
  Overlay *overlay = data;

  return strcmp(path, overlay->path) == 0 ||
         fileSourceExists(overlay->under, path);
}

static char **overlayList(void *data, const char *folder, int *count) {
  return fileSourceList(((Overlay *)data)->under, folder, count);
}

static void addCompletion(LspCompletions *completions, const char *name,
                          int length, LspCompletionKind kind, Type *type) {
  if (completions->count == completions->capacity) {
    completions->capacity =
        completions->capacity == 0 ? 16 : completions->capacity * 2;
    completions->items = checkAllocated(
        realloc(completions->items,
                sizeof(LspCompletion) * (size_t)completions->capacity));
  }

  StrBuf detail;
  sb_init(&detail);
  sb_append(&detail, typeToString(type));
  lspHideUnknownTypes(&detail);

  completions->items[completions->count++] =
      (LspCompletion){.label = copyOf(name, (size_t)length),
                      .kind = kind,
                      .detail = detail.data};
}

static void addMember(InternedName name, const Member *member, void *context) {
  addCompletion(context, internedNameChars(name), name.length,
                member->source == MEMBER_OF_FIELD ? LSP_COMPLETION_FIELD
                                                  : LSP_COMPLETION_METHOD,
                member->type);
}

// The type of the expression at `span` of the file `fileId`, or NULL
static Type *typeOfExpression(const TypeInfo *info, int fileId, Span span) {
  for (int i = 0; i < info->exprCount; i++) {
    const Span *other = &info->exprs[i].span;

    if (other->fileId == fileId && other->startOffset == span.startOffset &&
        other->endOffset == span.endOffset)
      return info->exprs[i].type;
  }

  return NULL;
}

// The type that the name at `span` of the file `fileId` refers to, or NULL
static Type *typeNamedAt(const TypeInfo *info, int fileId, Span span) {
  for (int i = 0; i < info->useCount; i++) {
    const InfoUse *use = &info->uses[i];

    if (use->span.fileId == fileId &&
        use->span.startOffset == span.startOffset &&
        use->span.endOffset == span.endOffset)
      return info->defs[use->def].type;
  }

  return NULL;
}

// The type whose private members can be used at the cursor, or NULL
static const Type *insideImplOf(const Request *request, const TypeInfo *info,
                                int fileId) {
  Span target = request->cursor->implTarget;
  Type *type = target.endOffset > target.startOffset
                   ? typeNamedAt(info, fileId, target)
                   : NULL;

  return type != NULL && typeIsDeclared(type) ? typeDeclaration(type) : type;
}

static void addMembers(const Request *request, const TypeInfo *info,
                       int fileId) {
  Type *receiver = typeOfExpression(info, fileId, request->cursor->receiver);

  if (receiver == NULL)
    return;

  for (int i = 0; receiver->kind == TYPE_TUPLE && i < receiver->as.tuple.count;
       i++) {
    char position[16];
    int length = snprintf(position, sizeof(position), "%d", i);

    addCompletion(request->completions, position, length, LSP_COMPLETION_FIELD,
                  receiver->as.tuple.itemTypes[i]);
  }

  typchkForEachMember(typchkSessionEnv(), receiver,
                      insideImplOf(request, info, fileId), addMember,
                      request->completions);
}

// Fills in the suggestions. The types are only valid while the check's session
// is open, so their text is made here.
static void collect(const TypeInfo *info, int fileId,
                    const SourceFileSet *files, void *context) {
  (void)files;
  const Request *request = context;

  switch (request->cursor->place) {
  case CURSOR_NOTHING:
    break;
  case CURSOR_MEMBER:
    addMembers(request, info, fileId);
    break;
  }
}

// The part of line `line` of `text` from the byte offset `start` to `end`
static LspTextRange rangeInLine(const char *text, int line, int start,
                                int end) {
  int lineStart = start;

  while (lineStart > 0 && text[lineStart - 1] != '\n')
    lineStart--;

  return (LspTextRange){
      lspTextPositionInLine(text + start, line, start - lineStart),
      lspTextPositionInLine(text + end, line, end - lineStart)};
}

LspCompletions lspComplete(const FileSource *fileSource, const char *root,
                           const char *path, const char *text,
                           LspTextPosition position) {
  int offset = lspByteOffsetFromPosition(text, position);
  LspCursor cursor = lspCursorAt(fileSource, root, text, offset);
  LspCompletions completions = {
      .typed = rangeInLine(text, position.line, cursor.wordStart, offset),
      .word =
          rangeInLine(text, position.line, cursor.wordStart, cursor.wordEnd)};

  if (cursor.place != CURSOR_NOTHING) {
    Overlay overlay = {fileSource, path, cursor.marked};
    FileSource marked = {overlayRead, overlayExists, &overlay, overlayList};
    Request request = {&cursor, &completions};

    lspCheckWithInfo(&marked, root, path, collect, &request);
  }

  lspCursorFree(&cursor);
  return completions;
}

void lspCompletionsFree(LspCompletions *completions) {
  for (int i = 0; i < completions->count; i++) {
    free(completions->items[i].label);
    free(completions->items[i].detail);
  }

  free(completions->items);
  *completions = (LspCompletions){0};
}
