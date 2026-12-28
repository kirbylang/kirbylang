#include <stdio.h>
#include <string.h>

#include "common.h"
#include "lexer.h"
#include "namespaces.h"
#include "native.h"
#include "stringset.h"
#include "typecheck.h"

typedef struct {
  const char **items;
  int count;
  int capacity;
} Strings;

typedef struct {
  Token *items;
  int count;
  int capacity;
} Tokens;

static Strings prefixes;
// Full names, which the tokens of renamed declarations point into
static Strings fullNames;
// The full names that the loaded files declare
static StringSet declaredTypes;
static StringSet declaredValues;
// The full names that the library files declare, loaded or not
static StringSet expectedNames;

typedef struct {
  const char *prefix;
  // The generic parameters in scope
  Tokens typeLocals;
  // The variables and parameters in scope
  Tokens valueLocals;
  NamesResult result;
  // Inside a misplaced statement, whose names may be locals of a body
  int unnamed;
} Walker;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fprintf(stderr, "Not enough memory to check the names of a file.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

static void *grow(void *items, int *capacity, size_t itemSize) {
  *capacity = *capacity == 0 ? 8 : *capacity * 2;
  return checkAllocated(realloc(items, itemSize * (size_t)*capacity));
}

static void addString(Strings *strings, const char *string) {
  if (strings->count == strings->capacity) {
    strings->items =
        grow(strings->items, &strings->capacity, sizeof(const char *));
  }

  strings->items[strings->count++] = string;
}

static void addToken(Tokens *tokens, Token token) {
  if (tokens->count == tokens->capacity) {
    tokens->items = grow(tokens->items, &tokens->capacity, sizeof(Token));
  }

  tokens->items[tokens->count++] = token;
}

static bool containsToken(const Tokens *tokens, const Token *token) {
  for (int i = tokens->count - 1; i >= 0; i--) {
    if (tokensEqual(&tokens->items[i], token))
      return true;
  }

  return false;
}

static bool isPrefix(const char *start, int length) {
  for (int i = 0; i < prefixes.count; i++) {
    if ((int)strlen(prefixes.items[i]) == length &&
        memcmp(prefixes.items[i], start, (size_t)length) == 0)
      return true;
  }

  return false;
}

// True if `second` starts where `first` ends
static bool touches(const Token *first, const Token *second) {
  return first->start + first->length == second->start;
}

// True if the identifier at `index` is followed by `::name`, with no spaces
static bool hasNextSegment(const TokenStream *ts, int index) {
  return index + 2 < ts->count &&
         ts->tokens[index + 1].type == TOKEN_COLON_COLON &&
         ts->tokens[index + 2].type == TOKEN_IDENTIFIER &&
         touches(&ts->tokens[index], &ts->tokens[index + 1]) &&
         touches(&ts->tokens[index + 1], &ts->tokens[index + 2]);
}

bool namespacesIsValidPrefix(const char *prefix) {
  TokenStream ts = lex(prefix);
  int index = 0;
  bool valid = ts.tokens[0].type == TOKEN_IDENTIFIER &&
               ts.tokens[0].start == prefix &&
               !tokenTextEquals(&ts.tokens[0], "Self");

  while (valid && hasNextSegment(&ts, index)) {
    index += 2;
  }

  valid = valid && ts.tokens[index + 1].type == TOKEN_EOF &&
          ts.tokens[index].start + ts.tokens[index].length ==
              prefix + strlen(prefix);

  tsFree(&ts);
  return valid;
}

void namespacesAdd(const char *prefix) {
  if (!isPrefix(prefix, (int)strlen(prefix)))
    addString(&prefixes, prefix);
}

void namespacesJoinPaths(TokenStream *ts) {
  if (prefixes.count == 0)
    return;

  int written = 0;

  for (int i = 0; i < ts->count; i++) {
    Token token = ts->tokens[i];
    // The identifier the longest matching prefix ends at
    int prefixEnd = -1;

    if (token.type == TOKEN_IDENTIFIER) {
      for (int end = i; hasNextSegment(ts, end); end += 2) {
        const Token *last = &ts->tokens[end];

        if (isPrefix(token.start,
                     (int)(last->start + last->length - token.start)))
          prefixEnd = end;
      }
    }

    if (prefixEnd != -1) {
      const Token *name = &ts->tokens[prefixEnd + 2];
      token.length = (int)(name->start + name->length - token.start);
      i = prefixEnd + 2;
    }

    ts->tokens[written++] = token;
  }

  ts->count = written;
}

static bool isQualified(const Token *name) {
  for (int i = 0; i + 1 < name->length; i++) {
    if (name->start[i] == ':' && name->start[i + 1] == ':')
      return true;
  }

  return false;
}

// "prefix::name", or "name" when `prefix` is NULL. The caller owns the string.
static char *fullName(const char *prefix, const Token *name) {
  const char *separator = prefix != NULL ? "::" : "";

  if (prefix == NULL)
    prefix = "";

  size_t length = strlen(prefix) + strlen(separator) + (size_t)name->length;
  char *full = checkAllocated(malloc(length + 1));

  snprintf(full, length + 1, "%s%s%.*s", prefix, separator, name->length,
           name->start);
  return full;
}

static void renameTo(Token *name, char *full) {
  addString(&fullNames, full);
  int written = name->length - name->addedLength;

  name->start = full;
  name->length = (int)strlen(full);
  name->addedLength = name->length - written;
}

// Points `name` at the prefix's name, if the prefix declares it in `set`
static bool resolveIn(Walker *w, StringSet *set, Token *name) {
  if (w->prefix == NULL || isQualified(name))
    return false;

  char *full = fullName(w->prefix, name);

  if (!stringSetContains(set, full, (int)strlen(full))) {
    free(full);
    return false;
  }

  renameTo(name, full);
  return true;
}

// True if a library file declares `full` and none loaded so far does
static bool isFromLaterFile(const char *full, int length) {
  return stringSetContains(&expectedNames, full, length) &&
         !stringSetContains(&declaredTypes, full, length) &&
         !stringSetContains(&declaredValues, full, length);
}

// Reports `name` if a later file with the same prefix declares it, and returns
// true if it did. `name` is written with or without the prefix.
static bool reportLaterFileInPrefix(Walker *w, const Token *name) {
  if (w->prefix == NULL)
    return false;

  int prefixLength = (int)strlen(w->prefix);
  Token bare = *name;

  if (isQualified(name)) {
    if (name->length <= prefixLength + 2 ||
        memcmp(name->start, w->prefix, (size_t)prefixLength) != 0)
      return false;

    bare.start += prefixLength + 2;
    bare.length -= prefixLength + 2;

    // The name belongs to a longer prefix
    if (isQualified(&bare))
      return false;
  }

  char *full = fullName(w->prefix, &bare);
  bool later = isFromLaterFile(full, (int)strlen(full));
  free(full);

  if (later) {
    typchkErrorAtTokenFmt((Token *)name,
                          "'%.*s' is declared by a later file under \"%s\". "
                          "List that file first.",
                          bare.length, bare.start, w->prefix);
    w->result = NAMES_INVALID;
  }

  return later;
}

// Reports `name` if a later file declares it, and returns true if it did
static bool reportLaterFile(Walker *w, const Token *name) {
  if (reportLaterFileInPrefix(w, name))
    return true;

  if (!isFromLaterFile(name->start, name->length))
    return false;

  typchkErrorAtTokenFmt((Token *)name,
                        "'%.*s' is declared by a later file. List that file "
                        "first.",
                        name->length, name->start);
  w->result = NAMES_INVALID;
  return true;
}

static bool isNative(const Token *name) {
  for (int i = 0; i < nativeDefinitionCount; i++) {
    if (tokenTextEquals(name, nativeDefinitions[i].name))
      return true;
  }

  return false;
}

// True if `name` is a native, or a loaded file declares it, this one included.
// The standard library's names are only in the type checker's environment.
static bool isDeclared(Token *name) {
  TypeEnv *env = typchkSessionEnv();

  return isNative(name) ||
         stringSetContains(&declaredValues, name->start, name->length) ||
         stringSetContains(&declaredTypes, name->start, name->length) ||
         typchkTypeEnvLookupFunction(env, *name) != NULL ||
         typchkTypeEnvLookupDeclared(env, *name) != NULL ||
         typchkTypeEnvLookupTrait(env, *name) != NULL ||
         typchkTypeEnvLookupAlias(env, *name) != NULL;
}

// True for a name that a type is known by where a value is read
static bool isTypeName(const Token *name) {
  return typchkIsBuiltinTypeName(name) || tokenTextEquals(name, "Self");
}

static bool isTypeNameVariable(const AstNode *node) {
  return node->kind == NODE_VARIABLE && isTypeName(&node->as.variable.name);
}

static void reportUndefined(Walker *w, const Token *name) {
  if (w->unnamed > 0)
    return;

  typchkErrorAtTokenFmt((Token *)name, "Undefined variable '%.*s'.",
                        name->length, name->start);

  if (w->result == NAMES_OK)
    w->result = NAMES_UNDEFINED;
}

static void useType(Walker *w, Token *name) {
  if (!containsToken(&w->typeLocals, name) &&
      !resolveIn(w, &declaredTypes, name))
    reportLaterFile(w, name);
}

// A value position can also name a type, as in `Logger.default()`
static void useValue(Walker *w, Token *name) {
  if (containsToken(&w->valueLocals, name) ||
      containsToken(&w->typeLocals, name))
    return;

  if (resolveIn(w, &declaredValues, name) || resolveIn(w, &declaredTypes, name))
    return;

  if (reportLaterFile(w, name))
    return;

  if (!isDeclared(name))
    reportUndefined(w, name);
}

// Only a file's prefix can put a name under a prefix
static bool checkDeclaredName(Walker *w, Token *name) {
  if (!isQualified(name))
    return true;

  typchkErrorAtToken(name, "A declared name can't start with a prefix.");
  w->result = NAMES_INVALID;
  return false;
}

static void declareValueLocal(Walker *w, Token *name) {
  checkDeclaredName(w, name);
  addToken(&w->valueLocals, *name);
}

static void declareTypeLocals(Walker *w, Token *names, int count) {
  for (int i = 0; i < count; i++) {
    checkDeclaredName(w, &names[i]);
    addToken(&w->typeLocals, names[i]);
  }
}

// Records a top-level declaration in `set`, renaming it if it has a prefix
static void declareTopLevel(Walker *w, StringSet *set, Token *name) {
  if (!checkDeclaredName(w, name))
    return;

  if (w->prefix == NULL) {
    stringSetAdd(set, name->start, name->length);
    return;
  }

  char *full = fullName(w->prefix, name);
  stringSetAdd(set, full, (int)strlen(full));
  renameTo(name, full);
}

static void declareType(Walker *w, Token *name) {
  // Left alone, so the type checker rejects the built-in name
  if (typchkIsBuiltinTypeName(name))
    return;

  declareTopLevel(w, &declaredTypes, name);

  // `prefix::Variant` would read as the prefix's name, not as a variant
  if (isPrefix(name->start, name->length)) {
    typchkErrorAtToken(name, "A type can't have the same name as a prefix.");
    w->result = NAMES_INVALID;
  }
}

static bool isBuiltinTrait(const Token *name) {
  Type *trait = typchkTypeEnvLookupTrait(typchkSessionEnv(), *name);
  return trait != NULL && typeTraitIsBuiltin(trait);
}

static void walk(Walker *w, AstNode *node);

static void walkAll(Walker *w, AstNode **nodes, int count) {
  for (int i = 0; i < count; i++)
    walk(w, nodes[i]);
}

static void walkBounds(Walker *w, GenericBounds *bounds, int count) {
  for (int i = 0; bounds != NULL && i < count; i++) {
    for (int j = 0; j < bounds[i].count; j++) {
      useType(w, &bounds[i].traits[j]);

      if (bounds[i].traitArgCounts != NULL)
        walkAll(w, bounds[i].traitArgs[j], bounds[i].traitArgCounts[j]);
    }
  }
}

// Declares the names a pattern binds, and resolves the types it names. The
// names of a top-level pattern are already declared.
static void walkPattern(Walker *w, AstNode *node, bool isTopLevel) {
  switch (node->kind) {
  case NODE_PATTERN_NAME:
    if (!isTopLevel)
      declareValueLocal(w, &node->as.patternName.name);
    break;
  case NODE_PATTERN_STRUCT:
    useType(w, &node->as.patternStruct.name);

    for (int i = 0; i < node->as.patternStruct.fieldCount; i++)
      walkPattern(w, node->as.patternStruct.fields[i].pattern, isTopLevel);
    break;
  case NODE_PATTERN_TUPLE:
    for (int i = 0; i < node->as.patternTuple.count; i++)
      walkPattern(w, node->as.patternTuple.items[i], isTopLevel);
    break;
  case NODE_PATTERN_ARRAY:
    for (int i = 0; i < node->as.patternArray.count; i++)
      walkPattern(w, node->as.patternArray.items[i], isTopLevel);
    break;
  case NODE_PATTERN_VARIANT:
    walk(w, node->as.patternVariant.variant);

    for (int i = 0; i < node->as.patternVariant.itemCount; i++)
      walkPattern(w, node->as.patternVariant.items[i], isTopLevel);
    break;
  default:
    // A wildcard or a literal, which names nothing
    break;
  }
}

static void walkFunction(Walker *w, FunctionNode *fn) {
  int types = w->typeLocals.count;
  int values = w->valueLocals.count;

  declareTypeLocals(w, fn->genericParams, fn->genericParamCount);
  walkBounds(w, fn->genericBounds, fn->genericParamCount);

  for (int i = 0; fn->paramTypes != NULL && i < fn->arity; i++)
    walk(w, fn->paramTypes[i]);

  walk(w, fn->returnType);

  for (int i = 0; i < fn->arity; i++)
    declareValueLocal(w, &fn->params[i]);

  walkAll(w, fn->body.stmts, fn->body.count);
  walk(w, fn->body.value);
  walk(w, fn->exprBody);

  w->typeLocals.count = types;
  w->valueLocals.count = values;
}

// The type checker says why a native can't be assigned, so it is not looked up
static void walkAssignTarget(Walker *w, Token *name) {
  if (name->start[0] != '@')
    useValue(w, name);
}

// `f[i64](x)` is reported by the type checker as type arguments on a call, so
// the `i64` in it is not looked up
static void walkCallee(Walker *w, AstNode *callee) {
  if (callee->kind == NODE_INDEX_GET &&
      isTypeNameVariable(callee->as.indexGet.index))
    walk(w, callee->as.indexGet.object);
  else
    walk(w, callee);
}

// `f64` and `Self` are values only in front of a method, as in `f64.max`
static void walkGetObject(Walker *w, AstNode *object) {
  if (isTypeNameVariable(object))
    walkAll(w, object->as.variable.typeArgs, object->as.variable.typeArgCount);
  else
    walk(w, object);
}

static void walkNode(Walker *w, AstNode *node);

static void walk(Walker *w, AstNode *node) {
  bool unnamed = node != NULL && node->misplaced;
  w->unnamed += unnamed;
  walkNode(w, node);
  w->unnamed -= unnamed;
}

static void walkNode(Walker *w, AstNode *node) {
  if (node == NULL)
    return;

  int types = w->typeLocals.count;
  int values = w->valueLocals.count;

  // No default, so the compiler warns when a new kind of node is missing
  switch (node->kind) {
  case NODE_ERROR:
  case NODE_LITERAL:
  case NODE_SELF:
  case NODE_BREAK:
  case NODE_CONTINUE:
  // Patterns are walked by walkPattern()
  case NODE_PATTERN_NAME:
  case NODE_PATTERN_STRUCT:
  case NODE_PATTERN_TUPLE:
  case NODE_PATTERN_ARRAY:
  case NODE_PATTERN_VARIANT:
  case NODE_PATTERN_LITERAL:
  case NODE_PATTERN_WILDCARD:
  case NODE_COUNT:
    return;
  case NODE_UNARY:
    walk(w, node->as.unary.operand);
    return;
  case NODE_BINARY:
    walk(w, node->as.binary.left);
    walk(w, node->as.binary.right);
    return;
  case NODE_GROUPING:
    walk(w, node->as.grouping.inner);
    return;
  case NODE_VARIABLE:
    useValue(w, &node->as.variable.name);
    walkAll(w, node->as.variable.typeArgs, node->as.variable.typeArgCount);
    return;
  case NODE_ASSIGN:
    walkAssignTarget(w, &node->as.assign.name);
    walk(w, node->as.assign.value);
    return;
  case NODE_AND:
  case NODE_OR:
  case NODE_OR_ELSE:
    walk(w, node->as.logical.left);
    walk(w, node->as.logical.right);
    return;
  case NODE_CALL:
    walkCallee(w, node->as.call.callee);
    walkAll(w, node->as.call.args, node->as.call.argCount);
    return;
  case NODE_GET:
    walkGetObject(w, node->as.get.object);
    return;
  case NODE_SET:
    walk(w, node->as.set.object);
    walk(w, node->as.set.value);
    return;
  case NODE_INDEX_GET:
    walk(w, node->as.indexGet.object);
    walk(w, node->as.indexGet.index);
    return;
  case NODE_INDEX_SET:
    walk(w, node->as.indexSet.object);
    walk(w, node->as.indexSet.index);
    walk(w, node->as.indexSet.value);
    return;
  case NODE_EXPR_STMT:
    walk(w, node->as.exprStmt.expr);
    return;
  case NODE_VAR_DECL:
    // A local, which stays in scope for the rest of the block
    walk(w, node->as.varDecl.declaredType);

    // An unfinished value can be a later line, which uses the name
    if (node->broken)
      declareValueLocal(w, &node->as.varDecl.name);

    walk(w, node->as.varDecl.initializer);

    if (!node->broken)
      declareValueLocal(w, &node->as.varDecl.name);
    return;
  case NODE_PATTERN_DECL:
    if (node->broken)
      walkPattern(w, node->as.patternDecl.pattern, /*isTopLevel=*/false);

    walk(w, node->as.patternDecl.initializer);

    if (!node->broken)
      walkPattern(w, node->as.patternDecl.pattern, /*isTopLevel=*/false);
    return;
  case NODE_BLOCK:
    walkAll(w, node->as.block.stmts, node->as.block.count);
    walk(w, node->as.block.value);
    break;
  case NODE_IF:
    walk(w, node->as.if_.condition);
    walk(w, node->as.if_.thenBranch);
    walk(w, node->as.if_.elseBranch);
    return;
  case NODE_WHILE:
    walk(w, node->as.while_.condition);
    walk(w, node->as.while_.body);
    return;
  case NODE_FOR:
    walk(w, node->as.for_.init);
    walk(w, node->as.for_.condition);
    walk(w, node->as.for_.increment);
    walk(w, node->as.for_.body);
    break;
  case NODE_RETURN:
    walk(w, node->as.return_.value);
    return;
  case NODE_FUNCTION:
    // A local function can call itself. A lambda has no name.
    if (!node->as.function.isLambda)
      declareValueLocal(w, &node->as.function.name);

    walkFunction(w, &node->as.function);
    return;
  case NODE_STRUCT: {
    StructNode *struct_ = &node->as.struct_;
    declareTypeLocals(w, struct_->genericParams, struct_->genericParamCount);
    walkBounds(w, struct_->genericBounds, struct_->genericParamCount);

    for (int i = 0; i < struct_->fieldCount; i++) {
      checkDeclaredName(w, &struct_->fields[i].name);
      walk(w, struct_->fields[i].declaredType);
    }
    break;
  }
  case NODE_STRUCT_INIT:
    useType(w, &node->as.structInit.name);
    walk(w, node->as.structInit.variant);

    for (int i = 0; i < node->as.structInit.fieldCount; i++)
      walk(w, node->as.structInit.fields[i].value);
    return;
  case NODE_IMPL: {
    ImplNode *impl = &node->as.impl;
    declareTypeLocals(w, impl->genericParams, impl->genericParamCount);
    walkBounds(w, impl->genericBounds, impl->genericParamCount);

    if (impl->targetKind == IMPL_TARGET_NAME)
      useType(w, &impl->targetName);

    if (impl->hasTraitName)
      useType(w, &impl->traitName);

    walkAll(w, impl->traitArgs, impl->traitArgCount);

    for (int i = 0; i < impl->methodCount; i++) {
      checkDeclaredName(w, &impl->methods[i]->name);
      walkFunction(w, impl->methods[i]);
    }
    break;
  }
  case NODE_TRAIT: {
    TraitNode *trait_ = &node->as.trait_;
    declareTypeLocals(w, trait_->genericParams, trait_->genericParamCount);

    if (trait_->hasSupertrait)
      useType(w, &trait_->supertrait);

    for (int i = 0; i < trait_->methodCount; i++) {
      checkDeclaredName(w, &trait_->methods[i]->name);
      walkFunction(w, trait_->methods[i]);
    }
    break;
  }
  case NODE_ARRAY:
    walkAll(w, node->as.array.items, node->as.array.count);
    return;
  case NODE_TYPE:
    useType(w, &node->as.type_.name);
    walkAll(w, node->as.type_.genericArgs, node->as.type_.genericArgCount);
    return;
  case NODE_TYPE_ALIAS: {
    TypeAliasNode *alias = &node->as.typeAlias;
    declareTypeLocals(w, alias->genericParams, alias->genericParamCount);
    walkBounds(w, alias->genericBounds, alias->genericParamCount);
    walk(w, alias->target);
    break;
  }
  case NODE_TYPE_FUNCTION:
    walkAll(w, node->as.typeFunction.paramTypes,
            node->as.typeFunction.paramCount);
    walk(w, node->as.typeFunction.returnType);
    return;
  case NODE_TYPE_LIST:
    walk(w, node->as.typeList.elementType);
    return;
  case NODE_TYPE_ARRAY:
    walk(w, node->as.typeArray.elementType);
    return;
  case NODE_INTERP_STRING:
    for (int i = 0; i < node->as.interpString.count; i++)
      walk(w, node->as.interpString.parts[i].expr);
    return;
  case NODE_CAST:
    walk(w, node->as.cast.expr);
    walk(w, node->as.cast.type);
    return;
  case NODE_ENUM:
    walk(w, node->as.enum_.numberType);

    for (int i = 0; i < node->as.enum_.variantCount; i++) {
      EnumVariantNode *variant = &node->as.enum_.variants[i];
      checkDeclaredName(w, &variant->name);

      for (int j = 0; variant->isNamed && j < variant->valueCount; j++)
        checkDeclaredName(w, &variant->valueNames[j]);

      walkAll(w, variant->valueTypes, variant->valueCount);
    }
    return;
  case NODE_VARIANT:
    useType(w, &node->as.variant.owner);
    return;
  case NODE_TUPLE:
    walkAll(w, node->as.tuple.items, node->as.tuple.count);
    return;
  case NODE_TYPE_TUPLE:
    walkAll(w, node->as.typeTuple.itemTypes, node->as.typeTuple.count);
    return;
  case NODE_MATCH:
    walk(w, node->as.match_.value);

    for (int i = 0; i < node->as.match_.armCount; i++) {
      walkPattern(w, node->as.match_.arms[i].pattern, /*isTopLevel=*/false);
      walk(w, node->as.match_.arms[i].body);
      w->valueLocals.count = values;
    }
    return;
  }

  // The cases that break out of the switch end a scope
  w->typeLocals.count = types;
  w->valueLocals.count = values;
}

typedef void (*DeclareFn)(Walker *w, Token *name, bool isType);

typedef struct {
  Walker *walker;
  DeclareFn declare;
} PatternNames;

static void visitPatternName(const Token *name, void *context) {
  PatternNames *names = context;
  // The pattern's own token, so it can be renamed in place
  names->declare(names->walker, (Token *)name, false);
}

// Calls `declare` with each name a file declares at the top level
static void forEachDeclaration(Walker *w, AstNode **ast, int count,
                               DeclareFn declare) {
  PatternNames patternNames = {w, declare};

  for (int i = 0; i < count; i++) {
    AstNode *node = ast[i];

    switch (node->kind) {
    case NODE_FUNCTION:
      declare(w, &node->as.function.name, false);
      break;
    case NODE_VAR_DECL:
      declare(w, &node->as.varDecl.name, false);
      break;
    case NODE_PATTERN_DECL:
      astPatternForEachName(node->as.patternDecl.pattern, visitPatternName,
                            &patternNames);
      break;
    case NODE_STRUCT:
      declare(w, &node->as.struct_.name, true);
      break;
    case NODE_ENUM:
      declare(w, &node->as.enum_.name, true);
      break;
    case NODE_TRAIT:
      // Left alone, so the type checker rejects redeclaring a built-in trait
      if (!isBuiltinTrait(&node->as.trait_.name))
        declare(w, &node->as.trait_.name, true);
      break;
    case NODE_TYPE_ALIAS:
      declare(w, &node->as.typeAlias.name, true);
      break;
    default:
      break;
    }
  }
}

static void expectName(Walker *w, Token *name, bool isType) {
  // A name that can't be declared is reported at its declaration
  if (isQualified(name) || (isType && typchkIsBuiltinTypeName(name)))
    return;

  char *full = fullName(w->prefix, name);
  stringSetAdd(&expectedNames, full, (int)strlen(full));
  free(full);
}

static void declareName(Walker *w, Token *name, bool isType) {
  if (isType)
    declareType(w, name);
  else
    declareTopLevel(w, &declaredValues, name);
}

void namespacesExpect(AstNode **ast, int count, const char *prefix) {
  Walker w = {.prefix = prefix};
  forEachDeclaration(&w, ast, count, expectName);
}

NamesResult namespacesApply(AstNode **ast, int count, const char *prefix) {
  Walker w = {.prefix = prefix};

  // Every declaration first, so a file can use a name before declaring it
  forEachDeclaration(&w, ast, count, declareName);

  for (int i = 0; i < count; i++) {
    AstNode *node = ast[i];

    // A top-level declaration is not a local, so only its insides are walked
    if (node->kind == NODE_FUNCTION) {
      walkFunction(&w, &node->as.function);
    } else if (node->kind == NODE_VAR_DECL) {
      walk(&w, node->as.varDecl.declaredType);
      walk(&w, node->as.varDecl.initializer);
    } else if (node->kind == NODE_PATTERN_DECL) {
      walk(&w, node->as.patternDecl.initializer);
      walkPattern(&w, node->as.patternDecl.pattern, /*isTopLevel=*/true);
    } else {
      walk(&w, node);
    }
  }

  free(w.typeLocals.items);
  free(w.valueLocals.items);
  return w.result;
}

void namespacesEnd(void) {
  for (int i = 0; i < fullNames.count; i++)
    free((char *)fullNames.items[i]);

  free(fullNames.items);
  free(prefixes.items);
  fullNames = (Strings){0};
  prefixes = (Strings){0};
  stringSetFree(&declaredTypes);
  stringSetFree(&declaredValues);
  stringSetFree(&expectedNames);
}
