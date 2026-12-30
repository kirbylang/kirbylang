#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_check_info.h"
#include "lsp_signature.h"
#include "lsp_type_text.h"
#include "scanner.h"
#include "strbuf.h"
#include "types.h"

typedef struct {
  Token *items;
  int count;
  int capacity;
} Tokens;

// The call around the cursor, as byte offsets in the text
typedef struct {
  const char *text;
  // The last name of what is called, such as `push` in `teas.push(`, or an
  // empty one when a value is called, as in `makers[0](`
  int nameStart;
  // The end of what is called
  int calleeEnd;
  // The trait of `Priced.price(tea)`, or an empty one
  int traitStart;
  int traitEnd;
  int commas;
} Call;

typedef struct {
  const Call *call;
  LspSignature *signature;
  bool found;
} Request;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to show a signature.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

// The tokens that start before the byte `offset`
static Tokens tokensBefore(const char *text, int offset) {
  Tokens tokens = {0};
  Scanner scanner;

  initScanner(&scanner, text);

  for (Token token = scanToken(&scanner);
       token.type != TOKEN_EOF && token.start - text < offset;
       token = scanToken(&scanner)) {
    if (tokens.count == tokens.capacity) {
      tokens.capacity = tokens.capacity == 0 ? 256 : tokens.capacity * 2;
      tokens.items = checkAllocated(
          realloc(tokens.items, sizeof(Token) * (size_t)tokens.capacity));
    }

    tokens.items[tokens.count++] = token;
  }

  return tokens;
}

// Whether the cursor at `offset` is in the text of a string
static bool isInString(const char *text, const Token *last, int offset) {
  bool isText =
      last->type == TOKEN_STRING || last->type == TOKEN_INTERP_STRING ||
      last->type == TOKEN_INTERP_START || last->type == TOKEN_INTERP_MIDDLE ||
      last->type == TOKEN_INTERP_END;

  // A string that is not closed is an error to the scanner
  return (isText && offset < last->start - text + last->length) ||
         (last->type == TOKEN_ERROR && offset > last->start - text);
}

// The position of the bracket that the one at `close` closes, or -1
static int openingOf(const Tokens *tokens, int close) {
  int depth = 0;

  for (int i = close; i >= 0; i--) {
    switch (tokens->items[i].type) {
    case TOKEN_RIGHT_PAREN:
    case TOKEN_RIGHT_BRACKET:
    case TOKEN_RIGHT_BRACE:
    case TOKEN_INTERP_END:
      depth++;
      break;
    case TOKEN_LEFT_PAREN:
    case TOKEN_LEFT_BRACKET:
    case TOKEN_LEFT_BRACE:
    case TOKEN_INTERP_START:
      depth--;

      if (depth == 0)
        return i;

      break;
    default:
      break;
    }
  }

  return -1;
}

static bool isAt(const Tokens *tokens, int index, TokenType type) {
  return index >= 0 && tokens->items[index].type == type;
}

// Fills in the call whose `(` is at `open`. False when it is not a call, as in
// `if (` or `fun total(`.
static bool readCallee(const char *text, const Tokens *tokens, int open,
                       Call *call) {
  int last = open - 1;

  if (isAt(tokens, last, TOKEN_RIGHT_PAREN) ||
      isAt(tokens, last, TOKEN_RIGHT_BRACKET)) {
    call->calleeEnd = (int)(tokens->items[last].start - text) + 1;
    call->nameStart = call->calleeEnd;
    return true;
  }

  if (!isAt(tokens, last, TOKEN_IDENTIFIER) ||
      isAt(tokens, last - 1, TOKEN_FUN))
    return false;

  call->nameStart = (int)(tokens->items[last].start - text);
  call->calleeEnd = call->nameStart + tokens->items[last].length;

  // `Priced.price(` or `Source::[i64].next(`
  int object = last - 2;

  if (!isAt(tokens, last - 1, TOKEN_DOT))
    return true;

  if (isAt(tokens, object, TOKEN_RIGHT_BRACKET))
    object = openingOf(tokens, object) - 2;

  if (isAt(tokens, object, TOKEN_IDENTIFIER)) {
    call->traitStart = (int)(tokens->items[object].start - text);
    call->traitEnd = call->traitStart + tokens->items[object].length;
  }

  return true;
}

// Finds the innermost call that is open after the last of the tokens
static bool findCall(const char *text, const Tokens *tokens, Call *call) {
  *call = (Call){.text = text};

  for (int i = tokens->count - 1; i >= 0; i--) {
    switch (tokens->items[i].type) {
    case TOKEN_COMMA:
      call->commas++;
      break;
    case TOKEN_RIGHT_PAREN:
    case TOKEN_RIGHT_BRACKET:
    case TOKEN_RIGHT_BRACE:
    case TOKEN_INTERP_END:
      i = openingOf(tokens, i);

      if (i < 0)
        return false;

      break;
    case TOKEN_LEFT_PAREN:
      if (readCallee(text, tokens, i, call))
        return true;

      call->commas = 0;
      break;
    case TOKEN_LEFT_BRACKET:
      call->commas = 0;
      break;
    // The body of a function, a literal, or a value in a string
    case TOKEN_LEFT_BRACE:
    case TOKEN_INTERP_START:
    case TOKEN_INTERP_MIDDLE:
      return false;
    default:
      break;
    }
  }

  return false;
}

// The type of what is called: that of the longest expression that ends where
// the call's `(` is, such as `teas.push`. NULL when it has none.
static Type *calleeType(const TypeInfo *info, int fileId, int end) {
  const InfoExpr *longest = NULL;

  for (int i = 0; i < info->exprCount; i++) {
    const InfoExpr *expr = &info->exprs[i];

    if (expr->span.fileId == fileId && expr->span.endOffset == end &&
        (longest == NULL || expr->span.startOffset < longest->span.startOffset))
      longest = expr;
  }

  return longest != NULL ? longest->type : NULL;
}

