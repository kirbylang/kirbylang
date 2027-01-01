#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "common.h"
#include "lsp_cursor.h"
#include "parser.h"
#include "scanner.h"
#include "source_error.h"
#include "strbuf.h"

#define MARKER "kirbyCompletionMarker"

// Where a name that is a whole expression is written, which decides the
// keywords that can be there instead
typedef enum {
  POSITION_EXPRESSION,
  // The branch of an `if`, the body of a loop or an arm of a match
  POSITION_BRANCH,
  POSITION_STATEMENT,
  // A statement after an `if` that has no `else`
  POSITION_AFTER_IF,
  POSITION_TOP_LEVEL,
} Position;

typedef struct {
  LspCursor *cursor;
  // The word that holds the made-up name, in the marked text
  int start;
  int end;
  // The kind of token before the word
  TokenType previous;
  // See LspCursor.implTarget
  Span implTarget;
  bool inImplOrTrait;
  bool inFunction;
  bool inLoop;
  // In the pattern of a match arm, where a name can be a type's
  bool inArm;
  // These say something about the next node only
  Position position;
  bool allowsNever;
} Walk;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to complete a name.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

// The names an expression can start with
#define ANY_NAME                                                               \
  (CURSOR_VALUES | CURSOR_TYPES | CURSOR_TRAITS | CURSOR_BUILTIN_TYPES)

