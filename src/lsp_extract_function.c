#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_extract_function.h"
#include "lsp_names.h"
#include "scanner.h"
#include "typecheck.h"

// A variable that the statements share with the code around them
typedef struct {
  const InfoDef *def;
  // Declared before the statements
  bool isOuter;
  bool isParameter;
  bool isReturned;
  bool isAssignedAfter;
} Shared;

typedef struct {
  const char *text;
  const LspSelection *selection;
  const TypeInfo *info;
  int fileId;
  const char *prefix;
  // The statements use `self`
  bool usesSelf;
  // The type of the value that the statements end with. NULL when there is none
  // or it is `unit`, which nothing needs.
  Type *valueType;
  // In the order they are declared
  Shared *shared;
  int sharedCount;
  int returnedCount;
} Extraction;

static bool contains(LspByteRange range, int offset) {
  return offset >= range.start && offset < range.end;
}

static bool isEmpty(LspByteRange range) { return range.end <= range.start; }

static bool isBlank(char c) { return c == ' ' || c == '\t'; }

static int compareShared(const void *a, const void *b) {
  return ((const Shared *)a)->def->nameSpan.startOffset -
         ((const Shared *)b)->def->nameSpan.startOffset;
}

static bool isAssignment(const Extraction *extraction, int offset) {
  const LspByteRanges *names = &extraction->selection->assignedNames;

  for (int i = 0; i < names->count; i++) {
    if (names->items[i].start == offset)
      return true;
  }

  return false;
}

// Whether a lambda or a local function uses, at `offset`, a variable declared
// outside of it at `declared`
static bool isCaptured(const Extraction *extraction, int declared, int offset) {
  const LspByteRanges *functions = &extraction->selection->localFunctions;

  for (int i = 0; i < functions->count; i++) {
    if (contains(functions->items[i], offset) &&
        !contains(functions->items[i], declared))
      return true;
  }

  return false;
}

// Whether the next pass of a loop around the statements sees a variable
// declared at `declared`
static bool outlivesPass(const Extraction *extraction, int declared) {
  const LspByteRanges *loops = &extraction->selection->statements.loops;

  for (int i = 0; i < loops->count; i++) {
    if (declared < loops->items[i].start)
      return true;
  }

  return false;
}

