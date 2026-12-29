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

// `text` with the made-up name at `offset`
static char *markedText(const char *text, int offset) {
  size_t length = strlen(text);
  size_t markerLength = strlen(MARKER);
  char *marked = (char *)malloc(length + markerLength + 1);

  if (marked == NULL) {
    fputs("Not enough memory to complete a name.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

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

static void found(Walk *walk, CursorPlace place) {
  walk->cursor->place = place;
  walk->cursor->implTarget = walk->implTarget;
}

static void walkNode(Walk *walk, const AstNode *node);

static void walkAll(Walk *walk, AstNode *const *nodes, int count) {
  for (int i = 0; nodes != NULL && i < count; i++)
    walkNode(walk, nodes[i]);
}

static void walkBlock(Walk *walk, const BlockNode *block) {
  walkAll(walk, block->stmts, block->count);
  walkNode(walk, block->value);
}

static void walkFunction(Walk *walk, const FunctionNode *function) {
  walkAll(walk, function->paramTypes, function->arity);
  walkNode(walk, function->returnType);
  walkNode(walk, function->exprBody);
  walkBlock(walk, &function->body);
}

static void walkImpl(Walk *walk, const ImplNode *impl) {
  walkAll(walk, impl->traitArgs, impl->traitArgCount);

  if (impl->targetKind == IMPL_TARGET_NAME)
    walk->implTarget = impl->targetNameSpan;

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
  case NODE_VARIABLE:
  case NODE_SELF:
  case NODE_BREAK:
  case NODE_CONTINUE:
  case NODE_VARIANT:
  case NODE_PATTERN_NAME:
  case NODE_PATTERN_WILDCARD:
  case NODE_PATTERN_LITERAL:
  case NODE_COUNT:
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
    if (isMarked(walk, node->as.get.nameSpan)) {
      found(walk, CURSOR_MEMBER);
      walk->cursor->receiver = node->as.get.object->span;
    }

    walkNode(walk, node->as.get.object);
    break;
  case NODE_SET:
    if (isMarked(walk, node->as.set.nameSpan)) {
      found(walk, CURSOR_MEMBER);
      walk->cursor->receiver = node->as.set.object->span;
    }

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
    for (int i = 0; i < node->as.struct_.fieldCount; i++)
      walkNode(walk, node->as.struct_.fields[i].declaredType);
    break;
  case NODE_STRUCT_INIT:
    for (int i = 0; i < node->as.structInit.fieldCount; i++)
      walkNode(walk, node->as.structInit.fields[i].value);
    break;
  case NODE_IMPL:
    walkImpl(walk, &node->as.impl);
    break;
  case NODE_TRAIT:
    for (int i = 0; i < node->as.trait_.methodCount; i++)
      walkFunction(walk, node->as.trait_.methods[i]);
    break;
  case NODE_ARRAY:
    walkAll(walk, node->as.array.items, node->as.array.count);
    break;
  case NODE_TYPE:
    walkAll(walk, node->as.type_.genericArgs, node->as.type_.genericArgCount);
    break;
  case NODE_TYPE_ALIAS:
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
    break;
  case NODE_ENUM:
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
  *cursor = (LspCursor){0};
}
