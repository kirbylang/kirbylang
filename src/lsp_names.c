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

const char *lspNameInFile(const char *prefix, const InfoDef *def, int *length) {
  const char *chars = internedNameChars(def->name);
  size_t prefixLength = prefix != NULL ? strlen(prefix) : 0;

  *length = def->name.length;

  if (prefixLength > 0 && (size_t)*length > prefixLength + 2 &&
      memcmp(chars, prefix, prefixLength) == 0 &&
      memcmp(chars + prefixLength, "::", 2) == 0) {
    *length -= (int)prefixLength + 2;
    return chars + prefixLength + 2;
  }

  return chars;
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

static bool isNamed(const InfoDef *def, const char *prefix, const char *name) {
  int length;
  const char *inFile = lspNameInFile(prefix, def, &length);

  return isPlainName(def) && (size_t)length == strlen(name) &&
         memcmp(inFile, name, (size_t)length) == 0;
}

static bool isTaken(const TypeInfo *info, int fileId, const char *prefix,
                    int start, int end, const char *name) {
  for (int i = 0; i < info->defCount; i++) {
    const InfoDef *def = &info->defs[i];

    if (def->nameSpan.fileId == fileId && def->nameSpan.startOffset >= start &&
        def->nameSpan.startOffset < end && isNamed(def, prefix, name))
      return true;
  }

  for (int i = 0; i < info->scopeNameCount; i++) {
    const InfoScopeName *visible = &info->scopeNames[i];

    if (info->scopes[visible->scope].isTopLevel &&
        isNamed(&info->defs[visible->def], prefix, name))
      return true;
  }

  return false;
}

char *lspFreeName(const TypeInfo *info, int fileId, const char *prefix,
                  int start, int end, const char *name) {
  StrBuf candidate;

  sb_init(&candidate);
  sb_append(&candidate, name);

  for (int number = 2;
       isTaken(info, fileId, prefix, start, end, candidate.data); number++) {
    candidate.len = 0;
    sb_appendf(&candidate, "%s%d", name, number);
  }

  return candidate.data;
}
