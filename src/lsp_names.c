#include <ctype.h>
#include <string.h>

#include "lsp_names.h"
#include "scanner.h"
#include "strbuf.h"

bool lspIsIdentifier(const char *name) {
  Scanner scanner;
  initScanner(&scanner, name);
  Token token = scanToken(&scanner);

  return token.type == TOKEN_IDENTIFIER && token.start == name &&
         (size_t)token.length == strlen(name) && strcmp(name, "Self") != 0 &&
         strcmp(name, "_") != 0;
}

char *lspCopyName(InternedName name) {
  StrBuf copy;

  sb_init(&copy);
  sb_appendf(&copy, "%.*s", name.length, internedNameChars(name));
  return copy.data;
}

bool lspIsTopLevel(const TypeInfo *info, int def) {
  for (int i = 0; i < info->scopeNameCount; i++) {
    if (info->scopeNames[i].def == def &&
        info->scopes[info->scopeNames[i].scope].isTopLevel)
      return true;
  }

  return false;
}

bool lspIsValue(DefKind kind) {
  return kind == DEF_VARIABLE || kind == DEF_PARAMETER || kind == DEF_FUNCTION;
}

bool lspIsType(DefKind kind) {
  return kind == DEF_STRUCT || kind == DEF_ENUM || kind == DEF_TRAIT ||
         kind == DEF_TYPE_ALIAS || kind == DEF_GENERIC_PARAM;
}

const InfoDef *lspDefOf(const TypeInfo *info, const Decl *decl) {
  for (int i = 0; decl != NULL && i < info->defCount; i++) {
    const InfoDef *def = &info->defs[i];
    bool fits =
        decl->kind == DECL_VALUE ? lspIsValue(def->kind) : lspIsType(def->kind);

    if (fits && def->hasPlace &&
        def->nameSpan.fileId == decl->nameSpan.fileId &&
        def->nameSpan.startLine == decl->nameSpan.startLine &&
        def->nameSpan.startColumn == decl->nameSpan.startColumn)
      return def;
  }

  return NULL;
}

typedef struct {
  const char *name;
  bool (*fits)(DefKind kind);
  const InfoDef *found;
} LocalSearch;

static void matchLocal(const TypeInfo *info, int def, void *context) {
  LocalSearch *search = context;
  const InfoDef *local = &info->defs[def];

  if (search->found == NULL && search->fits(local->kind) &&
      internedNameEqualsToken(local->name, tokenFromCString(search->name)) &&
      !lspIsTopLevel(info, def))
    search->found = local;
}

const InfoDef *lspFindName(const TypeInfo *info, int fileId,
                           const Module *module, int offset, const char *name,
                           bool (*fits)(DefKind kind)) {
  LocalSearch search = {name, fits, NULL};

  typeInfoForEachVisibleName(info, fileId, offset, matchLocal, &search);

  const DeclKind kinds[] = {DECL_VALUE, DECL_TYPE};

  for (int i = 0; search.found == NULL && module != NULL && i < 2; i++) {
    const InfoDef *def = lspDefOf(info, moduleFindDecl(module, kinds[i], name));

    if (def != NULL && fits(def->kind))
      search.found = def;
  }

  return search.found;
}

Type *lspTypeOfExpression(const TypeInfo *info, int fileId, Span span) {
  for (int i = 0; i < info->exprCount; i++) {
    const Span *other = &info->exprs[i].span;

    if (other->fileId == fileId && other->startOffset == span.startOffset &&
        other->endOffset == span.endOffset)
      return info->exprs[i].type;
  }

  return NULL;
}

Type *lspTypeNamedAt(const TypeInfo *info, int fileId, Span span) {
  for (int i = 0; i < info->useCount; i++) {
    const InfoUse *use = &info->uses[i];

    if (use->span.fileId == fileId &&
        use->span.startOffset == span.startOffset &&
        use->span.endOffset == span.endOffset)
      return info->defs[use->def].type;
  }

  return NULL;
}

const InfoDef *lspParamOf(const TypeInfo *info, int function, int index) {
  const InfoDef *found = NULL;
  int after = -1;

  for (int step = 0; step <= index; step++) {
    found = NULL;

    for (int i = 0; i < info->defCount; i++) {
      const InfoDef *def = &info->defs[i];

      if (def->kind == DEF_PARAMETER && def->parent.table == INFO_DEF &&
          def->parent.index == function &&
          !internedNameEqualsToken(def->name, tokenFromCString("self")) &&
          def->nameSpan.startOffset > after &&
          (found == NULL ||
           def->nameSpan.startOffset < found->nameSpan.startOffset))
        found = def;
    }

    if (found == NULL)
      return NULL;

    after = found->nameSpan.startOffset;
  }

  return found;
}

