#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "common.h"
#include "lsp_cursor.h"
#include "parser.h"
#include "project_libs.h"
#include "scanner.h"
#include "source_error.h"

#define MARKER "kirbyCompletionMarker"

typedef struct {
  LspCursor *cursor;
  // The word that holds the made-up name, in the marked text
  int start;
  int end;
  // See LspCursor.implTarget
  Span implTarget;
} Walk;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to complete a name.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

// The names an expression can start with
#define ANY_NAME (CURSOR_VALUES | CURSOR_TYPES | CURSOR_TRAITS)

// `text` with the made-up name at `offset`
static char *markedText(const char *text, int offset) {
  size_t length = strlen(text);
  size_t markerLength = strlen(MARKER);
  char *marked = checkAllocated(malloc(length + markerLength + 1));

  memcpy(marked, text, (size_t)offset);
  memcpy(marked + offset, MARKER, markerLength);
  strcpy(marked + offset + markerLength, text + offset);
  return marked;
}

// Finds the name in the marked text that holds the byte `offset`. False when
// something else does, such as a comment or a string, or when the name touches
// a number, as in `1kirbyCompletionMarker`.
static bool findWord(const char *marked, int offset, int *start, int *end) {
  Scanner scanner;
  Token previous = {0};

  initScanner(&scanner, marked);

  for (;;) {
    Token token = scanToken(&scanner);
    int tokenStart = (int)(token.start - marked);

    if (token.type == TOKEN_EOF || tokenStart > offset)
      return false;

    if (offset < tokenStart + token.length) {
      *start = tokenStart;
      *end = tokenStart + token.length;
      return token.type == TOKEN_IDENTIFIER &&
             !(previous.type == TOKEN_NUMBER &&
               previous.start + previous.length == token.start);
    }

    previous = token;
  }
}

static bool isMarked(const Walk *walk, Span name) {
  return name.startOffset == walk->start && name.endOffset == walk->end;
}

// Records the place. `before` is copied, as it does not outlive the tree. It
// has a length of 0 when there is no such name.
static void found(Walk *walk, CursorPlace place, const char *before,
                  int beforeLength) {
  LspCursor *cursor = walk->cursor;

  cursor->place = place;
  cursor->implTarget = walk->implTarget;

  if (beforeLength > 0) {
    cursor->before = checkAllocated(malloc((size_t)beforeLength + 1));
    memcpy(cursor->before, before, (size_t)beforeLength);
    cursor->before[beforeLength] = '\0';
  }
}

static void foundMember(Walk *walk, const AstNode *receiver) {
  bool isName = receiver->kind == NODE_VARIABLE;

  found(walk, CURSOR_MEMBER, isName ? receiver->as.variable.name.start : NULL,
        isName ? receiver->as.variable.name.length : 0);
  walk->cursor->receiver = receiver->span;
}

static void visitVariant(Walk *walk, const VariantNode *variant,
                         CursorNames names) {
  if (!isMarked(walk, variant->nameSpan) || variant->owner.length == 0)
    return;

  found(walk, CURSOR_VARIANT, variant->owner.start, variant->owner.length);
  walk->cursor->names = names;
}

// Looks at a name written at `span`, where the names in `names` fit. The parser
// makes one token of a prefix and the name after it.
static void visitName(Walk *walk, const Token *name, Span span,
                      CursorNames names) {
  int prefixLength = name->length - (walk->end - walk->start);

  // The prefix ends with its `::`
  if (span.endOffset != walk->end || prefixLength <= 2)
    return;

  found(walk, CURSOR_NAME, name->start, prefixLength - 2);
  walk->cursor->names = names;
}

static void walkNode(Walk *walk, const AstNode *node);

static void walkAll(Walk *walk, AstNode *const *nodes, int count) {
  for (int i = 0; nodes != NULL && i < count; i++)
    walkNode(walk, nodes[i]);
}

// The bounds of `count` type parameters
static void walkBounds(Walk *walk, const GenericBounds *bounds, int count) {
  for (int i = 0; bounds != NULL && i < count; i++) {
    for (int j = 0; j < bounds[i].count; j++) {
      visitName(walk, &bounds[i].traits[j], bounds[i].traitSpans[j],
                CURSOR_TRAITS);

      if (bounds[i].traitArgCounts != NULL)
        walkAll(walk, bounds[i].traitArgs[j], bounds[i].traitArgCounts[j]);
    }
  }
}

static void walkBlock(Walk *walk, const BlockNode *block) {
  walkAll(walk, block->stmts, block->count);
  walkNode(walk, block->value);
}

static void walkFunction(Walk *walk, const FunctionNode *function) {
  walkBounds(walk, function->genericBounds, function->genericParamCount);
  walkAll(walk, function->paramTypes, function->arity);
  walkNode(walk, function->returnType);
  walkNode(walk, function->exprBody);
  walkBlock(walk, &function->body);
}

