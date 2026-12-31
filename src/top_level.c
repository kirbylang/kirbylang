#include <stdio.h>

#include "decl.h"
#include "error_position.h"
#include "operator_traits.h"
#include "source_error.h"
#include "stringset.h"
#include "top_level.h"

/* Names a comptime initializer may refer to. */
typedef struct {
  StringSet funs; // every top-level `fun`, wherever it is declared
  StringSet lets; // comptime `let`s declared above the current declaration
} ComptimeNames;

static void addName(StringSet *names, Token name) {
  name = declFullName(name);
  stringSetAdd(names, name.start, name.length);
}

static bool isDeclaration(const AstNode *node) {
  switch (node->kind) {
  case NODE_FUNCTION:
  case NODE_STRUCT:
  case NODE_IMPL:
  case NODE_TRAIT:
  case NODE_TYPE_ALIAS:
  case NODE_ENUM:
  case NODE_VAR_DECL:
  case NODE_PATTERN_DECL:
  case NODE_USE:
    return true;
  default:
    return false;
  }
}

/* True if the expression's value is fixed by the source text alone: it can't
 * call a function, read a `var`, or reach outside the program. This looks at
 * the shape of the tree. Nothing is evaluated. */
static bool isComptime(const AstNode *node, ComptimeNames *names) {
  switch (node->kind) {
  case NODE_ERROR: // already reported
  case NODE_LITERAL:
  case NODE_VARIANT:
    return true;
  case NODE_UNARY:
    return isComptime(node->as.unary.operand, names);
  case NODE_BINARY:
    return isComptime(node->as.binary.left, names) &&
           isComptime(node->as.binary.right, names);
  case NODE_GROUPING:
    return isComptime(node->as.grouping.inner, names);
  case NODE_AND:
  case NODE_OR:
  case NODE_OR_ELSE:
    return isComptime(node->as.logical.left, names) &&
           isComptime(node->as.logical.right, names);
  case NODE_TUPLE:
    for (int i = 0; i < node->as.tuple.count; i++) {
      if (!isComptime(node->as.tuple.items[i], names))
        return false;
    }
    return true;
  case NODE_ARRAY:
    for (int i = 0; i < node->as.array.count; i++) {
      if (!isComptime(node->as.array.items[i], names))
        return false;
    }
    return true;
  case NODE_CALL:
    // Building a variant with values runs no code of the program's own
    if (node->as.call.callee->kind != NODE_VARIANT)
      return false;
    for (int i = 0; i < node->as.call.argCount; i++) {
      if (!isComptime(node->as.call.args[i], names))
        return false;
    }
    return true;
  case NODE_STRUCT_INIT:
    for (int i = 0; i < node->as.structInit.fieldCount; i++) {
      if (!isComptime(node->as.structInit.fields[i].value, names))
        return false;
    }
    return true;
  case NODE_FUNCTION:
    // Creating a lambda is all that happens on load. Its body does not run.
    return node->as.function.isLambda;
  case NODE_VARIABLE: {
    Token name = declFullName(node->as.variable.name);
    return stringSetContains(&names->funs, name.start, name.length) ||
           stringSetContains(&names->lets, name.start, name.length);
  }
  default:
    return false;
  }
}

/* `[path:line:column] Error at 'x': message` */
static void errorAtToken(const Token *token, const char *message) {
  Span start = spanOfStart(token->line, token->column);
  start.fileId = (int)token->file - 1;
  sourceErrorAtSpan(start, token->start, token->length, message);
}

/* `[path:line:column] Error: message`, for nodes that have no token. */
static void errorAtSpan(Span span, const char *message) {
  sourceErrorAtSpan(span, NULL, 0, message);
}

/* `Error: message`, for problems with the file as a whole. */
static void errorNoLocation(const char *message) {
  sourceErrorWithoutPosition(message);
}

/* Checks one top-level `let` or `var`. Returns false if it was reported. */
static bool checkVarDecl(const VarDeclNode *decl, ComptimeNames *names) {
  const char *keyword = decl->isMutable ? "var" : "let";
  char message[96];

  if (decl->initializer == NULL) {
    snprintf(message, sizeof message,
             "A top-level '%s' must be assigned a comptime value.", keyword);
    errorAtToken(&decl->name, message);
    return false;
  }

  if (!isComptime(decl->initializer, names)) {
    snprintf(message, sizeof message,
             "A top-level '%s' can only be assigned a comptime value.",
             keyword);
    errorAtToken(&decl->name, message);
    return false;
  }

  // Only a `let` can be named by a later initializer. A `var` can change.
  if (!decl->isMutable) {
    addName(&names->lets, decl->name);
  }

  return true;
}