// The names of types
#define TYPE_NAMES (CURSOR_TYPES | CURSOR_TYPE_PARAMS | CURSOR_BUILTIN_TYPES)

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
static bool findWord(const char *marked, int offset, Walk *walk) {
  Scanner scanner;
  Token previous = {.type = TOKEN_EOF};

  initScanner(&scanner, marked);

  for (;;) {
    Token token = scanToken(&scanner);
    int tokenStart = (int)(token.start - marked);

    if (token.type == TOKEN_EOF || tokenStart > offset)
      return false;

    if (offset < tokenStart + token.length) {
      walk->start = tokenStart;
      walk->end = tokenStart + token.length;
      walk->previous = previous.type;
      walk->cursor->isCalled = scanToken(&scanner).type == TOKEN_LEFT_PAREN;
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

static char *copyOf(const char *chars, int length) {
  char *copy = checkAllocated(malloc((size_t)length + 1));

  memcpy(copy, chars, (size_t)length);
  copy[length] = '\0';
  return copy;
}

// Records the place. `before` is copied, as it does not outlive the tree. It
// has a length of 0 when there is no such name.
static void found(Walk *walk, CursorPlace place, const char *before,
                  int beforeLength) {
  LspCursor *cursor = walk->cursor;

  cursor->place = place;
  cursor->implTarget = walk->implTarget;
  cursor->isInFunction = walk->inFunction;

  if (beforeLength > 0)
    cursor->before = copyOf(before, beforeLength);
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
// makes one token of a path. True when it is the word at the cursor and is not
// in a path, so a keyword can be there too.
static bool visitName(Walk *walk, const Token *name, Span span,
                      CursorNames names) {
  int pathLength = name->length - (walk->end - walk->start);

  if (span.endOffset != walk->end || pathLength < 0)
    return false;

  // The path ends with its `::`
  found(walk, CURSOR_NAME, name->start, pathLength - 2);
  walk->cursor->names = names;
  return pathLength == 0;
}

// Finds the fields that are written in the braces of a literal or a pattern,
// which starts at the byte `start`. They are read from the tokens, because the
// parser leaves out what comes after a field that is only half typed.
static void findWrittenFields(Walk *walk, int start) {
  LspCursor *cursor = walk->cursor;
  Scanner scanner;
  TokenType previous = TOKEN_EOF;
  int depth = 0;

  initScanner(&scanner, cursor->marked + start);

  Token token = scanToken(&scanner);

  while (token.type != TOKEN_EOF) {
    Token next = scanToken(&scanner);
    bool isFirst = previous == TOKEN_LEFT_BRACE || previous == TOKEN_COMMA;
    bool isAlone = next.type == TOKEN_COMMA || next.type == TOKEN_RIGHT_BRACE;

    if (depth == 1 && token.type == TOKEN_IDENTIFIER &&
        token.start != cursor->marked + walk->start &&
        (next.type == TOKEN_COLON || (isFirst && isAlone))) {
      cursor->written = checkAllocated(
          realloc(cursor->written,
                  sizeof(char *) * (size_t)(cursor->writtenCount + 1)));
      cursor->written[cursor->writtenCount++] =
          copyOf(token.start, token.length);
    }

    switch (token.type) {
    case TOKEN_LEFT_BRACE:
    case TOKEN_LEFT_PAREN:
    case TOKEN_LEFT_BRACKET:
      depth++;
      break;
    case TOKEN_RIGHT_BRACE:
    case TOKEN_RIGHT_PAREN:
    case TOKEN_RIGHT_BRACKET:
      depth--;

      if (depth == 0)
        return;

      break;
    default:
      break;
    }

    previous = token.type;
    token = next;
  }
}

// Looks at the name of a field in the braces of `node`, a literal or a pattern
// of the struct called `owner`, or of `variant` when that is not NULL
static void visitFieldName(Walk *walk, const AstNode *node, const Token *owner,
                           const AstNode *variant, Span name) {
  if (!isMarked(walk, name))
    return;

  if (variant != NULL)
    owner = &variant->as.variant.owner;

  found(walk, CURSOR_FIELD, owner->start, owner->length);

  if (variant != NULL)
    walk->cursor->variant =
        copyOf(variant->as.variant.name.start, variant->as.variant.name.length);

  findWrittenFields(walk, node->span.startOffset);
}

static void addKeyword(Walk *walk, const char *keyword) {
  LspCursor *cursor = walk->cursor;

  if (cursor->keywordCount < CURSOR_MAX_KEYWORDS)
    cursor->keywords[cursor->keywordCount++] = keyword;
}

static void addJumpKeywords(Walk *walk) {
  addKeyword(walk, "return");

  if (walk->inLoop) {
    addKeyword(walk, "break");
    addKeyword(walk, "continue");
  }
}

static void addExpressionKeywords(Walk *walk, Position position) {
  addKeyword(walk, "if");
  addKeyword(walk, "match");
  addKeyword(walk, "fun");
  addKeyword(walk, "true");
  addKeyword(walk, "false");

  if (position == POSITION_EXPRESSION)
    return;

  addJumpKeywords(walk);

  if (position == POSITION_BRANCH)
    return;

  addKeyword(walk, "let");
  addKeyword(walk, "var");
  addKeyword(walk, "while");
  addKeyword(walk, "for");

  if (position == POSITION_AFTER_IF)
    addKeyword(walk, "else");
}

static void addTopLevelKeywords(Walk *walk) {
  addKeyword(walk, "fun");
  addKeyword(walk, "struct");
  addKeyword(walk, "enum");
  addKeyword(walk, "trait");
  addKeyword(walk, "impl");
  addKeyword(walk, "type");
  addKeyword(walk, "let");
  addKeyword(walk, "var");
  addKeyword(walk, "use");
  addKeyword(walk, "module");
  addKeyword(walk, "pub");
}

static void visitVariable(Walk *walk, const VariableNode *variable,
                          Position position) {
  bool isTopLevel = position == POSITION_TOP_LEVEL;

  if (!visitName(walk, &variable->name, variable->nameSpan,
                 isTopLevel ? 0 : ANY_NAME))
    return;

  if (isTopLevel)
    addTopLevelKeywords(walk);
  else
    addExpressionKeywords(walk, position);
}

static void visitType(Walk *walk, const TypeNode *type, bool allowsNever) {
  if (!visitName(walk, &type->name, type->nameSpan, TYPE_NAMES))
    return;

  addKeyword(walk, "fun");

  if (allowsNever)
    addKeyword(walk, "never");

  if (walk->inImplOrTrait)
    addKeyword(walk, "Self");
}

typedef struct {
  const char *text;
  TokenType type;
} Keyword;

static const Keyword FIELD_KEYWORDS[] = {{"let", TOKEN_LET},
                                         {"var", TOKEN_VAR}};
static const Keyword METHOD_KEYWORDS[] = {{"fun", TOKEN_FUN}};

// Looks at the name of a field or a method, whose declaration starts with one
// of `count` keywords. Until one is written, the parser takes the word for the
// name.
static void visitMemberName(Walk *walk, Span name, bool canBePublic,
                            const Keyword *keywords, int count) {
  if (!isMarked(walk, name))
    return;

  for (int i = 0; i < count; i++) {
    if (walk->previous == keywords[i].type)
      return;
  }

  found(walk, CURSOR_NAME, NULL, 0);

  if (canBePublic && walk->previous != TOKEN_PUB)
    addKeyword(walk, "pub");

  for (int i = 0; i < count; i++)
    addKeyword(walk, keywords[i].text);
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

// Walks a node where `position` is what a name alone would be
static void walkAt(Walk *walk, const AstNode *node, Position position) {
  walk->position = position;
  walkNode(walk, node);
  walk->position = POSITION_EXPRESSION;
}

// Walks a type that a function returns, which can be `never`
static void walkReturnType(Walk *walk, const AstNode *type) {
  walk->allowsNever = true;
  walkNode(walk, type);
  walk->allowsNever = false;
}

// Whether `else` can follow the statement
static bool endsWithoutElse(const AstNode *statement) {
  while (statement != NULL && statement->kind == NODE_IF) {
    if (statement->as.if_.elseBranch == NULL)
      return true;

    statement = statement->as.if_.elseBranch;
  }

  return false;
}

static void walkBlock(Walk *walk, const BlockNode *block) {
  const AstNode *previous = NULL;

  for (int i = 0; i <= block->count; i++) {
    const AstNode *statement =
        i < block->count ? block->stmts[i] : block->value;

    walkAt(walk, statement,
           endsWithoutElse(previous) ? POSITION_AFTER_IF : POSITION_STATEMENT);
    previous = statement;
  }
}

static void walkLoopBody(Walk *walk, const AstNode *body) {
  bool wasInLoop = walk->inLoop;

  walk->inLoop = true;
  walkAt(walk, body, POSITION_BRANCH);
  walk->inLoop = wasInLoop;
}

static void walkFunction(Walk *walk, const FunctionNode *function) {
  bool wasInFunction = walk->inFunction;
  bool wasInLoop = walk->inLoop;

  walk->inFunction = true;
  walk->inLoop = false;
  walkBounds(walk, function->genericBounds, function->genericParamCount);
  walkAll(walk, function->paramTypes, function->arity);
  walkReturnType(walk, function->returnType);
  walkNode(walk, function->exprBody);
  walkBlock(walk, &function->body);

  walk->inFunction = wasInFunction;
  walk->inLoop = wasInLoop;
}

// Walks a field of a literal or a pattern. Its name alone, as in `Tea { name
// }`, is also a node with the same span, which is no place for any other name.
static void walkField(Walk *walk, Span name, const AstNode *value) {
  if (!isMarked(walk, name))
    walkNode(walk, value);
}

static void walkImpl(Walk *walk, const ImplNode *impl) {
  walkBounds(walk, impl->genericBounds, impl->genericParamCount);
  walkAll(walk, impl->traitArgs, impl->traitArgCount);

  if (impl->hasTraitName)
    visitName(walk, &impl->traitName, impl->traitNameSpan, CURSOR_TRAITS);

  if (impl->targetKind == IMPL_TARGET_NAME) {
    // Until `for` is written, the name can still become a trait's
    visitName(walk, &impl->targetName, impl->targetNameSpan,
              impl->hasTraitName ? CURSOR_TYPES | CURSOR_BUILTIN_TYPES
                                 : CURSOR_TYPES | CURSOR_TRAITS);
    walk->implTarget = impl->targetNameSpan;
  }

  walk->inImplOrTrait = true;

  for (int i = 0; i < impl->methodCount; i++) {
    visitMemberName(walk, impl->methods[i]->nameSpan, true, METHOD_KEYWORDS, 1);
    walkFunction(walk, impl->methods[i]);
  }

  walk->inImplOrTrait = false;
  walk->implTarget = (Span){0};
}

// Looks at a name of a `use` line, but not at one after `as`, which is new
static void visitUse(Walk *walk, const AstNode *node) {
  const UseNode *use = &node->as.use;
  LspCursor *cursor = walk->cursor;

  for (int i = 0; i < use->itemCount; i++) {
    if (!isMarked(walk, use->items[i].nameSpan))
      continue;

    char *line = cursor->marked + node->span.startOffset;

    found(walk, CURSOR_USE, use->path.start, use->path.length);
    memset(line, ' ', (size_t)(node->span.endOffset - node->span.startOffset));

    // The files of the project are only loaded for a file that uses it. The
    // made-up name leaves room for the rest
    if (cursor->before != NULL) {
      StrBuf cut;

      sb_init(&cut);
      sb_appendf(&cut, "use %s::{};", cursor->before);
      memcpy(line, cut.data, cut.len);
      sb_free(&cut);
    }

    return;
  }
}

// Has no default case, so the compiler warns about a new kind of node
static void walkNode(Walk *walk, const AstNode *node) {
  Position position = walk->position;
  bool allowsNever = walk->allowsNever;

  walk->position = POSITION_EXPRESSION;
  walk->allowsNever = false;

  if (node == NULL)
    return;

  switch (node->kind) {
  case NODE_MODULE:
    for (int i = 0; i < node->as.module.itemCount; i++)
      walkAt(walk, node->as.module.items[i], POSITION_TOP_LEVEL);
    break;
  case NODE_USE:
    visitUse(walk, node);
    break;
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
    visitVariable(walk, &node->as.variable, position);
    walkAll(walk, node->as.variable.typeArgs, node->as.variable.typeArgCount);
    break;
  case NODE_VARIANT:
    visitVariant(walk, &node->as.variant, ANY_NAME);
    break;
  case NODE_PATTERN_NAME:
    if (walk->inArm &&
        visitName(walk, &node->as.patternName.name, node->span, CURSOR_TYPES)) {
      addKeyword(walk, "true");
      addKeyword(walk, "false");
    }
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
    walkAt(walk, node->as.exprStmt.expr, position);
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
    walkAt(walk, node->as.if_.thenBranch, POSITION_BRANCH);
    walkAt(walk, node->as.if_.elseBranch, POSITION_BRANCH);
    break;
  case NODE_WHILE:
    walkNode(walk, node->as.while_.condition);
    walkLoopBody(walk, node->as.while_.body);
    break;
  case NODE_FOR:
    walkNode(walk, node->as.for_.init);
    walkNode(walk, node->as.for_.condition);
    walkNode(walk, node->as.for_.increment);
    walkLoopBody(walk, node->as.for_.body);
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

    for (int i = 0; i < node->as.struct_.fieldCount; i++) {
      visitMemberName(walk, node->as.struct_.fields[i].nameSpan, true,
                      FIELD_KEYWORDS, 2);
      walkNode(walk, node->as.struct_.fields[i].declaredType);
    }
    break;
  case NODE_STRUCT_INIT:
    if (node->as.structInit.variant == NULL)
      visitName(walk, &node->as.structInit.name, node->as.structInit.nameSpan,
                CURSOR_TYPES);

    walkNode(walk, node->as.structInit.variant);

    for (int i = 0; i < node->as.structInit.fieldCount; i++) {
      const StructInitFieldNode *field = &node->as.structInit.fields[i];

      visitFieldName(walk, node, &node->as.structInit.name,
                     node->as.structInit.variant, field->nameSpan);
      walkField(walk, field->nameSpan, field->value);
    }
    break;
  case NODE_IMPL:
    walkImpl(walk, &node->as.impl);
    break;
  case NODE_TRAIT:
    if (node->as.trait_.hasSupertrait)
      visitName(walk, &node->as.trait_.supertrait,
                node->as.trait_.supertraitSpan, CURSOR_TRAITS);

    walk->inImplOrTrait = true;

    for (int i = 0; i < node->as.trait_.methodCount; i++) {
      visitMemberName(walk, node->as.trait_.methods[i]->nameSpan, false,
                      METHOD_KEYWORDS, 1);
      walkFunction(walk, node->as.trait_.methods[i]);
    }

    walk->inImplOrTrait = false;
    break;
  case NODE_ARRAY:
    walkAll(walk, node->as.array.items, node->as.array.count);
    break;
  case NODE_TYPE:
    visitType(walk, &node->as.type_, allowsNever);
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
    walkReturnType(walk, node->as.typeFunction.returnType);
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

    for (int i = 0; i < node->as.patternStruct.fieldCount; i++) {
      const PatternFieldNode *field = &node->as.patternStruct.fields[i];

      visitFieldName(walk, node, &node->as.patternStruct.name, NULL,
                     field->nameSpan);
      walkField(walk, field->nameSpan, field->pattern);
    }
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

    for (int i = 0; i < node->as.patternVariant.itemCount; i++) {
      const AstNode *item = node->as.patternVariant.items[i];

      if (!node->as.patternVariant.isNamed) {
        walkNode(walk, item);
        continue;
      }

      Span name = node->as.patternVariant.itemNameSpans[i];

      visitFieldName(walk, node, NULL, node->as.patternVariant.variant, name);
      walkField(walk, name, item);
    }
    break;
  case NODE_MATCH:
    walkNode(walk, node->as.match_.value);
    for (int i = 0; i < node->as.match_.armCount; i++) {
      walk->inArm = true;
      walkNode(walk, node->as.match_.arms[i].pattern);
      walk->inArm = false;
      walkAt(walk, node->as.match_.arms[i].body, POSITION_BRANCH);
    }
    break;
  }
}

LspCursor lspCursorAt(const char *text, int offset) {
  LspCursor cursor = {.place = CURSOR_NOTHING,
                      .marked = markedText(text, offset),
                      .wordStart = offset,
                      .wordEnd = offset};
  Walk walk = {.cursor = &cursor};

  if (!findWord(cursor.marked, offset, &walk))
    return cursor;

  cursor.wordStart = walk.start;
  cursor.wordEnd = walk.end - (int)strlen(MARKER);

  int count = 0;
  bool hadError = false;
  Span end = {0};

  // The errors are published by the check of the document
  sourceErrorSetMuted(true);
  AstNode **ast = parse(cursor.marked, 0, &count, &hadError, &end);
  sourceErrorSetMuted(false);

  // With a brace missing or extra, the statements of a body can be read as top
  // level ones. Those are indented.
  for (int i = 0; i < count; i++)
    walkAt(&walk, ast[i],
           ast[i]->misplaced && ast[i]->span.startColumn > 0
               ? POSITION_STATEMENT
               : POSITION_TOP_LEVEL);

  astFreeAll();
  free(ast);
  return cursor;
}

void lspCursorFree(LspCursor *cursor) {
  free(cursor->marked);
  free(cursor->before);
  free(cursor->variant);

  for (int i = 0; i < cursor->writtenCount; i++)
    free(cursor->written[i]);

  free(cursor->written);
  *cursor = (LspCursor){0};
}