static void walkImpl(Walk *walk, const ImplNode *impl) {
  walkBounds(walk, impl->genericBounds, impl->genericParamCount);
  walkAll(walk, impl->traitArgs, impl->traitArgCount);

  if (impl->hasTraitName)
    visitName(walk, &impl->traitName, impl->traitNameSpan, CURSOR_TRAITS);

  if (impl->targetKind == IMPL_TARGET_NAME) {
    // Until `for` is written, the name can still become a trait's
    visitName(walk, &impl->targetName, impl->targetNameSpan,
              impl->hasTraitName ? CURSOR_TYPES : CURSOR_TYPES | CURSOR_TRAITS);
    walk->implTarget = impl->targetNameSpan;
  }

  for (int i = 0; i < impl->methodCount; i++)
    walkFunction(walk, impl->methods[i]);

  walk->implTarget = (Span){0};
}

// Has no default case, so the compiler warns about a new kind of node
static void walkNode(Walk *walk, const AstNode *node) {
  if (node == NULL)
    return;

  switch (node->kind) {
  case NODE_ERROR:
  case NODE_LITERAL:
  case NODE_SELF:
  case NODE_BREAK:
  case NODE_CONTINUE:
  case NODE_PATTERN_WILDCARD:
  case NODE_PATTERN_LITERAL:
  case NODE_COUNT:
    break;
  case NODE_VARIABLE:
    visitName(walk, &node->as.variable.name, node->as.variable.nameSpan,
              ANY_NAME);
    walkAll(walk, node->as.variable.typeArgs, node->as.variable.typeArgCount);
    break;
  case NODE_VARIANT:
    visitVariant(walk, &node->as.variant, ANY_NAME);
    break;
  case NODE_PATTERN_NAME:
    visitName(walk, &node->as.patternName.name, node->span, CURSOR_TYPES);
    break;
  case NODE_UNARY:
    walkNode(walk, node->as.unary.operand);
    break;
  case NODE_BINARY:
    walkNode(walk, node->as.binary.left);
    walkNode(walk, node->as.binary.right);
    break;
  case NODE_GROUPING:
    walkNode(walk, node->as.grouping.inner);
    break;
  case NODE_ASSIGN:
    visitName(walk, &node->as.assign.name, node->as.assign.nameSpan,
              CURSOR_VALUES);
    walkNode(walk, node->as.assign.value);
    break;
  case NODE_AND:
  case NODE_OR:
  case NODE_OR_ELSE:
    walkNode(walk, node->as.logical.left);
    walkNode(walk, node->as.logical.right);
    break;
  case NODE_CALL:
    walkNode(walk, node->as.call.callee);
    walkAll(walk, node->as.call.args, node->as.call.argCount);
    break;
  case NODE_GET:
    if (isMarked(walk, node->as.get.nameSpan))
      foundMember(walk, node->as.get.object);

    walkNode(walk, node->as.get.object);
    break;
  case NODE_SET:
    if (isMarked(walk, node->as.set.nameSpan))
      foundMember(walk, node->as.set.object);

    walkNode(walk, node->as.set.object);
    walkNode(walk, node->as.set.value);
    break;
  case NODE_INDEX_GET:
    walkNode(walk, node->as.indexGet.object);
    walkNode(walk, node->as.indexGet.index);
    break;
  case NODE_INDEX_SET:
    walkNode(walk, node->as.indexSet.object);
    walkNode(walk, node->as.indexSet.index);
    walkNode(walk, node->as.indexSet.value);
    break;
  case NODE_EXPR_STMT:
    walkNode(walk, node->as.exprStmt.expr);
    break;
  case NODE_VAR_DECL:
    walkNode(walk, node->as.varDecl.declaredType);
    walkNode(walk, node->as.varDecl.initializer);
    break;
  case NODE_BLOCK:
    walkBlock(walk, &node->as.block);
    break;
  case NODE_IF:
    walkNode(walk, node->as.if_.condition);
    walkNode(walk, node->as.if_.thenBranch);
    walkNode(walk, node->as.if_.elseBranch);
    break;
  case NODE_WHILE:
    walkNode(walk, node->as.while_.condition);
    walkNode(walk, node->as.while_.body);
    break;
  case NODE_FOR:
    walkNode(walk, node->as.for_.init);
    walkNode(walk, node->as.for_.condition);
    walkNode(walk, node->as.for_.increment);
    walkNode(walk, node->as.for_.body);
    break;
  case NODE_RETURN:
    walkNode(walk, node->as.return_.value);
    break;
  case NODE_FUNCTION:
    walkFunction(walk, &node->as.function);
    break;
  case NODE_STRUCT:
    walkBounds(walk, node->as.struct_.genericBounds,
               node->as.struct_.genericParamCount);
    for (int i = 0; i < node->as.struct_.fieldCount; i++)
      walkNode(walk, node->as.struct_.fields[i].declaredType);
    break;
  case NODE_STRUCT_INIT:
    if (node->as.structInit.variant == NULL)
      visitName(walk, &node->as.structInit.name, node->as.structInit.nameSpan,
                CURSOR_TYPES);

    walkNode(walk, node->as.structInit.variant);
    for (int i = 0; i < node->as.structInit.fieldCount; i++)
      walkNode(walk, node->as.structInit.fields[i].value);
    break;
  case NODE_IMPL:
    walkImpl(walk, &node->as.impl);
    break;
  case NODE_TRAIT:
    if (node->as.trait_.hasSupertrait)
      visitName(walk, &node->as.trait_.supertrait,
                node->as.trait_.supertraitSpan, CURSOR_TRAITS);

    for (int i = 0; i < node->as.trait_.methodCount; i++)
      walkFunction(walk, node->as.trait_.methods[i]);
    break;
  case NODE_ARRAY:
    walkAll(walk, node->as.array.items, node->as.array.count);
    break;
  case NODE_TYPE:
    visitName(walk, &node->as.type_.name, node->as.type_.nameSpan,
              CURSOR_TYPES);
    walkAll(walk, node->as.type_.genericArgs, node->as.type_.genericArgCount);
    break;
  case NODE_TYPE_ALIAS:
    walkBounds(walk, node->as.typeAlias.genericBounds,
               node->as.typeAlias.genericParamCount);
    walkNode(walk, node->as.typeAlias.target);
    break;
  case NODE_TYPE_FUNCTION:
    walkAll(walk, node->as.typeFunction.paramTypes,
            node->as.typeFunction.paramCount);
    walkNode(walk, node->as.typeFunction.returnType);
    break;
  case NODE_TYPE_LIST:
    walkNode(walk, node->as.typeList.elementType);
    break;
  case NODE_TYPE_ARRAY:
    walkNode(walk, node->as.typeArray.elementType);
    walkNode(walk, node->as.typeArray.length);
    break;
  case NODE_TYPE_TUPLE:
    walkAll(walk, node->as.typeTuple.itemTypes, node->as.typeTuple.count);
    break;
  case NODE_INTERP_STRING:
    for (int i = 0; i < node->as.interpString.count; i++)
      walkNode(walk, node->as.interpString.parts[i].expr);
    break;
  case NODE_CAST:
    walkNode(walk, node->as.cast.expr);
    walkNode(walk, node->as.cast.type);
    break;
  case NODE_ENUM:
    walkNode(walk, node->as.enum_.numberType);
    walkBounds(walk, node->as.enum_.genericBounds,
               node->as.enum_.genericParamCount);
    for (int i = 0; i < node->as.enum_.variantCount; i++)
      walkAll(walk, node->as.enum_.variants[i].valueTypes,
              node->as.enum_.variants[i].valueCount);
    break;
  case NODE_TUPLE:
    walkAll(walk, node->as.tuple.items, node->as.tuple.count);
    break;
  case NODE_PATTERN_DECL:
    walkNode(walk, node->as.patternDecl.pattern);
    walkNode(walk, node->as.patternDecl.initializer);
    break;
  case NODE_PATTERN_STRUCT:
    visitName(walk, &node->as.patternStruct.name,
              node->as.patternStruct.nameSpan, CURSOR_TYPES);
    for (int i = 0; i < node->as.patternStruct.fieldCount; i++)
      walkNode(walk, node->as.patternStruct.fields[i].pattern);
    break;
  case NODE_PATTERN_TUPLE:
    walkAll(walk, node->as.patternTuple.items, node->as.patternTuple.count);
    break;
  case NODE_PATTERN_ARRAY:
    walkAll(walk, node->as.patternArray.items, node->as.patternArray.count);
    break;
  case NODE_PATTERN_VARIANT:
    if (node->as.patternVariant.variant != NULL)
      visitVariant(walk, &node->as.patternVariant.variant->as.variant,
                   CURSOR_TYPES);

    walkAll(walk, node->as.patternVariant.items,
            node->as.patternVariant.itemCount);
    break;
  case NODE_MATCH:
    walkNode(walk, node->as.match_.value);
    for (int i = 0; i < node->as.match_.armCount; i++) {
      walkNode(walk, node->as.match_.arms[i].pattern);
      walkNode(walk, node->as.match_.arms[i].body);
    }
    break;
  }
}

LspCursor lspCursorAt(const FileSource *fileSource, const char *root,
                      const char *text, int offset) {
  LspCursor cursor = {.place = CURSOR_NOTHING,
                      .marked = markedText(text, offset),
                      .wordStart = offset,
                      .wordEnd = offset};
  Walk walk = {.cursor = &cursor};

  if (!findWord(cursor.marked, offset, &walk.start, &walk.end))
    return cursor;

  cursor.wordStart = walk.start;
  cursor.wordEnd = walk.end - (int)strlen(MARKER);

  ProjectPrefixes prefixes;
  int count = 0;
  bool hadError = false;
  Span end = {0};

  projectPrefixesBegin(fileSource, root, &prefixes);
  // The errors are published by the check of the document
  sourceErrorSetMuted(true);
  AstNode **ast = parse(cursor.marked, 0, &count, &hadError, &end);
  sourceErrorSetMuted(false);

  walkAll(&walk, ast, count);

  astFreeAll();
  free(ast);
  projectPrefixesEnd(&prefixes);
  return cursor;
}

void lspCursorFree(LspCursor *cursor) {
  free(cursor->marked);
  free(cursor->before);
  *cursor = (LspCursor){0};
}
