#include "type_info.h"

#include <stdio.h>
#include <stdlib.h>

#include "common.h"

void typeInfoInit(TypeInfo *info) { *info = (TypeInfo){0}; }

static unsigned int hashSpan(Span span) {
  unsigned int hash = 2166136261u;
  int parts[] = {span.fileId, span.startOffset, span.endOffset};

  for (int i = 0; i < 3; i++) {
    hash ^= (unsigned int)parts[i];
    hash *= 16777619u;
  }

  return hash;
}

static bool sameSpan(Span a, Span b) {
  return a.fileId == b.fileId && a.startOffset == b.startOffset &&
         a.endOffset == b.endOffset;
}

static void outOfMemory(void) {
  fprintf(stderr, "Out of memory for the type info\n");
  exit(EXIT_CODE_OS_ERR);
}

// The slot for `span`: the one that holds it, or the empty one to put it in
static int findSlot(const SpanIndex *index, Span span) {
  unsigned int mask = (unsigned int)index->slotCount - 1;
  unsigned int slot = hashSpan(span) & mask;

  while (index->slots[slot] != 0 &&
         !sameSpan(index->spans[index->slots[slot] - 1], span))
    slot = (slot + 1) & mask;

  return (int)slot;
}

// The position of the entry with `span`, or -1
static int indexFind(const SpanIndex *index, Span span) {
  if (index->slotCount == 0)
    return -1;

  return index->slots[findSlot(index, span)] - 1;
}

// Makes the slots twice as many, or 32 at first, and puts every entry in
static void growSlots(SpanIndex *index) {
  index->slotCount = index->slotCount == 0 ? 32 : index->slotCount * 2;
  free(index->slots);
  index->slots = (int *)calloc((size_t)index->slotCount, sizeof(int));

  if (index->slots == NULL)
    outOfMemory();

  for (int i = 0; i < index->count; i++)
    index->slots[findSlot(index, index->spans[i])] = i + 1;
}

// Adds `span` as the next position
static void indexAdd(SpanIndex *index, Span span) {
  if (index->count == index->capacity) {
    index->capacity = index->capacity == 0 ? 16 : index->capacity * 2;
    index->spans =
        (Span *)realloc(index->spans, sizeof(Span) * (size_t)index->capacity);

    if (index->spans == NULL)
      outOfMemory();
  }

  index->spans[index->count] = span;
  index->count++;

  // At most half the slots are used, so a search always meets an empty one
  if (index->count * 2 > index->slotCount)
    growSlots(index);
  else
    index->slots[findSlot(index, span)] = index->count;
}

static void indexFree(SpanIndex *index) {
  free(index->spans);
  free(index->slots);
  *index = (SpanIndex){0};
}

// Makes room for one more entry of `size` bytes in a table
static void *growTable(void *table, int count, int *capacity, size_t size) {
  if (count < *capacity)
    return table;

  *capacity = *capacity == 0 ? 16 : *capacity * 2;
  table = realloc(table, size * (size_t)*capacity);

  if (table == NULL)
    outOfMemory();

  return table;
}

int typeInfoAddExpr(TypeInfo *info, Span span, InfoRef parent) {
  int found = indexFind(&info->exprIndex, span);

  if (found >= 0)
    return found;

  info->exprs = (InfoExpr *)growTable(info->exprs, info->exprCount,
                                      &info->exprCapacity, sizeof(InfoExpr));
  info->exprs[info->exprCount] =
      (InfoExpr){.span = span, .type = NULL, .parent = parent};
  indexAdd(&info->exprIndex, span);
  info->exprCount++;

  return info->exprCount - 1;
}

int typeInfoAddDef(TypeInfo *info, InfoDef def) {
  int found = indexFind(&info->defIndex, def.nameSpan);

  if (found >= 0) {
    info->defs[found] = def;
    return found;
  }

  info->defs = (InfoDef *)growTable(info->defs, info->defCount,
                                    &info->defCapacity, sizeof(InfoDef));
  info->defs[info->defCount] = def;
  indexAdd(&info->defIndex, def.nameSpan);
  info->defCount++;

  return info->defCount - 1;
}

int typeInfoAddUse(TypeInfo *info, Span span, int def, InfoRef parent) {
  InfoUse use = {.span = span, .def = def, .parent = parent};
  int found = indexFind(&info->useIndex, span);

  if (found >= 0) {
    info->uses[found] = use;
    return found;
  }

  info->uses = (InfoUse *)growTable(info->uses, info->useCount,
                                    &info->useCapacity, sizeof(InfoUse));
  info->uses[info->useCount] = use;
  indexAdd(&info->useIndex, span);
  info->useCount++;

  return info->useCount - 1;
}

static bool holds(Span span, int fileId, int offset) {
  return span.fileId == fileId && span.startOffset <= offset &&
         offset < span.endOffset;
}

static bool isKnownDef(const InfoDef *def) {
  return def->hasPlace && def->type != NULL;
}

InfoRef typeInfoFindAt(const TypeInfo *info, int fileId, int offset) {
  for (int i = 0; i < info->defCount; i++) {
    if (isKnownDef(&info->defs[i]) &&
        holds(info->defs[i].nameSpan, fileId, offset))
      return (InfoRef){.table = INFO_DEF, .index = i};
  }

  for (int i = 0; i < info->useCount; i++) {
    if (isKnownDef(&info->defs[info->uses[i].def]) &&
        holds(info->uses[i].span, fileId, offset))
      return (InfoRef){.table = INFO_USE, .index = i};
  }

  InfoRef smallest = INFO_NO_REF;
  int smallestLength = 0;

  for (int i = 0; i < info->exprCount; i++) {
    const InfoExpr *expr = &info->exprs[i];
    int length = expr->span.endOffset - expr->span.startOffset;

    if (expr->type != NULL && holds(expr->span, fileId, offset) &&
        (smallest.index == -1 || length < smallestLength)) {
      smallest = (InfoRef){.table = INFO_EXPR, .index = i};
      smallestLength = length;
    }
  }

  return smallest;
}

void typeInfoFree(TypeInfo *info) {
  free(info->exprs);
  indexFree(&info->exprIndex);
  free(info->pats);
  free(info->defs);
  indexFree(&info->defIndex);
  free(info->uses);
  indexFree(&info->useIndex);
  *info = (TypeInfo){0};
}