// The position of the declaration that the name ending at `end` refers to, or
// -1
static int defOfNameAt(const TypeInfo *info, int fileId, int end) {
  for (int i = 0; i < info->useCount; i++) {
    if (info->uses[i].span.fileId == fileId &&
        info->uses[i].span.endOffset == end)
      return info->uses[i].def;
  }

  return -1;
}

// The declaration of parameter `index` of the function at position `function`,
// counting without `self`, or NULL
static const InfoDef *paramOf(const TypeInfo *info, int function, int index) {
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

// `type` when all of it is known, or else the declared one
static Type *shownType(Type *type, Type *declared) {
  bool isKnown = type != NULL && typeIsFullyKnown(type);

  return isKnown || declared == NULL ? type : declared;
}

typedef struct {
  StrBuf label;
  LspSignature *signature;
} Builder;

static void beginParam(Builder *builder) {
  LspSignature *signature = builder->signature;

  if (signature->paramCount > 0)
    sb_append(&builder->label, ", ");

  signature->params = checkAllocated(
      realloc(signature->params,
              sizeof(LspSignatureParam) * (size_t)(signature->paramCount + 1)));
  signature->params[signature->paramCount].start = (int)builder->label.len;
}

static void appendType(Builder *builder, Type *type) {
  StrBuf text;

  sb_init(&text);
  sb_append(&text, type != NULL ? typeToString(type) : "_");
  lspHideUnknownTypes(&text);
  sb_append(&builder->label, text.data);
  sb_free(&text);
}

static void endParam(Builder *builder) {
  LspSignature *signature = builder->signature;

  signature->params[signature->paramCount++].end = (int)builder->label.len;
}

// The values of a variant, as in `Round(f64)`
static void appendVariant(Builder *builder, const TypeInfo *info,
                          const InfoDef *def) {
  const InfoDef *parent = &info->defs[def->parent.index];
  const VariantValues *values =
      typeEnumVariantValues(parent->type, internedNameToToken(def->name));

  for (int i = 0; values != NULL && i < values->count; i++) {
    beginParam(builder);
    appendType(builder, values->types[i]);
    endParam(builder);
  }

  sb_append(&builder->label, ")");
}

static void appendFunction(Builder *builder, const TypeInfo *info, int def,
                           const Type *type, bool isTraitCall) {
  const Type *declared = def >= 0 ? info->defs[def].type : NULL;
  int count = type->as.function.paramCount;

  if (declared != NULL &&
      (declared->kind != TYPE_FN || declared->as.function.paramCount != count))
    declared = NULL;

  // The value is the first argument of `Priced.price(tea)`
  if (isTraitCall) {
    beginParam(builder);
    sb_append(&builder->label, "self");
    endParam(builder);
  }

  for (int i = 0; i < count; i++) {
    const InfoDef *param = def >= 0 ? paramOf(info, def, i) : NULL;

    beginParam(builder);

    if (param != NULL)
      sb_appendf(&builder->label, "%.*s: ", param->name.length,
                 internedNameChars(param->name));

    appendType(builder,
               shownType(type->as.function.paramTypes[i],
                         declared != NULL ? declared->as.function.paramTypes[i]
                                          : NULL));
    endParam(builder);
  }

  sb_append(&builder->label, "): ");
  appendType(
      builder,
      shownType(type->as.function.returnType,
                declared != NULL ? declared->as.function.returnType : NULL));
}

// Makes the text. The types are only valid while the check's session is open.
static void build(const TypeInfo *info, int fileId, const SourceFileSet *files,
                  void *context) {
  (void)files;
  Request *request = context;
  const Call *call = request->call;
  bool hasName = call->nameStart < call->calleeEnd;
  int def = hasName ? defOfNameAt(info, fileId, call->calleeEnd) : -1;
  bool isVariant = def >= 0 && info->defs[def].kind == DEF_VARIANT;
  Type *type = calleeType(info, fileId, call->calleeEnd);

  if ((type == NULL || type->kind != TYPE_FN) && def >= 0)
    type = info->defs[def].type;

  if (!isVariant && (type == NULL || type->kind != TYPE_FN))
    return;

  int trait = call->traitEnd > call->traitStart
                  ? defOfNameAt(info, fileId, call->traitEnd)
                  : -1;
  Builder builder = {.signature = request->signature};

  sb_init(&builder.label);
  sb_appendf(&builder.label, "%.*s(", call->calleeEnd - call->nameStart,
             call->text + call->nameStart);

  if (isVariant)
    appendVariant(&builder, info, &info->defs[def]);
  else
    appendFunction(&builder, info, def, type,
                   trait >= 0 && info->defs[trait].kind == DEF_TRAIT);

  request->signature->label = builder.label.data;
  request->signature->active = call->commas;
  request->found = true;
}

bool lspSignature(const LspSignatureQuery *query, LspSignature *signature) {
  int offset = lspByteOffsetFromPosition(query->text, query->position);
  Tokens tokens = tokensBefore(query->text, offset);
  Call call;
  bool isCall =
      tokens.count > 0 &&
      (query->insideStrings ||
       !isInString(query->text, &tokens.items[tokens.count - 1], offset)) &&
      findCall(query->text, &tokens, &call);

  free(tokens.items);
  *signature = (LspSignature){0};

  if (!isCall)
    return false;

  Request request = {.call = &call, .signature = signature};

  lspCheckWithInfo(query->fileSource, query->root, query->path, build,
                   &request);
  return request.found;
}

void lspSignatureFree(LspSignature *signature) {
  free(signature->label);
  free(signature->params);
  *signature = (LspSignature){0};
}
