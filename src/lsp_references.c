#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lsp_check_info.h"
#include "lsp_references.h"

typedef struct {
  const char *text;
  int offset;
  bool includeDeclaration;
  LspReferences *references;
  bool found;
} Lookup;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to find references.\n", stderr);
    exit(71);
  }

  return allocated;
}

static bool isNameByte(char byte) {
  return isalnum((unsigned char)byte) || byte == '_';
}

static bool holds(Span span, int fileId, int offset) {
  return span.fileId == fileId && span.startOffset <= offset &&
         offset < span.endOffset;
}

static bool sameSpan(Span a, Span b) {
  return a.fileId == b.fileId && a.startOffset == b.startOffset &&
         a.endOffset == b.endOffset;
}

// The span of the name at `offset`: a declared name, or else a use of one
static bool nameAt(const TypeInfo *info, int fileId, int offset, Span *name) {
  for (int i = 0; i < info->defCount; i++) {
    if (info->defs[i].hasPlace &&
        holds(info->defs[i].nameSpan, fileId, offset)) {
      *name = info->defs[i].nameSpan;
      return true;
    }
  }

  for (int i = 0; i < info->useCount; i++) {
    if (holds(info->uses[i].span, fileId, offset)) {
      *name = info->uses[i].span;
      return true;
    }
  }

  return false;
}

// Marks in `wanted` what the name written at `name` refers to. A shorthand such
// as the `x` of `Point { x }` refers to two declarations.
static void markNamed(const TypeInfo *info, Span name, bool *wanted) {
  for (int i = 0; i < info->defCount; i++) {
    if (info->defs[i].hasPlace && sameSpan(info->defs[i].nameSpan, name))
      wanted[i] = true;
  }

  for (int i = 0; i < info->useCount; i++) {
    if (sameSpan(info->uses[i].span, name))
      wanted[info->uses[i].def] = true;
  }
}

// Adds the trait method each marked method implements, then every method that
// implements a marked one
static void markTraitMethods(const TypeInfo *info, bool *wanted) {
  for (int i = 0; i < info->defCount; i++) {
    if (wanted[i] && info->defs[i].implements > 0)
      wanted[info->defs[i].implements - 1] = true;
  }

  for (int i = 0; i < info->defCount; i++) {
    if (info->defs[i].implements > 0 && wanted[info->defs[i].implements - 1])
      wanted[i] = true;
  }
}

static int compareSpans(const void *a, const void *b) {
  const Span *x = (const Span *)a;
  const Span *y = (const Span *)b;

  if (x->startOffset != y->startOffset)
    return x->startOffset < y->startOffset ? -1 : 1;

  return (x->endOffset > y->endOffset) - (x->endOffset < y->endOffset);
}

static LspTextRange rangeOf(const char *text, Span span) {
  return (LspTextRange){lspTextPositionInLine(text + span.startOffset,
                                              span.startLine, span.startColumn),
                        lspTextPositionInLine(text + span.endOffset,
                                              span.endLine, span.endColumn)};
}

// Writes the places in the file of the marked declarations and their uses
static void collect(const Lookup *lookup, const TypeInfo *info, int fileId,
                    const bool *wanted) {
  size_t room = (size_t)info->defCount + (size_t)info->useCount + 1;
  Span *places = checkAllocated(malloc(sizeof(Span) * room));
  int count = 0;

  for (int i = 0; lookup->includeDeclaration && i < info->defCount; i++) {
    if (wanted[i] && info->defs[i].hasPlace &&
        info->defs[i].nameSpan.fileId == fileId)
      places[count++] = info->defs[i].nameSpan;
  }

  for (int i = 0; i < info->useCount; i++) {
    if (wanted[info->uses[i].def] && info->uses[i].span.fileId == fileId)
      places[count++] = info->uses[i].span;
  }

  qsort(places, (size_t)count, sizeof(Span), compareSpans);

  LspReferences *references = lookup->references;
  references->items =
      checkAllocated(malloc(sizeof(LspTextRange) * (size_t)(count + 1)));

  for (int i = 0; i < count; i++) {
    if (i == 0 || !sameSpan(places[i], places[i - 1]))
      references->items[references->count++] = rangeOf(lookup->text, places[i]);
  }

  free(places);
}

static void find(const TypeInfo *info, int fileId, const SourceFileSet *files,
                 void *context) {
  (void)files;
  Lookup *lookup = context;
  int offset = lookup->offset;
  Span name;

  if (!nameAt(info, fileId, offset, &name)) {
    // The cursor just after a name's last letter is on the name too
    if (offset == 0 || isNameByte(lookup->text[offset]) ||
        !isNameByte(lookup->text[offset - 1]) ||
        !nameAt(info, fileId, offset - 1, &name))
      return;
  }

  bool *wanted =
      checkAllocated(calloc((size_t)info->defCount + 1, sizeof(bool)));

  markNamed(info, name, wanted);
  markTraitMethods(info, wanted);
  collect(lookup, info, fileId, wanted);
  lookup->found = true;

  free(wanted);
}

void lspReferencesFree(LspReferences *references) {
  free(references->items);
  *references = (LspReferences){0};
}

bool lspReferences(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   bool includeDeclaration, LspReferences *references) {
  LspReferences found = {0};
  Lookup lookup = {.text = text,
                   .offset = lspByteOffsetFromPosition(text, position),
                   .includeDeclaration = includeDeclaration,
                   .references = &found};

  lspCheckWithInfo(fileSource, root, path, find, &lookup);

  if (!lookup.found) {
    lspReferencesFree(&found);
    return false;
  }

  *references = found;
  return true;
}