static void addPatternLet(const Token *name, void *context) {
  ComptimeNames *names = (ComptimeNames *)context;

  addName(&names->lets, *name);
}

/* Checks one top-level `let` or `var` with a pattern. It has no single name to
 * point at, so errors name the line. */
static bool checkPatternDecl(const AstNode *node, ComptimeNames *names) {
  const PatternDeclNode *decl = &node->as.patternDecl;
  const char *keyword = decl->isMutable ? "var" : "let";
  char message[96];

  if (decl->initializer == NULL || !isComptime(decl->initializer, names)) {
    snprintf(message, sizeof message,
             "A top-level '%s' can only be assigned a comptime value.",
             keyword);
    errorAtSpan(node->span, message);
    return false;
  }

  // Only a `let` can be named by a later initializer. A `var` can change.
  if (!decl->isMutable)
    astPatternForEachName(decl->pattern, addPatternLet, names);

  return true;
}

// A `main` in a `module` block is an ordinary function
static bool isNamedMain(const Token *name) {
  Token full = declFullName(*name);
  return tokenTextEquals(&full, "main");
}

/* `fun main(): unit`: no parameters, no generic parameters, returns unit. */
static bool isMainShape(const AstNode *node) {
  if (node->kind != NODE_FUNCTION)
    return false;

  const FunctionNode *fn = &node->as.function;

  if (fn->arity != 0 || fn->genericParamCount != 0)
    return false;

  const AstNode *returnType = fn->returnType;

  return returnType != NULL && returnType->kind == NODE_TYPE &&
         returnType->as.type_.genericArgCount == 0 &&
         tokenTextEquals(&returnType->as.type_.name, "unit");
}

/* An entry file needs a `main`, and it has to have the right shape. A `let` or
 * `var` named `main` is the wrong shape, not a missing one. */
typedef struct {
  bool found;
  bool ok;
} MainCheck;

/* A name a pattern declares can't be `main`, which has to be a function. */
static void checkPatternMain(const Token *name, void *context) {
  MainCheck *check = (MainCheck *)context;

  if (!isNamedMain(name))
    return;

  check->found = true;
  check->ok = false;
  errorAtToken(name, "'main' must be declared as 'fun main(): unit'.");
}

static bool checkMain(AstNode **ast, int count) {
  MainCheck check = {false, true};
  bool found = false;
  bool ok = true;

  for (int i = 0; i < count; i++) {
    const Token *name;

    if (ast[i]->kind == NODE_PATTERN_DECL) {
      astPatternForEachName(ast[i]->as.patternDecl.pattern, checkPatternMain,
                            &check);
      continue;
    }

    if (ast[i]->kind == NODE_FUNCTION)
      name = &ast[i]->as.function.name;
    else if (ast[i]->kind == NODE_VAR_DECL)
      name = &ast[i]->as.varDecl.name;
    else
      continue;

    if (!isNamedMain(name))
      continue;

    found = true;

    if (!isMainShape(ast[i])) {
      errorAtToken(name, "'main' must be declared as 'fun main(): unit'.");
      ok = false;
    }
  }

  found = found || check.found;
  ok = ok && check.ok;

  if (!found) {
    errorNoLocation(
        "No 'main' function. Running a file needs 'fun main(): unit'.");
    ok = false;
  }

  return ok;
}