// Whether `def` declares a name that a variable can clash with
static bool isPlainName(const InfoDef *def) {
  switch (def->kind) {
  case DEF_VARIABLE:
  case DEF_PARAMETER:
  case DEF_FUNCTION:
  case DEF_STRUCT:
  case DEF_ENUM:
  case DEF_TRAIT:
  case DEF_TYPE_ALIAS:
  case DEF_GENERIC_PARAM:
    return true;
  case DEF_VARIANT:
  case DEF_FIELD:
  case DEF_METHOD:
  case DEF_BUILTIN:
    return false;
  }

  return false;
}

// Whether the name of `def`, without its module, is `name`
static bool isNamed(const InfoDef *def, const char *name) {
  const char *chars = internedNameChars(def->name);
  int length = (int)strlen(name);
  int start = def->name.length - length;

  return isPlainName(def) && start >= 0 &&
         memcmp(chars + start, name, (size_t)length) == 0 &&
         (start == 0 || chars[start - 1] == ':');
}

static bool isTaken(const TypeInfo *info, int fileId, const Module *module,
                    int start, int end, const char *name) {
  for (int i = 0; i < info->defCount; i++) {
    const InfoDef *def = &info->defs[i];

    if (def->nameSpan.fileId == fileId && def->nameSpan.startOffset >= start &&
        def->nameSpan.startOffset < end && isNamed(def, name))
      return true;
  }

  return moduleFindDecl(module, DECL_VALUE, name) != NULL ||
         moduleFindDecl(module, DECL_TYPE, name) != NULL;
}

char *lspFreeName(const TypeInfo *info, int fileId, const Module *module,
                  int start, int end, const char *name) {
  StrBuf candidate;

  sb_init(&candidate);
  sb_append(&candidate, name);

  for (int number = 2;
       isTaken(info, fileId, module, start, end, candidate.data); number++) {
    candidate.len = 0;
    sb_appendf(&candidate, "%s%d", name, number);
  }

  return candidate.data;
}

// The position of the declaration that the name ending at `name.end` refers to,
// or -1
static int defOfName(const TypeInfo *info, int fileId, LspByteRange name) {
  for (int i = 0; name.end > name.start && i < info->useCount; i++) {
    const Span *span = &info->uses[i].span;

    if (span->fileId == fileId && span->endOffset == name.end)
      return info->uses[i].def;
  }

  return -1;
}

// The parameter that the selected argument is for, or NULL
static const InfoDef *paramOfSelection(const LspNameSources *names,
                                       const TypeInfo *info, int fileId) {
  int function = defOfName(info, fileId, names->argumentOf);
  int object = defOfName(info, fileId, names->argumentObject);
  // The value is the first argument of `Priced.price(tea)`
  bool isTraitCall = object >= 0 && info->defs[object].kind == DEF_TRAIT;
  int index = names->argument - (isTraitCall ? 1 : 0);

  return function >= 0 && index >= 0 ? lspParamOf(info, function, index) : NULL;
}

// Replaces `out` with a name, without the path of a module or the `@` of a
// native. False when it can't name a variable.
static bool takeName(StrBuf *out, const char *name, int length) {
  int start = length;

  while (start > 0 && name[start - 1] != ':' && name[start - 1] != '@')
    start--;

  out->len = 0;
  sb_append_bytes(out, name + start, (size_t)(length - start));
  return lspIsIdentifier(out->data);
}

// As takeName(), with `LineItem` written as `line_item`
static bool takeTypeName(StrBuf *out, const Type *type) {
  InternedName name = typeDeclaredName(type);
  const char *chars = internedNameChars(name);
  StrBuf snake;

  sb_init(&snake);

  for (int i = 0; i < name.length; i++) {
    bool startsWord = i > 0 && isupper((unsigned char)chars[i]) &&
                      (islower((unsigned char)chars[i - 1]) ||
                       isdigit((unsigned char)chars[i - 1]));
    char lower = (char)tolower((unsigned char)chars[i]);

    if (startsWord)
      sb_append(&snake, "_");

    sb_append_bytes(&snake, &lower, 1);
  }

  bool taken = takeName(out, snake.data, (int)snake.len);

  sb_free(&snake);
  return taken;
}

char *lspNameFor(const char *text, const LspSelection *selection,
                 const TypeInfo *info, int fileId, const Type *type) {
  const LspNameSources *names = &selection->names;
  const InfoDef *param = paramOfSelection(names, info, fileId);
  LspByteRange called = names->called;
  LspByteRange field = names->field;
  StrBuf name;

  sb_init(&name);

  if (param != NULL &&
      takeName(&name, internedNameChars(param->name), param->name.length))
    return name.data;

  if (takeName(&name, text + called.start, called.end - called.start) &&
      strcmp(name.data, "new") != 0)
    return name.data;

  if (typeIsDeclared(type) && takeTypeName(&name, type))
    return name.data;

  if (!takeName(&name, text + field.start, field.end - field.start))
    takeName(&name, "value", (int)strlen("value"));

  return name.data;
}
