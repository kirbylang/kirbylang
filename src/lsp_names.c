#include <string.h>

#include "lsp_names.h"
#include "scanner.h"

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