bool topLevelCheck(AstNode **ast, int count, bool isEntryFile) {
  bool ok = true;

  ComptimeNames names;
  stringSetInit(&names.funs);
  stringSetInit(&names.lets);

  for (int i = 0; i < count; i++) {
    if (ast[i]->kind == NODE_FUNCTION) {
      addName(&names.funs, ast[i]->as.function.name);
    }
  }

  for (int i = 0; i < count; i++) {
    // Whether it is at the top level, and what it holds, is not known
    if (ast[i]->broken &&
        (!isDeclaration(ast[i]) || ast[i]->kind == NODE_VAR_DECL ||
         ast[i]->kind == NODE_PATTERN_DECL))
      continue;

    if (ast[i]->misplaced && !isDeclaration(ast[i]))
      continue;

    if (!isDeclaration(ast[i])) {
      // Statement nodes have a line but no token, so there is no `at 'x'`.
      errorAtSpan(ast[i]->span,
                  "Only declarations can appear at the top level of a file.");
      ok = false;
    } else if (ast[i]->kind == NODE_VAR_DECL) {
      if (!checkVarDecl(&ast[i]->as.varDecl, &names))
        ok = false;
    } else if (ast[i]->kind == NODE_PATTERN_DECL) {
      if (!checkPatternDecl(ast[i], &names))
        ok = false;
    }
  }

  stringSetFree(&names.funs);
  stringSetFree(&names.lets);

  if (isEntryFile && !checkMain(ast, count))
    ok = false;

  return ok;
}

/* The trait method that comparing two tuples calls, or NULL. */
static const OperatorTrait *tupleMethod(const TupleComparison *tuple) {
  for (int i = 0; tuple != NULL && i < tuple->count; i++) {
    const OperatorTrait *method = tuple->items[i].traitDispatch != NULL
                                      ? tuple->items[i].traitDispatch
                                      : tupleMethod(tuple->items[i].tuple);

    if (method != NULL)
      return method;
  }

  return NULL;
}

static bool checkOperator(const Token *op, const OperatorTrait *method,
                          const char *keyword) {
  char message[160];

  if (method == NULL)
    return true;

  snprintf(message, sizeof message,
           "A top-level '%s' can only be assigned a comptime value, and '%.*s' "
           "calls '%s.%s' here.",
           keyword, op->length, op->start, method->trait, method->method);
  errorAtToken(op, message);
  return false;
}

/* Checks every operator in a value that isComptime() accepted, so it has the
 * same cases. */
static bool checkOperators(const AstNode *node, const char *keyword) {
  bool ok = true;

  switch (node->kind) {
  case NODE_UNARY:
    ok = checkOperator(&node->as.unary.op, node->as.unary.traitDispatch,
                       keyword);
    return checkOperators(node->as.unary.operand, keyword) && ok;
  case NODE_BINARY: {
    const BinaryNode *binary = &node->as.binary;

    ok = checkOperators(binary->left, keyword);
    ok = checkOperator(&binary->op,
                       binary->traitDispatch != NULL
                           ? binary->traitDispatch
                           : tupleMethod(binary->tupleComparison),
                       keyword) &&
         ok;
    return checkOperators(binary->right, keyword) && ok;
  }
  case NODE_GROUPING:
    return checkOperators(node->as.grouping.inner, keyword);
  case NODE_AND:
  case NODE_OR:
  case NODE_OR_ELSE:
    ok = checkOperators(node->as.logical.left, keyword);
    return checkOperators(node->as.logical.right, keyword) && ok;
  case NODE_TUPLE:
    for (int i = 0; i < node->as.tuple.count; i++)
      ok = checkOperators(node->as.tuple.items[i], keyword) && ok;
    return ok;
  case NODE_ARRAY:
    for (int i = 0; i < node->as.array.count; i++)
      ok = checkOperators(node->as.array.items[i], keyword) && ok;
    return ok;
  case NODE_CALL:
    for (int i = 0; i < node->as.call.argCount; i++)
      ok = checkOperators(node->as.call.args[i], keyword) && ok;
    return ok;
  case NODE_STRUCT_INIT:
    for (int i = 0; i < node->as.structInit.fieldCount; i++)
      ok = checkOperators(node->as.structInit.fields[i].value, keyword) && ok;
    return ok;
  default:
    return true;
  }
}

bool topLevelCheckOperators(AstNode **ast, int count) {
  bool ok = true;

  for (int i = 0; i < count; i++) {
    const AstNode *value = NULL;
    bool isMutable = false;

    if (ast[i]->broken)
      continue;

    if (ast[i]->kind == NODE_VAR_DECL) {
      value = ast[i]->as.varDecl.initializer;
      isMutable = ast[i]->as.varDecl.isMutable;
    } else if (ast[i]->kind == NODE_PATTERN_DECL) {
      value = ast[i]->as.patternDecl.initializer;
      isMutable = ast[i]->as.patternDecl.isMutable;
    }

    if (value != NULL && !checkOperators(value, isMutable ? "var" : "let"))
      ok = false;
  }

  return ok;
}
