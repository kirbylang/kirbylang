#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "hover_docs.h"
#include "lsp_check_info.h"
#include "lsp_completion.h"
#include "lsp_cursor.h"
#include "lsp_type_text.h"
#include "typecheck.h"

// The standard library is the first file of every check
#define STDLIB_FILE_ID 0

// A file with another text, over the files as they are
typedef struct {
  const FileSource *under;
  const char *path;
  const char *text;
} Overlay;

typedef struct {
  const LspCursor *cursor;
  LspCompletions *completions;
  // Set by the check
  const TypeInfo *info;
  int fileId;
  // The prefix of the file, or NULL
  const char *filePrefix;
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

// Adds a suggestion and returns it, or NULL when there is one with its name.
// Takes ownership of what `detail` holds.
static LspCompletion *addCompletion(LspCompletions *completions,
                                    const char *name, size_t length,
                                    LspCompletionKind kind, StrBuf detail) {
  for (int i = 0; i < completions->count; i++) {
    const char *label = completions->items[i].label;

    if (strlen(label) == length && memcmp(label, name, length) == 0) {
      sb_free(&detail);
      return NULL;
    }
  }

  if (completions->count == completions->capacity) {
    completions->capacity =
        completions->capacity == 0 ? 16 : completions->capacity * 2;
    completions->items = checkAllocated(
        realloc(completions->items,
                sizeof(LspCompletion) * (size_t)completions->capacity));
  }

  if (detail.data != NULL)
    lspHideUnknownTypes(&detail);

  LspCompletion *added = &completions->items[completions->count++];

  *added = (LspCompletion){
      .label = copyOf(name, length), .kind = kind, .detail = detail.data};
  return added;
}

static StrBuf textOf(const char *text) {
  StrBuf out;

  sb_init(&out);
  sb_append(&out, text);
  return out;
}

// Records that a suggestion, which can be NULL, is a function of type `type`
static void markFunction(LspCompletion *added, const Type *type) {
  if (added == NULL)
    return;

  added->isFunction = true;
  added->takesArguments =
      type == NULL || type->kind != TYPE_FN || type->as.function.paramCount > 0;
}

static LspCompletion *addMethod(LspCompletions *completions, InternedName name,
                                Type *type) {
  LspCompletion *added =
      addCompletion(completions, internedNameChars(name), (size_t)name.length,
                    LSP_COMPLETION_METHOD, textOf(typeToString(type)));

  markFunction(added, type);
  return added;
}

static void addMember(InternedName name, const Member *member, void *context) {
  if (member->source == MEMBER_OF_FIELD)
    addCompletion(context, internedNameChars(name), (size_t)name.length,
                  LSP_COMPLETION_FIELD, textOf(typeToString(member->type)));
  else
    addMethod(context, name, member->type);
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

// The type the impl around the cursor is for, or NULL
static Type *implTarget(const Request *request) {
  Span target = request->cursor->implTarget;

  return target.endOffset > target.startOffset
             ? typeNamedAt(request->info, request->fileId, target)
             : NULL;
}

// The type whose private members can be used at the cursor, or NULL
static const Type *insideImplOf(const Request *request) {
  Type *type = implTarget(request);

  return type != NULL && typeIsDeclared(type) ? typeDeclaration(type) : type;
}

// The names that a kind of declaration is one of, or 0
static int namesOfKind(DefKind kind) {
  switch (kind) {
  case DEF_VARIABLE:
  case DEF_PARAMETER:
  case DEF_FUNCTION:
    return CURSOR_VALUES;
  case DEF_STRUCT:
  case DEF_ENUM:
  case DEF_TYPE_ALIAS:
    return CURSOR_TYPES;
  case DEF_TRAIT:
    return CURSOR_TRAITS;
  case DEF_GENERIC_PARAM:
    return CURSOR_TYPE_PARAMS;
  case DEF_VARIANT:
  case DEF_FIELD:
  case DEF_METHOD:
  case DEF_BUILTIN:
    return 0;
  }

  return 0;
}

typedef struct {
  const Request *request;
  const char *name;
  // Which kinds of name to look at
  int names;
  // Position in the info's `defs`, or -1
  int def;
} NameSearch;

// What a name is called in the file at the cursor, where a library's own names
// are written without its prefix
static const char *nameInFile(const Request *request, const InfoDef *def,
                              int *length) {
  const char *chars = internedNameChars(def->name);
  size_t prefix = request->filePrefix != NULL ? strlen(request->filePrefix) : 0;

  *length = def->name.length;

  if (prefix > 0 && (size_t)*length > prefix + 2 &&
      memcmp(chars, request->filePrefix, prefix) == 0 &&
      memcmp(chars + prefix, "::", 2) == 0) {
    *length -= (int)prefix + 2;
    return chars + prefix + 2;
  }

  return chars;
}

static void matchName(const TypeInfo *info, int def, void *context) {
  NameSearch *search = context;
  const InfoDef *found = &info->defs[def];
  size_t wanted = strlen(search->name);
  int length;
  const char *inFile = nameInFile(search->request, found, &length);

  if (search->def >= 0 || (namesOfKind(found->kind) & search->names) == 0)
    return;

  // A library's names can be written with the prefix too
  if (((size_t)length == wanted && memcmp(inFile, search->name, wanted) == 0) ||
      ((size_t)found->name.length == wanted &&
       memcmp(internedNameChars(found->name), search->name, wanted) == 0))
    search->def = def;
}

// The declaration that `name` refers to at the cursor, looking only at the
// kinds in `names`, or NULL
static const InfoDef *findName(const Request *request, const char *name,
                               int names) {
  NameSearch search = {request, name, names, -1};

  typeInfoForEachVisibleName(request->info, request->fileId,
                             request->cursor->wordStart, matchName, &search);
  return search.def >= 0 ? &request->info->defs[search.def] : NULL;
}

// The type or trait called `name` at the cursor, or NULL
static Type *findType(const Request *request, const char *name) {
  if (strcmp(name, "Self") == 0)
    return implTarget(request);

  const InfoDef *def = findName(request, name, CURSOR_TYPES | CURSOR_TRAITS);
  Token token = tokenFromCString(name);

  return def != NULL ? def->type : typchkBuiltinTypeNamed(&token);
}

// The members of a value of type `receiver`
static void addMembers(const Request *request, Type *receiver) {
  for (int i = 0; receiver->kind == TYPE_TUPLE && i < receiver->as.tuple.count;
       i++) {
    char position[16];
    int length = snprintf(position, sizeof(position), "%d", i);

    addCompletion(request->completions, position, (size_t)length,
                  LSP_COMPLETION_FIELD,
                  textOf(typeToString(receiver->as.tuple.itemTypes[i])));
  }

  typchkForEachMember(typchkSessionEnv(), receiver, insideImplOf(request),
                      addMember, request->completions);
}

// What can follow the `.` of a type: its static methods, or for a trait the
// methods of `Trait.method(value)`
static void addStaticMembers(const Request *request, Type *type) {
  if (type->kind != TYPE_TRAIT) {
    typchkForEachStaticMember(typchkSessionEnv(), type, insideImplOf(request),
                              addMember, request->completions);
    return;
  }

  for (int i = 0; i < type->as.trait_.instanceMethodCount; i++) {
    const TypeMember *method = &type->as.trait_.instanceMethods[i];

    LspCompletion *added =
        addMethod(request->completions, method->name, method->type);

    // The value is the first argument
    if (added != NULL)
      added->takesArguments = true;
  }
}

static void addAfterDot(const Request *request) {
  const char *name = request->cursor->before;
  Type *receiver = typeOfExpression(request->info, request->fileId,
                                    request->cursor->receiver);

  if (receiver != NULL) {
    addMembers(request, receiver);
    return;
  }

  // A value hides a type of the same name
  if (name == NULL || findName(request, name, CURSOR_VALUES) != NULL)
    return;

  Type *type = findType(request, name);

  if (type != NULL)
    addStaticMembers(request, type);
}

static void addVariants(const Request *request, Type *type) {
  const EnumData *data = typeEnumData(type);

  for (int i = 0; i < data->variantCount; i++) {
    InternedName name = data->variants[i];
    VariantValues values = {0};
    StrBuf detail;

    if (typeEnumHasValues(type))
      values = *typeEnumVariantValuesAt(type, i);

    bool isNamed = values.names != NULL;

    sb_init(&detail);
    sb_appendf(&detail, "%.*s", name.length, internedNameChars(name));

    for (int j = 0; j < values.count; j++) {
      sb_append(&detail, j > 0 ? ", " : isNamed ? " { " : "(");

      if (isNamed)
        sb_appendf(&detail, "%.*s: ", values.names[j].length,
                   internedNameChars(values.names[j]));

      sb_append(&detail, typeToString(values.types[j]));
    }

    if (values.count > 0)
      sb_append(&detail, isNamed ? " }" : ")");

    addCompletion(request->completions, internedNameChars(name),
                  (size_t)name.length, LSP_COMPLETION_ENUM_MEMBER, detail);
  }
}

static LspCompletionKind kindOf(const InfoDef *def) {
  switch (def->kind) {
  case DEF_FUNCTION:
    return LSP_COMPLETION_FUNCTION;
  case DEF_STRUCT:
  case DEF_TYPE_ALIAS:
    return LSP_COMPLETION_STRUCT;
  case DEF_ENUM:
    return LSP_COMPLETION_ENUM;
  case DEF_TRAIT:
    return LSP_COMPLETION_INTERFACE;
  case DEF_GENERIC_PARAM:
    return LSP_COMPLETION_TYPE_PARAMETER;
  default:
    return LSP_COMPLETION_VARIABLE;
  }
}

// Adds the declaration `def` as `name`
static void addDeclared(const Request *request, const InfoDef *def,
                        const char *name, size_t length) {
  StrBuf detail;

  sb_init(&detail);

  if (namesOfKind(def->kind) == CURSOR_VALUES)
    sb_append(&detail, typeToString(def->type));
  else
    lspAppendDeclaration(&detail, request->info, def);

  LspCompletion *added =
      addCompletion(request->completions, name, length, kindOf(def), detail);

  if (def->kind == DEF_FUNCTION)
    markFunction(added, def->type);

  // A program's own names have no description, even one a library calls
  // `Option`
  if (added != NULL)
    added->isDescribed = def->nameSpan.fileId == STDLIB_FILE_ID &&
                         hoverDocFor(name, (int)length) != NULL;
}

// Adds the prefix that ends at `end`, of which the part from `part` on is what
// the cursor's place still needs
static void addPrefixPart(const Request *request, const char *start,
                          const char *part, const char *end) {
  StrBuf detail;

  sb_init(&detail);
  sb_appendf(&detail, "prefix %.*s", (int)(end - start), start);
  addCompletion(request->completions, part, (size_t)(end - part),
                LSP_COMPLETION_MODULE, detail);
}

// Adds a name that starts with the prefix before the cursor. A longer prefix is
// written one part at a time.
static void addPrefixedName(const TypeInfo *info, int def, void *context) {
  const Request *request = context;
  const InfoDef *found = &info->defs[def];
  const char *prefix = request->cursor->before;
  size_t prefixLength = strlen(prefix);
  size_t length = (size_t)found->name.length;
  const char *chars = internedNameChars(found->name);

  if ((namesOfKind(found->kind) & (int)request->cursor->names) == 0 ||
      length <= prefixLength + 2 || memcmp(chars, prefix, prefixLength) != 0 ||
      memcmp(chars + prefixLength, "::", 2) != 0)
    return;

  const char *rest = chars + prefixLength + 2;
  size_t restLength = length - prefixLength - 2;
  const char *colon = memchr(rest, ':', restLength);

  if (colon == NULL) {
    addDeclared(request, found, rest, restLength);
    return;
  }

  addPrefixPart(request, chars, rest, colon);
}

static void addPrefixedNames(const Request *request) {
  typeInfoForEachVisibleName(request->info, request->fileId,
                             request->cursor->wordStart, addPrefixedName,
                             (void *)request);
}

// Whether the cursor is in the value of the top level variable `def`, which
// can't use its own name. A function inside it can.
static bool isOwnValue(const Request *request, const InfoDef *def) {
  int offset = request->cursor->wordStart;

  return !request->cursor->isInFunction && def->kind == DEF_VARIABLE &&
         def->wholeSpan.fileId == request->fileId &&
         def->wholeSpan.startOffset <= offset &&
         offset < def->wholeSpan.endOffset;
}

static void addVisibleName(const TypeInfo *info, int def, void *context) {
  const Request *request = context;
  const InfoDef *found = &info->defs[def];
  int length;
  const char *name = nameInFile(request, found, &length);
  const char *colon = memchr(name, ':', (size_t)length);
  bool isLength = found->kind == DEF_GENERIC_PARAM && found->type != NULL &&
                  found->type->as.genericParam.isLength;

  if ((namesOfKind(found->kind) & (int)request->cursor->names) == 0 ||
      isLength || isOwnValue(request, found) || (length == 1 && name[0] == '_'))
    return;

  // A library's names are written after its prefix
  if (colon != NULL)
    addPrefixPart(request, name, name, colon);
  else
    addDeclared(request, found, name, (size_t)length);
}

static void addBuiltinType(const Request *request, const char *name) {
  StrBuf detail;

  sb_init(&detail);
  sb_appendf(&detail, "builtin type %s", name);
  addCompletion(request->completions, name, strlen(name), LSP_COMPLETION_STRUCT,
                detail);
}

static void addNames(const Request *request) {
  const LspCursor *cursor = request->cursor;

  if (cursor->before != NULL) {
    addPrefixedNames(request);
    return;
  }

  typeInfoForEachVisibleName(request->info, request->fileId, cursor->wordStart,
                             addVisibleName, (void *)request);

  if (cursor->names & CURSOR_BUILTIN_TYPES) {
    addBuiltinType(request, "bool");
    addBuiltinType(request, "string");
    addBuiltinType(request, "unit");

    for (int i = 0; i < NUMBER_KIND_COUNT; i++)
      addBuiltinType(request, numberKindInfo((NumberKind)i)->name);
  }

  for (int i = 0; i < cursor->keywordCount; i++) {
    const char *keyword = cursor->keywords[i];
    int length = (int)strlen(keyword);
    LspCompletion *added =
        addCompletion(request->completions, keyword, (size_t)length,
                      LSP_COMPLETION_KEYWORD, (StrBuf){0});

    if (added != NULL)
      added->isDescribed = hoverDocFor(keyword, length) != NULL;
  }
}

static void addAfterColons(const Request *request) {
  Type *type = findType(request, request->cursor->before);

  if (type != NULL && typeIsEnum(type))
    addVariants(request, type);

  addPrefixedNames(request);
}

// Adds a field, unless the literal or the pattern has it already
static void addField(const Request *request, InternedName name, Type *type) {
  const LspCursor *cursor = request->cursor;

  for (int i = 0; i < cursor->writtenCount; i++) {
    if (internedNameEqualsToken(name, tokenFromCString(cursor->written[i])))
      return;
  }

  addCompletion(request->completions, internedNameChars(name),
                (size_t)name.length, LSP_COMPLETION_FIELD,
                textOf(typeToString(type)));
}

static void addVariantFields(const Request *request, Type *type) {
  int variant =
      typeEnumVariantIndex(type, tokenFromCString(request->cursor->variant));

  if (variant < 0 || !typeEnumHasValues(type))
    return;

  const VariantValues *values = typeEnumVariantValuesAt(type, variant);

  for (int i = 0; values->names != NULL && i < values->count; i++)
    addField(request, values->names[i], values->types[i]);
}

static void addFields(const Request *request) {
  Type *type = findType(request, request->cursor->before);

  if (type == NULL)
    return;

  if (request->cursor->variant != NULL) {
    if (typeIsEnum(type))
      addVariantFields(request, type);

    return;
  }

  if (type->kind != TYPE_STRUCT)
    return;

  Type *declaration = typeStructDeclaration(type);
  const StructData *data = typeStructData(declaration);
  bool isInside = insideImplOf(request) == declaration;

  for (int i = 0; i < data->fieldCount; i++) {
    Token name = internedNameToToken(data->fields[i].name);

    if (isInside || typeStructFieldIsPublic(type, name))
      addField(request, data->fields[i].name,
               typeStructFieldLookup(type, name));
  }
}

// Fills in the suggestions. The types are only valid while the check's session
// is open, so their text is made here.
static void collect(const TypeInfo *info, int fileId,
                    const SourceFileSet *files, void *context) {
  Request *request = context;

  request->info = info;
  request->fileId = fileId;
  request->filePrefix = fileSetGet(files, fileId)->prefix;

  switch (request->cursor->place) {
  case CURSOR_NOTHING:
    break;
  case CURSOR_MEMBER:
    addAfterDot(request);
    break;
  case CURSOR_VARIANT:
    addAfterColons(request);
    break;
  case CURSOR_NAME:
    addNames(request);
    break;
  case CURSOR_FIELD:
    addFields(request);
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
      .isCalled = cursor.isCalled,
      .typed = rangeInLine(text, position.line, cursor.wordStart, offset),
      .word =
          rangeInLine(text, position.line, cursor.wordStart, cursor.wordEnd)};

  if (cursor.place != CURSOR_NOTHING) {
    Overlay overlay = {fileSource, path, cursor.marked};
    FileSource marked = {overlayRead, overlayExists, &overlay, overlayList};
    Request request = {.cursor = &cursor, .completions = &completions};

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
