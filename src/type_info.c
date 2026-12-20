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
static int findSlot(const TypeInfo *info, Span span) {
  unsigned int mask = (unsigned int)info->exprSlotCount - 1;
  unsigned int slot = hashSpan(span) & mask;

  while (info->exprSlots[slot] != 0 &&
         !sameSpan(info->exprs[info->exprSlots[slot] - 1].span, span))
    slot = (slot + 1) & mask;

  return (int)slot;
}

// Makes the slots twice as many, or 32 at first, and puts every entry in
static void growSlots(TypeInfo *info) {
  info->exprSlotCount = info->exprSlotCount == 0 ? 32 : info->exprSlotCount * 2;
  free(info->exprSlots);
  info->exprSlots = (int *)calloc((size_t)info->exprSlotCount, sizeof(int));

  if (info->exprSlots == NULL)
    outOfMemory();

  for (int i = 0; i < info->exprCount; i++)
    info->exprSlots[findSlot(info, info->exprs[i].span)] = i + 1;
}

int typeInfoAddExpr(TypeInfo *info, Span span, int parent) {
  if (info->exprSlotCount > 0) {
    int found = info->exprSlots[findSlot(info, span)];

    if (found != 0)
      return found - 1;
  }

  if (info->exprCount == info->exprCapacity) {
    info->exprCapacity = info->exprCapacity == 0 ? 16 : info->exprCapacity * 2;
    info->exprs = (InfoExpr *)realloc(
        info->exprs, sizeof(InfoExpr) * (size_t)info->exprCapacity);

    if (info->exprs == NULL)
      outOfMemory();
  }

  info->exprs[info->exprCount] =
      (InfoExpr){.span = span, .type = NULL, .parent = parent};
  info->exprCount++;

  // At most half the slots are used, so a search always meets an empty one
  if (info->exprCount * 2 > info->exprSlotCount)
    growSlots(info);
  else
    info->exprSlots[findSlot(info, span)] = info->exprCount;

  return info->exprCount - 1;
}

void typeInfoFree(TypeInfo *info) {
  free(info->exprs);
  free(info->exprSlots);
  free(info->pats);
  free(info->defs);
  free(info->uses);
  *info = (TypeInfo){0};
}
