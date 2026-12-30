#include "type_info.h"

#include <stdio.h>
#include <stdlib.h>

#include "common.h"

void typeInfoInit(TypeInfo *info) { *info = (TypeInfo){0}; }

static unsigned int hashSpan(Span span, int key) {
  unsigned int hash = 2166136261u;
  int parts[] = {span.fileId, span.startOffset, span.endOffset, key};

  for (int i = 0; i < 4; i++) {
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

// The slot for `span` and `key`: the one that holds them, or the empty one to
// put them in
static int findSlot(const SpanIndex *index, Span span, int key) {
  unsigned int mask = (unsigned int)index->slotCount - 1;
  unsigned int slot = hashSpan(span, key) & mask;

  while (index->slots[slot] != 0) {
    int entry = index->slots[slot] - 1;

    if (sameSpan(index->spans[entry], span) && index->keys[entry] == key)
      break;

    slot = (slot + 1) & mask;
  }

  return (int)slot;
}

// The position of the entry with `span` and `key`, or -1
static int indexFind(const SpanIndex *index, Span span, int key) {
  if (index->slotCount == 0)
    return -1;

  return index->slots[findSlot(index, span, key)] - 1;
}

// Makes the slots twice as many, or 32 at first, and puts every entry in
static void growSlots(SpanIndex *index) {
  index->slotCount = index->slotCount == 0 ? 32 : index->slotCount * 2;
  free(index->slots);
  index->slots = (int *)calloc((size_t)index->slotCount, sizeof(int));

  if (index->slots == NULL)
    outOfMemory();

  for (int i = 0; i < index->count; i++)
    index->slots[findSlot(index, index->spans[i], index->keys[i])] = i + 1;
}

// Adds `span` and `key` as the next position
static void indexAdd(SpanIndex *index, Span span, int key) {
  if (index->count == index->capacity) {
    index->capacity = index->capacity == 0 ? 16 : index->capacity * 2;
    index->spans =
        (Span *)realloc(index->spans, sizeof(Span) * (size_t)index->capacity);
    index->keys =
        (int *)realloc(index->keys, sizeof(int) * (size_t)index->capacity);

    if (index->spans == NULL || index->keys == NULL)
      outOfMemory();
  }

  index->spans[index->count] = span;
  index->keys[index->count] = key;
  index->count++;

  // At most half the slots are used, so a search always meets an empty one
  if (index->count * 2 > index->slotCount)
    growSlots(index);
  else
    index->slots[findSlot(index, span, key)] = index->count;
}

static void indexFree(SpanIndex *index) {
  free(index->spans);
  free(index->keys);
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
  int found = indexFind(&info->exprIndex, span, 0);

  if (found >= 0)
    return found;

  info->exprs = (InfoExpr *)growTable(info->exprs, info->exprCount,
                                      &info->exprCapacity, sizeof(InfoExpr));
  info->exprs[info->exprCount] =
      (InfoExpr){.span = span, .type = NULL, .parent = parent};
  indexAdd(&info->exprIndex, span, 0);
  info->exprCount++;

  return info->exprCount - 1;
}

int typeInfoAddPat(TypeInfo *info, Span span, InfoRef parent) {
  int found = indexFind(&info->patIndex, span, 0);

  if (found >= 0)
    return found;

  info->pats = (InfoPat *)growTable(info->pats, info->patCount,
                                    &info->patCapacity, sizeof(InfoPat));
  info->pats[info->patCount] =
      (InfoPat){.span = span, .type = NULL, .parent = parent};
  indexAdd(&info->patIndex, span, 0);
  info->patCount++;

  return info->patCount - 1;
}

int typeInfoAddDef(TypeInfo *info, InfoDef def) {
  int found = indexFind(&info->defIndex, def.nameSpan, 0);

  if (found >= 0) {
    info->defs[found] = def;
    return found;
  }

  info->defs = (InfoDef *)growTable(info->defs, info->defCount,
                                    &info->defCapacity, sizeof(InfoDef));
  info->defs[info->defCount] = def;
  indexAdd(&info->defIndex, def.nameSpan, 0);
  info->defCount++;

  return info->defCount - 1;
}

// Where a built-in type's declaration is kept in `builtinDefs`, or -1
static int builtinSlot(const Type *type) {
  switch (type->kind) {
  case TYPE_UNIT:
    return 0;
  case TYPE_NEVER:
    return 1;
  case TYPE_BOOL:
    return 2;
  case TYPE_STRING:
    return 3;
  case TYPE_NUMBER:
    return type->as.number.kind < NUMBER_KIND_COUNT
               ? 4 + (int)type->as.number.kind
               : -1;
  default:
    return -1;
  }
}

int typeInfoBuiltinDef(TypeInfo *info, Type *type, InternedName name) {
  int slot = builtinSlot(type);

  if (slot < 0)
    return -1;

  if (info->builtinDefs[slot] != 0)
    return info->builtinDefs[slot] - 1;

  info->defs = (InfoDef *)growTable(info->defs, info->defCount,
                                    &info->defCapacity, sizeof(InfoDef));
  info->defs[info->defCount] = (InfoDef){.hasPlace = false,
                                         .kind = DEF_BUILTIN,
                                         .name = name,
                                         .type = type,
                                         .parent = INFO_NO_REF};
  // The index counts entries to give positions, so the def needs one. Lookups
  // use key 0, so a negative key is never found.
  indexAdd(&info->defIndex, (Span){0}, -1 - slot);
  info->builtinDefs[slot] = ++info->defCount;

  return info->defCount - 1;
}

int typeInfoAddUse(TypeInfo *info, Span span, int def, InfoRef parent) {
  InfoUse use = {.span = span, .def = def, .parent = parent};
  int found = indexFind(&info->useIndex, span, def);

  if (found >= 0) {
    info->uses[found] = use;
    return found;
  }

  info->uses = (InfoUse *)growTable(info->uses, info->useCount,
                                    &info->useCapacity, sizeof(InfoUse));
  info->uses[info->useCount] = use;
  indexAdd(&info->useIndex, span, def);
  info->useCount++;

  return info->useCount - 1;
}

int typeInfoAddMember(TypeInfo *info, Span span, InternedName name,
                      InfoRef parent) {
  InfoMember member = {.span = span, .name = name, .parent = parent};
  int found = indexFind(&info->memberIndex, span, 0);

  if (found >= 0) {
    info->members[found] = member;
    return found;
  }

  info->members =
      (InfoMember *)growTable(info->members, info->memberCount,
                              &info->memberCapacity, sizeof(InfoMember));
  info->members[info->memberCount] = member;
  indexAdd(&info->memberIndex, span, 0);
  info->memberCount++;

  return info->memberCount - 1;
}

static void freeMissing(InfoMatch *match) {
  for (int i = 0; i < match->missingCount; i++)
    free(match->missing[i]);

  free(match->missing);
}

int typeInfoAddMatch(TypeInfo *info, InfoMatch match) {
  int found = indexFind(&info->matchIndex, match.span, 0);

  if (found >= 0) {
    freeMissing(&info->matches[found]);
    info->matches[found] = match;
    return found;
  }

  info->matches = (InfoMatch *)growTable(
      info->matches, info->matchCount, &info->matchCapacity, sizeof(InfoMatch));
  info->matches[info->matchCount] = match;
  indexAdd(&info->matchIndex, match.span, 0);
  info->matchCount++;

  return info->matchCount - 1;
}

// Adds a scope that has no entry with `span` and `key` yet
static int addScope(TypeInfo *info, InfoScope scope, int key) {
  info->scopes = (InfoScope *)growTable(
      info->scopes, info->scopeCount, &info->scopeCapacity, sizeof(InfoScope));
  info->scopes[info->scopeCount] = scope;
  indexAdd(&info->scopeIndex, scope.span, key);
  info->scopeCount++;

  return info->scopeCount - 1;
}

int typeInfoTopLevelScope(TypeInfo *info) {
  // Its span is empty, so its key tells it apart from a scope with that span
  int found = indexFind(&info->scopeIndex, (Span){0}, -1);

  return found >= 0 ? found
                    : addScope(info, (InfoScope){.isTopLevel = true}, -1);
}

int typeInfoAddScope(TypeInfo *info, Span span) {
  int found = indexFind(&info->scopeIndex, span, 0);

  return found >= 0 ? found : addScope(info, (InfoScope){.span = span}, 0);
}

void typeInfoAddScopeName(TypeInfo *info, int scope, int def, int visibleFrom) {
  InfoScopeName name = {.scope = scope, .def = def, .visibleFrom = visibleFrom};
  Span span = info->defs[def].nameSpan;
  int found = indexFind(&info->scopeNameIndex, span, scope);

  if (found >= 0) {
    info->scopeNames[found] = name;
    return;
  }

  info->scopeNames = (InfoScopeName *)growTable(
      info->scopeNames, info->scopeNameCount, &info->scopeNameCapacity,
      sizeof(InfoScopeName));
  info->scopeNames[info->scopeNameCount] = name;
  indexAdd(&info->scopeNameIndex, span, scope);
  info->scopeNameCount++;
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
    if (info->defs[info->uses[i].def].type != NULL &&
        holds(info->uses[i].span, fileId, offset))
      return (InfoRef){.table = INFO_USE, .index = i};
  }

  InfoRef smallest = INFO_NO_REF;
  int smallestLength = 0;

  for (int i = 0; i < info->exprCount; i++) {
    const InfoExpr *expr = &info->exprs[i];
    int length = expr->span.endOffset - expr->span.startOffset;

    if ((expr->type != NULL || expr->isBlock) &&
        holds(expr->span, fileId, offset) &&
        (smallest.index == -1 || length < smallestLength)) {
      smallest = (InfoRef){.table = INFO_EXPR, .index = i};
      smallestLength = length;
    }
  }

  for (int i = 0; i < info->patCount; i++) {
    const InfoPat *pat = &info->pats[i];
    int length = pat->span.endOffset - pat->span.startOffset;

    if (pat->type != NULL && holds(pat->span, fileId, offset) &&
        (smallest.index == -1 || length < smallestLength)) {
      smallest = (InfoRef){.table = INFO_PAT, .index = i};
      smallestLength = length;
    }
  }

  return smallest;
}

int typeInfoFindUsesAt(const TypeInfo *info, int fileId, int offset, int *uses,
                       int max) {
  int count = 0;
  Span name = {0};

  for (int i = 0; i < info->useCount && count < max; i++) {
    const InfoUse *use = &info->uses[i];

    // A declaration has a place to go to even when its type is not known
    if (!info->defs[use->def].hasPlace)
      continue;

    if (count == 0 && holds(use->span, fileId, offset))
      name = use->span;
    else if (count == 0 || !sameSpan(use->span, name))
      continue;

    uses[count++] = i;
  }

  return count;
}

// The smallest scope that holds the offset and is longer than `length`, or -1.
// The top level is not one of them.
static int nextScope(const TypeInfo *info, int fileId, int offset, int length) {
  int next = -1;
  int nextLength = 0;

  for (int i = 0; i < info->scopeCount; i++) {
    const InfoScope *scope = &info->scopes[i];
    int scopeLength = scope->span.endOffset - scope->span.startOffset;

    if (!scope->isTopLevel && holds(scope->span, fileId, offset) &&
        scopeLength > length && (next < 0 || scopeLength < nextLength)) {
      next = i;
      nextLength = scopeLength;
    }
  }

  return next;
}

static void visitScope(const TypeInfo *info, int scope, int offset,
                       InfoNameVisitor visit, void *context) {
  for (int i = info->scopeNameCount - 1; i >= 0; i--) {
    const InfoScopeName *name = &info->scopeNames[i];

    if (name->scope == scope &&
        (info->scopes[scope].isTopLevel || name->visibleFrom <= offset))
      visit(info, name->def, context);
  }
}

void typeInfoForEachVisibleName(const TypeInfo *info, int fileId, int offset,
                                InfoNameVisitor visit, void *context) {
  int scope = nextScope(info, fileId, offset, 0);

  while (scope >= 0) {
    Span span = info->scopes[scope].span;

    visitScope(info, scope, offset, visit, context);
    scope = nextScope(info, fileId, offset, span.endOffset - span.startOffset);
  }

  int topLevel = indexFind(&info->scopeIndex, (Span){0}, -1);

  if (topLevel >= 0)
    visitScope(info, topLevel, offset, visit, context);
}

void typeInfoFree(TypeInfo *info) {
  free(info->exprs);
  indexFree(&info->exprIndex);
  free(info->pats);
  indexFree(&info->patIndex);
  free(info->defs);
  indexFree(&info->defIndex);
  free(info->uses);
  indexFree(&info->useIndex);
  free(info->members);
  indexFree(&info->memberIndex);

  for (int i = 0; i < info->matchCount; i++)
    freeMissing(&info->matches[i]);

  free(info->matches);
  indexFree(&info->matchIndex);
  free(info->scopes);
  indexFree(&info->scopeIndex);
  free(info->scopeNames);
  indexFree(&info->scopeNameIndex);
  *info = (TypeInfo){0};
}