// Adds the variable at position `def` when the statements share it. False when
// they can't be moved because of it.
static bool addShared(Extraction *extraction, int def) {
  const TypeInfo *info = extraction->info;
  LspByteRange range = extraction->selection->statements.range;
  Shared shared = {.def = &info->defs[def]};
  int declared = shared.def->nameSpan.startOffset;
  bool isUsedIn = false;
  bool isUsedAfter = false;
  bool isAssigned = false;
  bool isAssignedIn = false;
  bool isInLambda = false;

  shared.isOuter = declared < range.start;

  for (int i = 0; i < info->useCount; i++) {
    int offset = info->uses[i].span.startOffset;

    if (info->uses[i].def != def)
      continue;

    bool isIn = contains(range, offset);
    bool assigns = isAssignment(extraction, offset);

    isUsedIn = isUsedIn || isIn;
    isUsedAfter = isUsedAfter || offset >= range.end;
    isAssigned = isAssigned || assigns;
    isAssignedIn = isAssignedIn || (assigns && isIn);
    shared.isAssignedAfter =
        shared.isAssignedAfter || (assigns && offset >= range.end);
    isInLambda = isInLambda || isCaptured(extraction, declared, offset);
  }

  if (shared.isOuter ? !isUsedIn : !isUsedAfter)
    return true;

  // A lambda shares the variable, and a parameter is a copy
  if (isAssigned && isInLambda)
    return false;

  shared.isParameter = shared.isOuter;
  shared.isReturned =
      !shared.isOuter ||
      (isAssignedIn && (isUsedAfter || outlivesPass(extraction, declared)));

  // Nothing runs after statements that leave the function
  if (extraction->selection->statements.canReturn)
    shared.isReturned = false;

  if (shared.def->type == NULL || !typeIsFullyKnown(shared.def->type))
    return false;

  extraction->shared =
      realloc(extraction->shared,
              sizeof(Shared) * (size_t)(extraction->sharedCount + 1));

  if (extraction->shared == NULL) {
    fputs("Not enough memory to extract a function.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  extraction->shared[extraction->sharedCount++] = shared;
  extraction->returnedCount += shared.isReturned ? 1 : 0;
  return true;
}

static bool isUsedInside(const Extraction *extraction, int def) {
  const TypeInfo *info = extraction->info;
  LspByteRange range = extraction->selection->statements.range;

  for (int i = 0; i < info->useCount; i++) {
    if (info->uses[i].def == def &&
        contains(range, info->uses[i].span.startOffset))
      return true;
  }

  return false;
}

static bool findShared(Extraction *extraction) {
  const TypeInfo *info = extraction->info;
  LspByteRange declaration = extraction->selection->declaration;
  int end = extraction->selection->statements.range.end;

  for (int i = 0; i < info->defCount; i++) {
    const InfoDef *def = &info->defs[i];
    bool isVariable = def->kind == DEF_VARIABLE || def->kind == DEF_PARAMETER ||
                      def->kind == DEF_FUNCTION;

    if (!isVariable || def->nameSpan.fileId != extraction->fileId ||
        !contains(declaration, def->nameSpan.startOffset) ||
        def->nameSpan.startOffset >= end || lspIsTopLevel(info, i))
      continue;

    if (internedNameEqualsToken(def->name, tokenFromCString("self")))
      extraction->usesSelf = isUsedInside(extraction, i);
    else if (!addShared(extraction, i))
      return false;
  }

  if (extraction->sharedCount > 0)
    qsort(extraction->shared, (size_t)extraction->sharedCount, sizeof(Shared),
          compareShared);

  return true;
}

static void appendRange(StrBuf *out, const char *text, LspByteRange range) {
  sb_append_bytes(out, text + range.start, (size_t)(range.end - range.start));
}

static void appendName(StrBuf *out, const InfoDef *def) {
  sb_append_bytes(out, internedNameChars(def->name), (size_t)def->name.length);
}

static Type *typeOfRange(const Extraction *extraction, LspByteRange range) {
  Span span = {.startOffset = range.start, .endOffset = range.end};

  return lspTypeOfExpression(extraction->info, extraction->fileId, span);
}

// Adds the return type. False when it is not known.
static bool appendReturnType(StrBuf *out, const Extraction *extraction) {
  const LspStatements *statements = &extraction->selection->statements;

  if (statements->canReturn && !isEmpty(statements->returnType)) {
    appendRange(out, extraction->text, statements->returnType);
    return true;
  }

  if (statements->canReturn || extraction->valueType != NULL) {
    Type *type = extraction->valueType;

    if (statements->canReturn) {
      Type *function = typeOfRange(extraction, statements->function);

      type = function != NULL && function->kind == TYPE_FN
                 ? function->as.function.returnType
                 : NULL;
    }

    if (type == NULL || !typeIsFullyKnown(type))
      return false;

    sb_append(out, typeToString(type));
    return true;
  }

  if (extraction->returnedCount == 0) {
    sb_append(out, "unit");
    return true;
  }

  const char *separator = extraction->returnedCount > 1 ? "(" : "";

  for (int i = 0; i < extraction->sharedCount; i++) {
    if (!extraction->shared[i].isReturned)
      continue;

    sb_append(out, separator);
    sb_append(out, typeToString(extraction->shared[i].def->type));
    separator = ", ";
  }

  if (extraction->returnedCount > 1)
    sb_append(out, ")");

  return true;
}

// Whether the code `text` has the name that is written at `name` in `source`
static bool mentions(const char *text, const char *source, LspByteRange name) {
  Scanner scanner;

  initScanner(&scanner, text);

  for (Token token = scanToken(&scanner); token.type != TOKEN_EOF;
       token = scanToken(&scanner)) {
    if (token.type == TOKEN_IDENTIFIER &&
        token.length == name.end - name.start &&
        memcmp(token.start, source + name.start, (size_t)token.length) == 0)
      return true;
  }

  return false;
}

// The type parameter named at `name` with its bounds, as in `Item: Display`
static LspByteRange wholeTypeParameter(const char *text, LspByteRange name) {
  int depth = 0;

  for (; text[name.end] != '\0'; name.end++) {
    char c = text[name.end];

    if (depth == 0 && (c == ',' || c == ']'))
      break;

    depth += c == '[' ? 1 : c == ']' ? -1 : 0;
  }

  return name;
}

// Adds the type parameters that `code` or a bound of another added one names
static void appendTypeParameters(StrBuf *out, const Extraction *extraction,
                                 const char *code) {
  const LspByteRanges *names =
      &extraction->selection->statements.typeParameters;
  const char *text = extraction->text;
  bool *isNeeded = calloc((size_t)names->count + 1, sizeof(bool));
  StrBuf mentioned;

  if (isNeeded == NULL) {
    fputs("Not enough memory to extract a function.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  sb_init(&mentioned);
  sb_append(&mentioned, code);

  for (bool changed = true; changed;) {
    changed = false;

    for (int i = 0; i < names->count; i++) {
      if (isNeeded[i] || !mentions(mentioned.data, text, names->items[i]))
        continue;

      isNeeded[i] = true;
      changed = true;
      sb_append(&mentioned, " ");
      appendRange(&mentioned, text, wholeTypeParameter(text, names->items[i]));
    }
  }

  const char *separator = "[";

  for (int i = 0; i < names->count; i++) {
    if (!isNeeded[i])
      continue;

    sb_append(out, separator);
    appendRange(out, text, wholeTypeParameter(text, names->items[i]));
    separator = ", ";
  }

  if (strcmp(separator, ", ") == 0)
    sb_append(out, "]");

  sb_free(&mentioned);
  free(isNeeded);
}

static int lineStartOf(const char *text, int offset) {
  while (offset > 0 && text[offset - 1] != '\n')
    offset--;

  return offset;
}

// The blanks that the line with the byte `offset` starts with
static LspByteRange indentationOf(const char *text, int offset) {
  LspByteRange blanks = {lineStartOf(text, offset), lineStartOf(text, offset)};

  while (isBlank(text[blanks.end]))
    blanks.end++;

  return blanks;
}

// Adds the indentation of the declaration around the statements. A method on
// the line of its `impl` gets that of a method on the next line.
static void appendIndentation(StrBuf *out, const Extraction *extraction) {
  int start = extraction->selection->declaration.start;
  LspByteRange blanks = indentationOf(extraction->text, start);

  appendRange(out, extraction->text, blanks);

  if (extraction->selection->statements.areInMethod && blanks.end != start)
    sb_append(out, "  ");
}

// Adds what a body is indented with in the declaration around the statements
static void appendBodyIndentation(StrBuf *out, const Extraction *extraction) {
  const LspSelection *selection = extraction->selection;
  const char *text = extraction->text;
  int first = selection->statements.firstStatement;
  LspByteRange outer = indentationOf(text, selection->declaration.start);

  if (first >= 0) {
    LspByteRange inner = indentationOf(text, first);

    if (inner.end == first &&
        inner.end - inner.start > outer.end - outer.start) {
      appendRange(out, text, inner);
      return;
    }
  }

  appendIndentation(out, extraction);
  sb_append(out, "  ");
}

// The end of the string that the line at `lineStart` starts in, or `lineStart`
// when it does not
static int endOfStringAt(const char *text, int lineStart) {
  Scanner scanner;

  initScanner(&scanner, text);

  for (Token token = scanToken(&scanner);
       token.type != TOKEN_EOF && token.start - text < lineStart;
       token = scanToken(&scanner)) {
    int end = (int)(token.start - text) + token.length;

    if (end > lineStart)
      return end;
  }

  return lineStart;
}

// Adds the statements, with `indentation` in place of what they have now. A
// line that starts in a string keeps its blanks.
static void appendStatements(StrBuf *out, const Extraction *extraction,
                             const char *indentation) {
  const char *text = extraction->text;
  LspByteRange range = extraction->selection->statements.range;
  LspByteRange old = indentationOf(text, range.start);
  int at = range.start;

  sb_append(out, indentation);

  while (at < range.end) {
    int lineEnd = at;

    while (lineEnd < range.end && text[lineEnd] != '\n')
      lineEnd++;

    bool hasNext = lineEnd < range.end;
    int next = lineEnd + 1;

    sb_append_bytes(out, text + at, (size_t)((hasNext ? next : lineEnd) - at));
    at = next;

    if (!hasNext || endOfStringAt(text, at) > at)
      continue;

    int kept = 0;

    while (kept < old.end - old.start && isBlank(text[at]) &&
           text[at] == text[old.start + kept]) {
      at++;
      kept++;
    }

    if (text[at] != '\n' && text[at] != '\r')
      sb_append(out, indentation);
  }
}

// Adds the variables that are given back, as in `total` or `(total, tip)`
static void appendReturned(StrBuf *out, const Extraction *extraction) {
  const char *separator = extraction->returnedCount > 1 ? "(" : "";

  for (int i = 0; i < extraction->sharedCount; i++) {
    if (!extraction->shared[i].isReturned)
      continue;

    sb_append(out, separator);
    appendName(out, extraction->shared[i].def);
    separator = ", ";
  }

  if (extraction->returnedCount > 1)
    sb_append(out, ")");
}

// Adds the new function. False when its return type is not known.
static bool appendFunction(StrBuf *out, const Extraction *extraction,
                           const char *name) {
  StrBuf signature;
  StrBuf mentioned;
  StrBuf indentation;
  const char *separator = extraction->usesSelf ? ", " : "";

  sb_init(&signature);
  sb_append(&signature, extraction->usesSelf ? "(self" : "(");

  for (int i = 0; i < extraction->sharedCount; i++) {
    const Shared *shared = &extraction->shared[i];

    if (!shared->isParameter)
      continue;

    sb_append(&signature, separator);
    appendName(&signature, shared->def);
    sb_appendf(&signature, ": %s", typeToString(shared->def->type));
    separator = ", ";
  }

  sb_append(&signature, "): ");

  if (!appendReturnType(&signature, extraction)) {
    sb_free(&signature);
    return false;
  }

  sb_init(&mentioned);
  sb_appendf(&mentioned, "%s ", signature.data);
  appendRange(&mentioned, extraction->text,
              extraction->selection->statements.range);
  sb_init(&indentation);
  appendBodyIndentation(&indentation, extraction);

  appendIndentation(out, extraction);
  sb_appendf(out, "fun %s", name);
  appendTypeParameters(out, extraction, mentioned.data);
  sb_appendf(out, "%s {\n", signature.data);
  appendStatements(out, extraction, indentation.data);

  if (extraction->returnedCount > 0) {
    // A `unit` value has no `;` yet
    if (!isEmpty(extraction->selection->statements.value) &&
        out->data[out->len - 1] != '}')
      sb_append(out, ";");

    sb_appendf(out, "\n\n%sreturn ", indentation.data);
    appendReturned(out, extraction);
    sb_append(out, ";");
  }

  sb_append(out, "\n");
  appendIndentation(out, extraction);
  sb_append(out, "}");
  sb_free(&indentation);
  sb_free(&mentioned);
  sb_free(&signature);
  return true;
}

// Adds a new statement's separator from the one before it: a line of its own
// when the selection starts one
static void appendSeparator(StrBuf *out, const Extraction *extraction) {
  int start = extraction->selection->statements.range.start;
  LspByteRange blanks = indentationOf(extraction->text, start);

  if (blanks.end != start) {
    sb_append(out, " ");
    return;
  }

  sb_append(out, "\n");
  appendRange(out, extraction->text, blanks);
}

// Adds what takes the values that are given back, as in `let tip = `. Those of
// several variables that exist already get new names, which `assignments` gives
// back to them.
static void appendTargets(StrBuf *out, StrBuf *assignments,
                          const Extraction *extraction) {
  bool declares = extraction->returnedCount > 1;
  bool isVar = false;

  for (int i = 0; i < extraction->sharedCount; i++) {
    const Shared *shared = &extraction->shared[i];

    if (shared->isReturned && !shared->isOuter) {
      declares = true;
      isVar = isVar || shared->isAssignedAfter;
    }
  }

  if (declares)
    sb_append(out, isVar ? "var " : "let ");

  if (extraction->returnedCount == 1) {
    appendReturned(out, extraction);
    sb_append(out, " = ");
    return;
  }

  LspByteRange declaration = extraction->selection->declaration;
  const char *separator = "(";

  for (int i = 0; i < extraction->sharedCount; i++) {
    const Shared *shared = &extraction->shared[i];

    if (!shared->isReturned)
      continue;

    sb_append(out, separator);
    separator = ", ";

    if (!shared->isOuter) {
      appendName(out, shared->def);
      continue;
    }

    StrBuf wanted;

    sb_init(&wanted);
    sb_append(&wanted, "new_");
    appendName(&wanted, shared->def);

    char *name =
        lspFreeName(extraction->info, extraction->fileId, extraction->prefix,
                    declaration.start, declaration.end, wanted.data);

    sb_append(out, name);
    appendSeparator(assignments, extraction);
    appendName(assignments, shared->def);
    sb_appendf(assignments, " = %s;", name);
    free(name);
    sb_free(&wanted);
  }

  sb_append(out, ") = ");
}

// Adds the call that takes the place of the statements. `nameAt` gets how far
// into it the name is.
static void appendCall(StrBuf *out, const Extraction *extraction,
                       const char *name, int *nameAt) {
  const LspStatements *statements = &extraction->selection->statements;
  bool isValue = extraction->valueType != NULL;
  const char *separator = "";
  StrBuf assignments;

  sb_init(&assignments);

  if (statements->canReturn && !isValue)
    sb_append(out, "return ");
  else if (extraction->returnedCount > 0)
    appendTargets(out, &assignments, extraction);

  if (statements->areInMethod)
    sb_append(out, extraction->usesSelf ? "self." : "Self.");

  *nameAt = (int)out->len;
  sb_appendf(out, "%s(", name);

  for (int i = 0; i < extraction->sharedCount; i++) {
    if (!extraction->shared[i].isParameter)
      continue;

    sb_append(out, separator);
    appendName(out, extraction->shared[i].def);
    separator = ", ";
  }

  sb_append(out, isValue ? ")" : ");");
  sb_append(out, assignments.data);
  sb_free(&assignments);
}

// Where the new function goes: after the declaration, and after a comment that
// follows it on its line
static int placeAfter(const char *text, LspByteRange declaration) {
  int at = declaration.end;

  while (isBlank(text[at]))
    at++;

  if (text[at] != '/' || text[at + 1] != '/')
    return declaration.end;

  while (text[at] != '\n' && text[at] != '\r' && text[at] != '\0')
    at++;

  return at;
}

static bool canMove(const LspStatements *statements) {
  // A `return` would only leave the new function
  bool isLastToRun = statements->alwaysReturn || statements->reachEnd;

  return !statements->leaveLoop && (!statements->canReturn || isLastToRun);
}

typedef struct {
  const char *name;
  bool isTaken;
} MemberSearch;

static void matchMember(InternedName name, const Member *member,
                        void *context) {
  (void)member;
  MemberSearch *search = context;

  if (internedNameEqualsToken(name, tokenFromCString(search->name)))
    search->isTaken = true;
}

// `extracted`, or `extracted2` and up when the type of the `impl` has a member
// called that. The caller frees the result.
static char *freeMethodName(const Extraction *extraction) {
  LspByteRange target = extraction->selection->statements.impl.targetName;
  Span span = {.startOffset = target.start, .endOffset = target.end};
  Type *type = lspTypeNamedAt(extraction->info, extraction->fileId, span);
  const Type *inside =
      type != NULL && typeIsDeclared(type) ? typeDeclaration(type) : type;
  StrBuf name;

  sb_init(&name);
  sb_append(&name, "extracted");

  for (int number = 2; type != NULL; number++) {
    MemberSearch search = {.name = name.data};

    typchkForEachMember(typchkSessionEnv(), type, inside, matchMember, &search);
    typchkForEachStaticMember(typchkSessionEnv(), type, inside, matchMember,
                              &search);

    if (!search.isTaken)
      break;

    name.len = 0;
    sb_appendf(&name, "extracted%d", number);
  }

  return name.data;
}

// Adds the new function where it goes in the text
static void placeFunction(LspByteEdits *edits, const Extraction *extraction,
                          const char *function) {
  const LspSelection *selection = extraction->selection;
  const LspImpl *impl = &selection->statements.impl;
  const char *text = extraction->text;
  bool needsImpl = selection->statements.areInMethod && impl->isOfTrait;
  int place =
      placeAfter(text, needsImpl ? impl->range : selection->declaration);
  StrBuf *out = lspByteEditsAdd(edits, place, place);

  sb_append(out, "\n\n");

  if (needsImpl) {
    sb_append(out, "impl ");
    appendRange(out, text, impl->target);
    sb_append(out, " {\n");
  }

  sb_append(out, function);

  if (needsImpl)
    sb_append(out, "\n}");
}

bool lspExtractFunction(const char *text, const LspSelection *selection,
                        const TypeInfo *info, int fileId, const char *prefix,
                        LspByteEdits *edits, int *nameAt) {
  const LspStatements *statements = &selection->statements;
  Extraction extraction = {.text = text,
                           .selection = selection,
                           .info = info,
                           .fileId = fileId,
                           .prefix = prefix};
  StrBuf function;

  if (!isEmpty(statements->value)) {
    extraction.valueType = typeOfRange(&extraction, statements->value);

    if (extraction.valueType == NULL)
      return false;

    if (extraction.valueType->kind == TYPE_UNIT)
      extraction.valueType = NULL;
  }

  bool isPossible =
      canMove(statements) && findShared(&extraction) &&
      (extraction.valueType == NULL || extraction.returnedCount == 0);
  char *name =
      statements->areInMethod
          ? freeMethodName(&extraction)
          : lspFreeName(info, fileId, prefix, selection->declaration.start,
                        selection->declaration.end, "extracted");

  sb_init(&function);
  isPossible = isPossible && appendFunction(&function, &extraction, name);

  if (isPossible) {
    StrBuf *call =
        lspByteEditsAdd(edits, statements->range.start, statements->range.end);

    appendCall(call, &extraction, name, nameAt);
    *nameAt += statements->range.start;
    placeFunction(edits, &extraction, function.data);
  }

  sb_free(&function);
  free(name);
  free(extraction.shared);
  return isPossible;
}
