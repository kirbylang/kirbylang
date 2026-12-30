#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "common.h"
#include "lsp_indent.h"
#include "lsp_selection.h"
#include "parser.h"
#include "scanner.h"
#include "source_error.h"

typedef struct {
  const char *text;
  LspSelection *selection;
  // The ones around the node that is looked at
  LspStatement statement;
  LspByteRange declaration;
  // The function, method or lambda, or NULL
  const FunctionNode *function;
  LspByteRange functionRange;
  // The function or method that is not in another one, or NULL
  const FunctionNode *outerFunction;
  // The `impl` of the method, or NULL
  const AstNode *impl;
  // The bodies of the loops, of which those of the function are the ones from
  // `functionLoops`
  LspByteRanges loops;
  int functionLoops;
} Walk;

static void addRange(LspByteRanges *ranges, LspByteRange range) {
  ranges->items = realloc(ranges->items,
                          sizeof(LspByteRange) * (size_t)(ranges->count + 1));

  if (ranges->items == NULL) {
    fputs("Not enough memory to read a selection.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  ranges->items[ranges->count++] = range;
}

static bool isBlank(char c) {
  return c == ' ' || c == '\t' || c == '\r' || c == '\n';
}

static LspByteRange rangeOf(Span span) {
  return (LspByteRange){span.startOffset, span.endOffset};
}

static bool isSelected(const Walk *walk, Span span) {
  LspByteRange range = walk->selection->range;

  return span.startOffset == range.start && span.endOffset == range.end;
}

static void walkNode(Walk *walk, const AstNode *node);

static void walkAll(Walk *walk, AstNode *const *nodes, int count) {
  for (int i = 0; nodes != NULL && i < count; i++)
    walkNode(walk, nodes[i]);
}

// Records `node` when it is the selected expression
static void visitExpression(Walk *walk, const AstNode *node) {
  if (node->broken || !isSelected(walk, node->span))
    return;

  walk->selection->isExpression = true;
  walk->selection->statement = walk->statement;
  walk->selection->declaration = walk->declaration;
}

// Walks a node that a new statement can go in front of
static void walkStatement(Walk *walk, const AstNode *node, bool isDiscarded) {
  if (node == NULL)
    return;

  LspStatement outer = walk->statement;

  walk->statement =
      (LspStatement){.range = rangeOf(node->span), .isDiscarded = isDiscarded};
  walkNode(walk, node);
  walk->statement = outer;
}

// Walks a node that can be a block, or can be written without braces
static void walkBody(Walk *walk, const AstNode *body, bool isDiscarded) {
  if (body == NULL)
    return;

  LspStatement outer = walk->statement;
  LspByteRange range = rangeOf(body->span);

  if (isDiscarded) {
    int next = range.end;

    while (isBlank(walk->text[next]))
      next++;

    if (walk->text[next] == ';')
      range.end = next + 1;
  }

  walk->statement = (LspStatement){
      .range = range, .needsBraces = true, .isDiscarded = isDiscarded};
  walkNode(walk, body);
  walk->statement = outer;
}

// Whether the byte `at` is in a comment, when `from` is outside of one and only
// blanks, `;` and comments are between them. The end of a line is not.
static bool isInComment(const char *text, int from, int at) {
  bool isComment = false;

  for (int i = from; i < at; i++) {
    if (text[i] == '\n')
      isComment = false;
    else if (text[i] == '/')
      isComment = true;
  }

  return isComment && text[at] != '\n' && text[at] != '\0';
}

// The byte offset of the first `{` token from `from` on, or -1
static int braceAfter(const char *text, int from) {
  Scanner scanner;

  initScanner(&scanner, text + from);

  Token token = scanToken(&scanner);

  while (token.type != TOKEN_LEFT_BRACE && token.type != TOKEN_EOF)
    token = scanToken(&scanner);

  return token.type == TOKEN_EOF ? -1 : (int)(token.start - text);
}

// The byte offset of what follows `from`, without blanks and comments
static int codeAfter(const char *text, int from) {
  Scanner scanner;

  initScanner(&scanner, text + from);
  return (int)(scanToken(&scanner).start - text);
}

// Whether the selection is in `node`, whose braces start after `from`. Fills in
// `braces` with where they are.
static bool findBraces(const Walk *walk, const AstNode *node, int from,
                       LspBraces *braces) {
  LspByteRange range = rangeOf(node->span);
  LspByteRange selected = walk->selection->range;
  int open = braceAfter(walk->text, from);

  if (selected.start < range.start || selected.end > range.end || open < 0 ||
      open >= range.end - 1 || walk->text[range.end - 1] != '}')
    return false;

  *braces = (LspBraces){.range = range, .open = open, .close = range.end - 1};
  return true;
}

static void addBraces(LspBracesList *list, LspBraces braces) {
  list->items =
      realloc(list->items, sizeof(LspBraces) * (size_t)(list->count + 1));

  if (list->items == NULL) {
    fputs("Not enough memory to read a selection.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  list->items[list->count++] = braces;
}

// Whether an arm can follow one with this body and no comma, by the rules of
// the parser
static bool endsArm(const char *text, const AstNode *body) {
  switch (body->kind) {
  case NODE_RETURN:
  case NODE_BREAK:
  case NODE_CONTINUE:
  case NODE_WHILE:
  case NODE_FOR:
    return true;
  case NODE_BLOCK:
  case NODE_IF:
  case NODE_MATCH:
    return text[body->span.endOffset - 1] == '}';
  default:
    return false;
  }
}

static void visitMatch(Walk *walk, const AstNode *node) {
  const MatchNode *match = &node->as.match_;
  LspBraces braces;

  if (!findBraces(walk, node, match->value->span.endOffset, &braces))
    return;

  if (match->armCount > 0) {
    const MatchArmNode *first = &match->arms[0];
    const MatchArmNode *last = &match->arms[match->armCount - 1];
    int end = last->body->span.endOffset;

    braces.first = (LspByteRange){first->pattern->span.startOffset,
                                  first->body->span.endOffset};
    braces.last = (LspByteRange){last->pattern->span.startOffset, end};
    braces.lastNeedsComma = !endsArm(walk->text, last->body) &&
                            walk->text[codeAfter(walk->text, end)] != ',';
  }

  addBraces(&walk->selection->matches, braces);
}

static void visitLiteral(Walk *walk, const AstNode *node) {
  const StructInitNode *init = &node->as.structInit;
  LspBraces braces;

  if (init->variant != NULL ||
      !findBraces(walk, node, init->nameSpan.endOffset, &braces))
    return;

  LspLiteral *literal = &walk->selection->literal;

  free(literal->fields.items);
  *literal = (LspLiteral){.typeName = rangeOf(init->nameSpan)};
  walk->selection->isInLiteral = true;

  if (walk->impl != NULL)
    literal->implTarget = rangeOf(walk->impl->as.impl.targetNameSpan);

  for (int i = 0; i < init->fieldCount; i++) {
    LspByteRange field = rangeOf(init->fields[i].nameSpan);

    addRange(&literal->fields, field);

    if (init->fields[i].value != NULL)
      field.end = init->fields[i].value->span.endOffset;

    if (i == 0)
      braces.first = field;

    braces.last = field;
  }

  braces.lastNeedsComma =
      init->fieldCount > 0 &&
      walk->text[codeAfter(walk->text, braces.last.end)] != ',';
  literal->braces = braces;
}

static bool alwaysReturns(const AstNode *node);

static bool blockAlwaysReturns(const BlockNode *block) {
  for (int i = 0; i < block->count; i++) {
    if (alwaysReturns(block->stmts[i]))
      return true;
  }

  return alwaysReturns(block->value);
}

// Whether every path through `node` ends in a `return`, by the rules of the
// type checker
static bool alwaysReturns(const AstNode *node) {
  if (node == NULL)
    return false;

  switch (node->kind) {
  case NODE_RETURN:
    return true;
  case NODE_BLOCK:
    return blockAlwaysReturns(&node->as.block);
  case NODE_IF:
    return alwaysReturns(node->as.if_.thenBranch) &&
           alwaysReturns(node->as.if_.elseBranch);
  case NODE_MATCH:
    for (int i = 0; i < node->as.match_.armCount; i++) {
      if (!alwaysReturns(node->as.match_.arms[i].body))
        return false;
    }

    return node->as.match_.armCount > 0;
  default:
    return false;
  }
}

static int firstStatementOf(const FunctionNode *function) {
  const BlockNode *body = &function->body;

  if (function->exprBody != NULL) {
    if (function->exprBody->kind != NODE_BLOCK)
      return -1;

    body = &function->exprBody->as.block;
  }

  const AstNode *first = body->count > 0 ? body->stmts[0] : body->value;

  return first != NULL ? first->span.startOffset : -1;
}

// Records how much further the body of `function` is indented than its first
// line, when the selection is in it
static void visitIndentation(Walk *walk, const FunctionNode *function) {
  LspByteRange range = rangeOf(astFunctionSpan(function));
  LspByteRange selected = walk->selection->range;
  int first = firstStatementOf(function);

  if (first < 0 || selected.start < range.start || selected.end > range.end ||
      !lspStartsLine(walk->text, first))
    return;

  LspByteRange outer = lspIndentationOf(walk->text, range.start);
  LspByteRange inner = lspIndentationOf(walk->text, first);

  inner.start += outer.end - outer.start;

  if (inner.end > inner.start)
    walk->selection->indentStep = inner;
}

static LspImpl implOf(const char *text, const AstNode *node) {
  const ImplNode *impl = &node->as.impl;
  LspImpl result = {.range = rangeOf(node->span),
                    .targetName = rangeOf(impl->targetNameSpan),
                    .isOfTrait = impl->hasTraitName};
  Scanner scanner;

  result.target.start = result.targetName.start;
  initScanner(&scanner, text + result.target.start);

  Token token = scanToken(&scanner);

  while (token.type != TOKEN_LEFT_BRACE && token.type != TOKEN_EOF) {
    result.target.end = (int)(token.start - text) + token.length;
    token = scanToken(&scanner);
  }

  return result;
}

// Records the statements of `block` that the selection covers, unless it covers
// none or only a part of one
static void visitBlock(Walk *walk, const BlockNode *block) {
  LspByteRange selected = walk->selection->range;
  LspByteRange range = selected;
  bool isValueSelected = false;
  bool canAlwaysReturn = false;
  // The ends of the code before the selection and of the code in it
  int before = block->span.startOffset + 1;
  int last = -1;

  if (selected.start < before || selected.end >= block->span.endOffset)
    return;

  for (int i = 0; i <= block->count; i++) {
    const AstNode *node = i < block->count ? block->stmts[i] : block->value;

    if (node == NULL || node->span.startOffset >= selected.end)
      break;

    if (node->span.endOffset <= selected.start) {
      before = node->span.endOffset;
      continue;
    }

    if (node->broken || node->span.startOffset < selected.start ||
        node->span.endOffset > selected.end)
      return;

    last = node->span.endOffset;
    isValueSelected = i == block->count;
    canAlwaysReturn = canAlwaysReturn || alwaysReturns(node);
  }

  if (last < 0 || isInComment(walk->text, before, selected.start) ||
      isInComment(walk->text, last, selected.end))
    return;

  if (last == selected.end && walk->text[last - 1] != ';') {
    int next = last;

    while (isBlank(walk->text[next]))
      next++;

    if (walk->text[next] == ';')
      range.end = next + 1;
  }

  const FunctionNode *function = walk->function;
  const FunctionNode *outer = walk->outerFunction;
  bool isLast = block->value != NULL
                    ? isValueSelected
                    : last == block->stmts[block->count - 1]->span.endOffset;
  bool isBody =
      function != NULL &&
      (block == &function->body ||
       (function->exprBody != NULL && block == &function->exprBody->as.block));
  LspStatements *statements = &walk->selection->statements;

  walk->selection->isStatements = true;
  walk->selection->declaration = walk->declaration;
  *statements = (LspStatements){
      .range = range,
      .reachEnd = isBody && isLast,
      .alwaysReturn = canAlwaysReturn,
      .areInMethod = walk->impl != NULL,
      .function = walk->functionRange,
      .firstStatement = outer != NULL ? firstStatementOf(outer) : -1};

  if (walk->impl != NULL)
    statements->impl = implOf(walk->text, walk->impl);

  if (isValueSelected)
    statements->value = rangeOf(block->value->span);

  if (function != NULL && function->returnType != NULL)
    statements->returnType = rangeOf(function->returnType->span);

  for (int i = 0; outer != NULL && i < outer->genericParamCount; i++)
    addRange(&statements->typeParameters, rangeOf(outer->genericParamSpans[i]));

  for (int i = 0; i < walk->loops.count; i++)
    addRange(&statements->loops, walk->loops.items[i]);
}

// Records a `return`, `break` or `continue` in the selected statements that
// leaves what starts at `target`
static void visitJump(Walk *walk, Span span, int target, bool *jumps) {
  LspByteRange range = walk->selection->statements.range;

  if (walk->selection->isStatements && span.startOffset >= range.start &&
      span.startOffset < range.end && target < range.start)
    *jumps = true;
}

static void visitLoopJump(Walk *walk, Span span) {
  if (walk->loops.count > walk->functionLoops)
    visitJump(walk, span, walk->loops.items[walk->loops.count - 1].start,
              &walk->selection->statements.leaveLoop);
}

static void walkBlock(Walk *walk, const BlockNode *block) {
  visitBlock(walk, block);

  for (int i = 0; i < block->count; i++)
    walkStatement(walk, block->stmts[i], /*isDiscarded=*/true);

  walkStatement(walk, block->value, /*isDiscarded=*/false);
}

static void walkFunction(Walk *walk, const FunctionNode *function) {
  Walk outer = *walk;

  if (walk->outerFunction == NULL) {
    walk->outerFunction = function;
    visitIndentation(walk, function);
  }

  walk->function = function;
  walk->functionRange = rangeOf(astFunctionSpan(function));
  walk->functionLoops = walk->loops.count;

  if (function->exprBody != NULL)
    walkBody(walk, function->exprBody, /*isDiscarded=*/false);
  else
    walkBlock(walk, &function->body);

  walk->function = outer.function;
  walk->functionRange = outer.functionRange;
  walk->outerFunction = outer.outerFunction;
  walk->functionLoops = outer.functionLoops;
}

static void walkLoopBody(Walk *walk, const AstNode *body) {
  addRange(&walk->loops, rangeOf(body->span));
  walkBody(walk, body, /*isDiscarded=*/true);
  walk->loops.count--;
}

static void walkImpl(Walk *walk, const AstNode *node) {
  const ImplNode *impl = &node->as.impl;

  walk->impl = node;

  for (int i = 0; i < impl->methodCount; i++) {
    walk->declaration = rangeOf(astFunctionSpan(impl->methods[i]));
    walkFunction(walk, impl->methods[i]);
  }

  walk->impl = NULL;
}

// An `if` after an `else` is part of the first one: a statement can't go
// between them
static void walkIf(Walk *walk, const IfNode *node, bool isDiscarded) {
  walkNode(walk, node->condition);
  walkBody(walk, node->thenBranch, isDiscarded);

  if (node->elseBranch != NULL && node->elseBranch->kind == NODE_IF)
    walkIf(walk, &node->elseBranch->as.if_, isDiscarded);
  else
    walkBody(walk, node->elseBranch, isDiscarded);
}

// Without the call around it, a name can mean something else. `@println` then
// does not print through Display, and a method loses its value.
static void walkCallee(Walk *walk, const AstNode *callee) {
  switch (callee->kind) {
  case NODE_VARIABLE:
  case NODE_VARIANT:
    break;
  case NODE_GET:
    walkNode(walk, callee->as.get.object);
    break;
  default:
    walkNode(walk, callee);
    break;
  }
}

// The name of what is called, or an empty range when it is not a name
static LspByteRange calledName(const AstNode *callee) {
  if (callee->kind == NODE_VARIABLE)
    return rangeOf(callee->as.variable.nameSpan);
  if (callee->kind == NODE_GET)
    return rangeOf(callee->as.get.nameSpan);

  return (LspByteRange){0};
}

static void walkCall(Walk *walk, const AstNode *node) {
  const CallNode *call = &node->as.call;
  LspNameSources *names = &walk->selection->names;

  if (isSelected(walk, node->span))
    names->called = calledName(call->callee);

  walkCallee(walk, call->callee);

  for (int i = 0; i < call->argCount; i++) {
    if (isSelected(walk, call->args[i]->span)) {
      names->argumentOf = calledName(call->callee);
      names->argument = i;

      if (call->callee->kind == NODE_GET)
        names->argumentObject = rangeOf(call->callee->as.get.object->span);
    }

    walkNode(walk, call->args[i]);
  }
}

static void walkFieldValue(Walk *walk, const StructInitFieldNode *field) {
  walkNode(walk, field->value);

  if (field->value != NULL && isSelected(walk, field->nameSpan))
    walk->selection->isShorthand = true;
}

// Whether a part of an interpolated string is its text, and not a string in
// `{}`, which has quotes
static bool isInterpolatedText(const Walk *walk, const AstNode *part) {
  if (part->kind != NODE_LITERAL || part->as.literal.kind != LITERAL_STRING)
    return false;

  const char *start = walk->text + part->span.startOffset;
  const char *last = walk->text + part->span.endOffset - 1;
  const char *quote = *start == '$' ? start + 1 : start;

  return quote >= last || *quote != '"' || *last != '"';
}

// Has no default case, so the compiler warns about a new kind of node
static void walkNode(Walk *walk, const AstNode *node) {
  if (node == NULL)
    return;

  switch (node->kind) {
  case NODE_MODULE:
    for (int i = 0; i < node->as.module.itemCount; i++) {
      const AstNode *item = node->as.module.items[i];

      walk->declaration = rangeOf(item->span);
      walkStatement(walk, item, /*isDiscarded=*/true);
    }
    break;
  case NODE_ERROR:
  case NODE_USE:
  case NODE_STRUCT:
  case NODE_ENUM:
  // Its methods have no bodies
  case NODE_TRAIT:
  case NODE_TYPE:
  case NODE_TYPE_ALIAS:
  case NODE_TYPE_FUNCTION:
  case NODE_TYPE_LIST:
  case NODE_TYPE_ARRAY:
  case NODE_TYPE_TUPLE:
  case NODE_PATTERN_NAME:
  case NODE_PATTERN_STRUCT:
  case NODE_PATTERN_TUPLE:
  case NODE_PATTERN_ARRAY:
  case NODE_PATTERN_WILDCARD:
  case NODE_PATTERN_LITERAL:
  case NODE_PATTERN_VARIANT:
  case NODE_COUNT:
    break;
  case NODE_BREAK:
  case NODE_CONTINUE:
    visitLoopJump(walk, node->span);
    break;
  case NODE_LITERAL:
  case NODE_VARIABLE:
  case NODE_VARIANT:
  case NODE_SELF:
    visitExpression(walk, node);
    break;
  case NODE_UNARY:
    visitExpression(walk, node);
    walkNode(walk, node->as.unary.operand);
    break;
  case NODE_BINARY:
    visitExpression(walk, node);
    walkNode(walk, node->as.binary.left);
    walkNode(walk, node->as.binary.right);
    break;
  case NODE_GROUPING:
    visitExpression(walk, node);
    walkNode(walk, node->as.grouping.inner);
    break;
  case NODE_ASSIGN:
    visitExpression(walk, node);
    addRange(&walk->selection->assignedNames,
             rangeOf(node->as.assign.nameSpan));
    walkNode(walk, node->as.assign.value);
    break;
  case NODE_AND:
  case NODE_OR:
  case NODE_OR_ELSE:
    visitExpression(walk, node);
    walkNode(walk, node->as.logical.left);
    walkNode(walk, node->as.logical.right);
    break;
  case NODE_CALL:
    visitExpression(walk, node);
    walkCall(walk, node);
    break;
  case NODE_GET:
    visitExpression(walk, node);

    if (isSelected(walk, node->span))
      walk->selection->names.field = rangeOf(node->as.get.nameSpan);

    walkNode(walk, node->as.get.object);
    break;
  case NODE_SET:
    visitExpression(walk, node);
    walkNode(walk, node->as.set.object);
    walkNode(walk, node->as.set.value);
    break;
  case NODE_INDEX_GET:
    visitExpression(walk, node);
    walkNode(walk, node->as.indexGet.object);
    walkNode(walk, node->as.indexGet.index);
    break;
  case NODE_INDEX_SET:
    visitExpression(walk, node);
    walkNode(walk, node->as.indexSet.object);
    walkNode(walk, node->as.indexSet.index);
    walkNode(walk, node->as.indexSet.value);
    break;
  case NODE_ARRAY:
    visitExpression(walk, node);
    walkAll(walk, node->as.array.items, node->as.array.count);
    break;
  case NODE_TUPLE:
    visitExpression(walk, node);
    walkAll(walk, node->as.tuple.items, node->as.tuple.count);
    break;
  case NODE_CAST:
    visitExpression(walk, node);
    walkNode(walk, node->as.cast.expr);
    break;
  case NODE_STRUCT_INIT:
    visitExpression(walk, node);
    visitLiteral(walk, node);

    for (int i = 0; i < node->as.structInit.fieldCount; i++)
      walkFieldValue(walk, &node->as.structInit.fields[i]);
    break;
  case NODE_INTERP_STRING:
    visitExpression(walk, node);

    for (int i = 0; i < node->as.interpString.count; i++) {
      const AstNode *part = node->as.interpString.parts[i].expr;

      if (!isInterpolatedText(walk, part))
        walkNode(walk, part);
    }
    break;
  case NODE_BLOCK:
    visitExpression(walk, node);
    walkBlock(walk, &node->as.block);
    break;
  case NODE_IF:
    visitExpression(walk, node);
    walkIf(walk, &node->as.if_,
           walk->statement.isDiscarded &&
               walk->statement.range.start == node->span.startOffset);
    break;
  case NODE_MATCH:
    visitExpression(walk, node);
    visitMatch(walk, node);
    walkNode(walk, node->as.match_.value);

    for (int i = 0; i < node->as.match_.armCount; i++)
      walkBody(walk, node->as.match_.arms[i].body, /*isDiscarded=*/false);
    break;
  case NODE_FUNCTION:
    if (node->as.function.isLambda)
      visitExpression(walk, node);

    if (walk->declaration.start != node->span.startOffset)
      addRange(&walk->selection->localFunctions, rangeOf(node->span));

    walkFunction(walk, &node->as.function);
    break;
  case NODE_EXPR_STMT:
    walkNode(walk, node->as.exprStmt.expr);
    break;
  case NODE_VAR_DECL:
    walkNode(walk, node->as.varDecl.initializer);
    break;
  case NODE_PATTERN_DECL:
    walkNode(walk, node->as.patternDecl.initializer);
    break;
  case NODE_WHILE:
    walkNode(walk, node->as.while_.condition);
    walkLoopBody(walk, node->as.while_.body);
    break;
  case NODE_FOR:
    walkNode(walk, node->as.for_.init);

    // The parser writes a condition that is left out as a `true` that covers
    // the `for`
    if (node->as.for_.condition->span.startOffset != node->span.startOffset)
      walkNode(walk, node->as.for_.condition);

    walkNode(walk, node->as.for_.increment);
    walkLoopBody(walk, node->as.for_.body);
    break;
  case NODE_RETURN:
    visitJump(walk, node->span, walk->functionRange.start,
              &walk->selection->statements.canReturn);
    walkNode(walk, node->as.return_.value);
    break;
  case NODE_IMPL:
    walkImpl(walk, node);
    break;
  }
}

LspSelection lspSelectionIn(const char *text, LspTextRange range) {
  LspSelection selection = {
      .range = {lspByteOffsetFromPosition(text, range.start),
                lspByteOffsetFromPosition(text, range.end)}};
  LspByteRange *selected = &selection.range;

  while (selected->start < selected->end && isBlank(text[selected->start]))
    selected->start++;

  while (selected->start < selected->end && isBlank(text[selected->end - 1]))
    selected->end--;

  int count = 0;
  bool hadError = false;
  Span end = {0};

  // The errors are published by the check of the document
  sourceErrorSetMuted(true);
  AstNode **ast = parse(text, 0, &count, &hadError, &end);
  sourceErrorSetMuted(false);

  Walk walk = {.text = text, .selection = &selection};

  for (int i = 0; i < count; i++) {
    walk.declaration = rangeOf(ast[i]->span);
    walkStatement(&walk, ast[i], /*isDiscarded=*/true);
  }

  astFreeAll();
  free(ast);
  free(walk.loops.items);
  return selection;
}

void lspSelectionFree(LspSelection *selection) {
  free(selection->statements.typeParameters.items);
  free(selection->statements.loops.items);
  free(selection->matches.items);
  free(selection->literal.fields.items);
  free(selection->localFunctions.items);
  free(selection->assignedNames.items);
  *selection = (LspSelection){0};
}
