#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "definite_assignment.h"
#include "typecheck.h"

typedef struct {
  int *slots;
  int count;
  int capacity;
} SlotSet;

// The state at one point of the program. A point that can't be reached counts
// every variable as assigned.
typedef struct {
  SlotSet assigned;
  bool reachable;
} LocalState;

// A variable in scope. Each declaration has its own slot, so a variable and
// one that shadows it are tracked apart.
typedef struct {
  char *name;
  int length;
  int slot;
} Variable;

// Where the `break`s and `continue`s of the innermost loop collect their states
typedef struct {
  LocalState breakState;
  LocalState continueState;
} Loop;

struct DefiniteAssignmentPass {
  Variable *variables; // innermost last
  int count;
  int capacity;
  int nextSlot;
  LocalState state;
  Loop *loop;
  DefiniteAssignmentPass *beforeProgram;
};

static void visit(DefiniteAssignmentPass *daa, AstNode *node);
static void visitCondition(DefiniteAssignmentPass *daa, AstNode *node,
                           LocalState *stateWhenTrue,
                           LocalState *stateWhenFalse);

static void *growArray(void *array, int *capacity, size_t itemSize) {
  *capacity = *capacity < 8 ? 8 : *capacity * 2;

  void *grown = realloc(array, itemSize * (size_t)*capacity);

  if (grown == NULL) {
    fprintf(stderr, "Out of memory in definite assignment analysis.\n");
    exit(1);
  }

  return grown;
}

static bool slotSetContains(const SlotSet *set, int slot) {
  for (int i = 0; i < set->count; i++) {
    if (set->slots[i] == slot)
      return true;
  }

  return false;
}

static void slotSetAdd(SlotSet *set, int slot) {
  if (slotSetContains(set, slot))
    return;

  if (set->count == set->capacity)
    set->slots = growArray(set->slots, &set->capacity, sizeof(int));

  set->slots[set->count++] = slot;
}

// Makes `set` the same as `other`, whose slots are all different already
static void slotSetCopy(SlotSet *set, const SlotSet *other) {
  while (set->capacity < other->count)
    set->slots = growArray(set->slots, &set->capacity, sizeof(int));

  if (other->count > 0)
    memcpy(set->slots, other->slots, sizeof(int) * (size_t)other->count);

  set->count = other->count;
}

// Keeps only the slots that are also in `other`
static void slotSetIntersect(SlotSet *set, const SlotSet *other) {
  int kept = 0;

  for (int i = 0; i < set->count; i++) {
    if (slotSetContains(other, set->slots[i]))
      set->slots[kept++] = set->slots[i];
  }

  set->count = kept;
}

static LocalState unreachableState(void) {
  return (LocalState){.assigned = {0}, .reachable = false};
}

// Reachable, with nothing assigned
static LocalState topState(void) {
  return (LocalState){.assigned = {0}, .reachable = true};
}

static void freeState(LocalState *state) {
  free(state->assigned.slots);
  *state = unreachableState();
}

// Where paths meet, a variable is assigned only when it is assigned on every
// path that can be reached
static void join(LocalState *self, const LocalState *other) {
  if (!other->reachable)
    return;

  if (self->reachable) {
    slotSetIntersect(&self->assigned, &other->assigned);
    return;
  }

  self->reachable = true;
  slotSetCopy(&self->assigned, &other->assigned);
}

static LocalState cloneState(const LocalState *state) {
  LocalState clone = unreachableState();
  join(&clone, state);
  return clone;
}

// Replaces the current state, taking ownership of `state`
static void setState(DefiniteAssignmentPass *daa, LocalState state) {
  freeState(&daa->state);
  daa->state = state;
}

// The state after `return`, `break`, `continue`, or a call that never returns
static void setUnreachable(DefiniteAssignmentPass *daa) {
  setState(daa, unreachableState());
}

// The slot of the variable `name` refers to, or -1 when it isn't tracked
static int variableSlot(DefiniteAssignmentPass *daa, const Token *name) {
  for (int i = daa->count - 1; i >= 0; i--) {
    Variable *variable = &daa->variables[i];

    if (variable->length == name->length &&
        memcmp(variable->name, name->start, (size_t)name->length) == 0)
      return variable->slot;
  }

  return -1;
}

static void assign(DefiniteAssignmentPass *daa, int slot) {
  if (slot != -1)
    slotSetAdd(&daa->state.assigned, slot);
}

static void checkAssigned(DefiniteAssignmentPass *daa, Token *name) {
  int slot = variableSlot(daa, name);

  if (slot != -1 && daa->state.reachable &&
      !slotSetContains(&daa->state.assigned, slot))
    typchkErrorAtTokenFmt(name, "'%.*s' might not be assigned yet.",
                          name->length, name->start);
}

// The name is copied, as a REPL session outlives the source text
static void pushVariable(DefiniteAssignmentPass *daa, const char *name,
                         int length, int slot) {
  if (daa->count == daa->capacity)
    daa->variables =
        growArray(daa->variables, &daa->capacity, sizeof(Variable));

  char *copy = malloc((size_t)length + 1);

  if (copy == NULL) {
    fprintf(stderr, "Out of memory in definite assignment analysis.\n");
    exit(1);
  }

  memcpy(copy, name, (size_t)length);
  copy[length] = '\0';

  daa->variables[daa->count++] =
      (Variable){.name = copy, .length = length, .slot = slot};
}

// A new variable, not assigned yet
static int createSlot(DefiniteAssignmentPass *daa, const Token *name) {
  int slot = daa->nextSlot++;
  pushVariable(daa, name->start, name->length, slot);
  return slot;
}

// A new variable that has a value from the start
static void createAssignedSlot(DefiniteAssignmentPass *daa, const Token *name) {
  assign(daa, createSlot(daa, name));
}

// Forgets the variables declared since the scope held `mark` of them
static void endScope(DefiniteAssignmentPass *daa, int mark) {
  while (daa->count > mark)
    free(daa->variables[--daa->count].name);
}

static void visitPattern(DefiniteAssignmentPass *daa, AstNode *pattern) {
  switch (pattern->kind) {
  case NODE_PATTERN_NAME:
    createAssignedSlot(daa, &pattern->as.patternName.name);
    break;
  case NODE_PATTERN_STRUCT:
    for (int i = 0; i < pattern->as.patternStruct.fieldCount; i++)
      visitPattern(daa, pattern->as.patternStruct.fields[i].pattern);
    break;
  case NODE_PATTERN_TUPLE:
    for (int i = 0; i < pattern->as.patternTuple.count; i++)
      visitPattern(daa, pattern->as.patternTuple.items[i]);
    break;
  case NODE_PATTERN_ARRAY:
    for (int i = 0; i < pattern->as.patternArray.count; i++)
      visitPattern(daa, pattern->as.patternArray.items[i]);
    break;
  case NODE_PATTERN_VARIANT:
    for (int i = 0; i < pattern->as.patternVariant.itemCount; i++)
      visitPattern(daa, pattern->as.patternVariant.items[i]);
    break;
  default:
    break;
  }
}

static void visitScoped(DefiniteAssignmentPass *daa, AstNode *node) {
  int mark = daa->count;
  visit(daa, node);
  endScope(daa, mark);
}

static void visitStatements(DefiniteAssignmentPass *daa, BlockNode *block) {
  for (int i = 0; i < block->count; i++)
    visit(daa, block->stmts[i]);
}

static void visitBlock(DefiniteAssignmentPass *daa, BlockNode *block) {
  int mark = daa->count;

  visitStatements(daa, block);
  visit(daa, block->value);

  endScope(daa, mark);
}

// A function body starts with what is assigned where the function is written,
// and nothing it assigns counts outside of it
static void visitFunction(DefiniteAssignmentPass *daa, FunctionNode *fn) {
  LocalState outerState = cloneState(&daa->state);
  Loop *outerLoop = daa->loop;
  daa->loop = NULL;

  int mark = daa->count;

  for (int i = 0; i < fn->arity; i++)
    createAssignedSlot(daa, &fn->params[i]);

  if (fn->exprBody != NULL)
    visit(daa, fn->exprBody);
  else
    visitBlock(daa, &fn->body);

  endScope(daa, mark);

  daa->loop = outerLoop;
  setState(daa, outerState);
}

// `while` and `for`. A loop is left when its condition is false, or through a
// `break`. `increment` is NULL for a `while`.
static void visitLoop(DefiniteAssignmentPass *daa, AstNode *condition,
                      AstNode *body, AstNode *increment) {
  LocalState stateWhenTrue, stateWhenFalse;
  visitCondition(daa, condition, &stateWhenTrue, &stateWhenFalse);
  setState(daa, stateWhenTrue);

  Loop loop = {.breakState = unreachableState(),
               .continueState = unreachableState()};
  Loop *outerLoop = daa->loop;
  daa->loop = &loop;

  visitScoped(daa, body);
  join(&daa->state, &loop.continueState);
  visit(daa, increment);

  daa->loop = outerLoop;

  join(&stateWhenFalse, &loop.breakState);
  setState(daa, stateWhenFalse);

  freeState(&loop.breakState);
  freeState(&loop.continueState);
}

// Visits a boolean expression, giving the state for each of its two results.
// Takes the current state, and leaves it unset for the caller to replace.
static void visitCondition(DefiniteAssignmentPass *daa, AstNode *node,
                           LocalState *stateWhenTrue,
                           LocalState *stateWhenFalse) {
  switch (node->kind) {
  case NODE_LITERAL:
    if (node->as.literal.kind != LITERAL_BOOL)
      break;

    // A constant can't have the other result, so that path is unreachable
    *stateWhenTrue = node->as.literal.as.boolean ? cloneState(&daa->state)
                                                 : unreachableState();
    *stateWhenFalse = node->as.literal.as.boolean ? unreachableState()
                                                  : cloneState(&daa->state);
    return;

  case NODE_GROUPING:
    visitCondition(daa, node->as.grouping.inner, stateWhenTrue, stateWhenFalse);
    return;

  case NODE_UNARY:
    if (node->as.unary.op.type != TOKEN_BANG)
      break;

    visitCondition(daa, node->as.unary.operand, stateWhenFalse, stateWhenTrue);
    return;

  case NODE_AND:
  case NODE_OR: {
    bool isAnd = node->kind == NODE_AND;

    LocalState leftWhenTrue, leftWhenFalse;
    visitCondition(daa, node->as.logical.left, &leftWhenTrue, &leftWhenFalse);

    // The right side runs after a true left side for `&&`, false for `||`
    setState(daa, isAnd ? leftWhenTrue : leftWhenFalse);
    visitCondition(daa, node->as.logical.right, stateWhenTrue, stateWhenFalse);

    LocalState shortCircuitState = isAnd ? leftWhenFalse : leftWhenTrue;
    join(isAnd ? stateWhenFalse : stateWhenTrue, &shortCircuitState);
    freeState(&shortCircuitState);
    return;
  }

  case NODE_IF: {
    IfNode *if_ = &node->as.if_;

    if (if_->elseBranch == NULL)
      break;

    LocalState conditionWhenTrue, conditionWhenFalse;
    visitCondition(daa, if_->condition, &conditionWhenTrue,
                   &conditionWhenFalse);

    setState(daa, conditionWhenTrue);
    int mark = daa->count;
    visitCondition(daa, if_->thenBranch, stateWhenTrue, stateWhenFalse);
    endScope(daa, mark);

    LocalState elseWhenTrue, elseWhenFalse;
    setState(daa, conditionWhenFalse);
    visitCondition(daa, if_->elseBranch, &elseWhenTrue, &elseWhenFalse);
    endScope(daa, mark);

    join(stateWhenTrue, &elseWhenTrue);
    join(stateWhenFalse, &elseWhenFalse);
    freeState(&elseWhenTrue);
    freeState(&elseWhenFalse);
    return;
  }

  case NODE_BLOCK: {
    BlockNode *block = &node->as.block;

    if (block->value == NULL)
      break;

    int mark = daa->count;
    visitStatements(daa, block);
    visitCondition(daa, block->value, stateWhenTrue, stateWhenFalse);
    endScope(daa, mark);
    return;
  }

  case NODE_MATCH: {
    MatchNode *match_ = &node->as.match_;
    visit(daa, match_->value);

    LocalState initialState = cloneState(&daa->state);
    *stateWhenTrue = unreachableState();
    *stateWhenFalse = unreachableState();

    for (int i = 0; i < match_->armCount; i++) {
      setState(daa, cloneState(&initialState));

      int mark = daa->count;
      visitPattern(daa, match_->arms[i].pattern);

      LocalState armWhenTrue, armWhenFalse;
      visitCondition(daa, match_->arms[i].body, &armWhenTrue, &armWhenFalse);
      endScope(daa, mark);

      join(stateWhenTrue, &armWhenTrue);
      join(stateWhenFalse, &armWhenFalse);
      freeState(&armWhenTrue);
      freeState(&armWhenFalse);
    }

    freeState(&initialState);
    return;
  }

  default:
    break;
  }

  visit(daa, node);
  *stateWhenTrue = cloneState(&daa->state);
  *stateWhenFalse = cloneState(&daa->state);
}

// Visits a statement or an expression in the order it runs, updating the state.
// Every node kind is listed, so that a new one can't be skipped unnoticed.
static void visit(DefiniteAssignmentPass *daa, AstNode *node) {
  if (node == NULL)
    return;

  switch (node->kind) {
  case NODE_VARIABLE:
    checkAssigned(daa, &node->as.variable.name);
    break;
  case NODE_ASSIGN:
    visit(daa, node->as.assign.value);
    assign(daa, variableSlot(daa, &node->as.assign.name));
    break;
  case NODE_UNARY:
    visit(daa, node->as.unary.operand);
    break;
  case NODE_BINARY:
    visit(daa, node->as.binary.left);
    visit(daa, node->as.binary.right);
    break;
  case NODE_GROUPING:
    visit(daa, node->as.grouping.inner);
    break;
  case NODE_AND:
  case NODE_OR: {
    LocalState stateWhenTrue, stateWhenFalse;
    visitCondition(daa, node, &stateWhenTrue, &stateWhenFalse);
    join(&stateWhenTrue, &stateWhenFalse);
    setState(daa, stateWhenTrue);
    freeState(&stateWhenFalse);
    break;
  }
  case NODE_OR_ELSE: {
    visit(daa, node->as.logical.left);

    // The fallback might not run, so what it assigns does not count
    LocalState stateAfterLeft = cloneState(&daa->state);
    visit(daa, node->as.logical.right);
    setState(daa, stateAfterLeft);
    break;
  }
  case NODE_CALL: {
    CallNode *call = &node->as.call;
    visit(daa, call->callee);

    for (int i = 0; i < call->argCount; i++)
      visit(daa, call->args[i]);

    if (call->neverReturns)
      setUnreachable(daa);
    break;
  }
  case NODE_GET:
    visit(daa, node->as.get.object);
    break;
  case NODE_SET:
    visit(daa, node->as.set.object);
    visit(daa, node->as.set.value);
    break;
  case NODE_INDEX_GET:
    visit(daa, node->as.indexGet.object);
    visit(daa, node->as.indexGet.index);
    break;
  case NODE_INDEX_SET:
    visit(daa, node->as.indexSet.object);
    visit(daa, node->as.indexSet.index);
    visit(daa, node->as.indexSet.value);
    break;
  case NODE_STRUCT_INIT:
    for (int i = 0; i < node->as.structInit.fieldCount; i++)
      visit(daa, node->as.structInit.fields[i].value);
    break;
  case NODE_ARRAY:
    for (int i = 0; i < node->as.array.count; i++)
      visit(daa, node->as.array.items[i]);
    break;
  case NODE_TUPLE:
    for (int i = 0; i < node->as.tuple.count; i++)
      visit(daa, node->as.tuple.items[i]);
    break;
  case NODE_INTERP_STRING:
    for (int i = 0; i < node->as.interpString.count; i++)
      visit(daa, node->as.interpString.parts[i].expr);
    break;
  case NODE_CAST:
    visit(daa, node->as.cast.expr);
    break;
  case NODE_EXPR_STMT:
    visit(daa, node->as.exprStmt.expr);
    break;
  case NODE_VAR_DECL: {
    VarDeclNode *varDecl = &node->as.varDecl;

    if (varDecl->initializer != NULL) {
      visit(daa, varDecl->initializer);
      createAssignedSlot(daa, &varDecl->name);
    } else if (node->broken) {
      // Its value can be what did not parse
      createAssignedSlot(daa, &varDecl->name);
    } else {
      createSlot(daa, &varDecl->name);
    }
    break;
  }
  case NODE_PATTERN_DECL:
    visit(daa, node->as.patternDecl.initializer);
    visitPattern(daa, node->as.patternDecl.pattern);
    break;
  case NODE_BLOCK:
    visitBlock(daa, &node->as.block);
    break;
  case NODE_IF: {
    IfNode *if_ = &node->as.if_;

    LocalState stateWhenTrue, stateWhenFalse;
    visitCondition(daa, if_->condition, &stateWhenTrue, &stateWhenFalse);

    setState(daa, stateWhenTrue);
    visitScoped(daa, if_->thenBranch);
    LocalState stateAfterThen = cloneState(&daa->state);

    setState(daa, stateWhenFalse);
    visitScoped(daa, if_->elseBranch);
    join(&daa->state, &stateAfterThen);

    freeState(&stateAfterThen);
    break;
  }
  case NODE_MATCH: {
    MatchNode *match_ = &node->as.match_;
    visit(daa, match_->value);

    // Every arm starts from the same state
    LocalState initialState = cloneState(&daa->state);
    LocalState endState = unreachableState();

    for (int i = 0; i < match_->armCount; i++) {
      setState(daa, cloneState(&initialState));

      int mark = daa->count;
      visitPattern(daa, match_->arms[i].pattern);
      visit(daa, match_->arms[i].body);
      endScope(daa, mark);

      join(&endState, &daa->state);
    }

    setState(daa, endState);
    freeState(&initialState);
    break;
  }
  case NODE_WHILE:
    visitLoop(daa, node->as.while_.condition, node->as.while_.body, NULL);
    break;
  case NODE_FOR: {
    ForNode *for_ = &node->as.for_;
    int mark = daa->count;

    visit(daa, for_->init);
    visitLoop(daa, for_->condition, for_->body, for_->increment);

    endScope(daa, mark);
    break;
  }
  case NODE_ERROR:
    break;
  case NODE_BREAK:
    if (daa->loop != NULL)
      join(&daa->loop->breakState, &daa->state);
    setUnreachable(daa);
    break;
  case NODE_CONTINUE:
    if (daa->loop != NULL)
      join(&daa->loop->continueState, &daa->state);
    setUnreachable(daa);
    break;
  case NODE_RETURN:
    visit(daa, node->as.return_.value);
    setUnreachable(daa);
    break;
  case NODE_FUNCTION: {
    FunctionNode *fn = &node->as.function;

    // Declared first, as a named function may call itself
    if (!fn->isLambda)
      createAssignedSlot(daa, &fn->name);

    visitFunction(daa, fn);
    break;
  }
  case NODE_IMPL:
    for (int i = 0; i < node->as.impl.methodCount; i++)
      visitFunction(daa, node->as.impl.methods[i]);
    break;
  // Nothing here reads or writes a variable
  case NODE_LITERAL:
  case NODE_SELF:
  case NODE_VARIANT:
  case NODE_STRUCT:
  case NODE_ENUM:
  case NODE_TRAIT: // methods are signatures with no body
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
  }
}

DefiniteAssignmentPass *daaCreate(void) {
  DefiniteAssignmentPass *daa = calloc(1, sizeof(DefiniteAssignmentPass));

  if (daa == NULL) {
    fprintf(stderr, "Out of memory in definite assignment analysis.\n");
    exit(1);
  }

  daa->state = topState();

  return daa;
}

void daaDestroy(DefiniteAssignmentPass *daa) {
  if (daa == NULL)
    return;

  daaDestroy(daa->beforeProgram);
  endScope(daa, 0);
  free(daa->variables);
  freeState(&daa->state);
  free(daa);
}

static DefiniteAssignmentPass *snapshot(DefiniteAssignmentPass *daa) {
  DefiniteAssignmentPass *copy = daaCreate();

  for (int i = 0; i < daa->count; i++)
    pushVariable(copy, daa->variables[i].name, daa->variables[i].length,
                 daa->variables[i].slot);

  copy->nextSlot = daa->nextSlot;
  setState(copy, cloneState(&daa->state));

  return copy;
}

void daaBeginProgram(DefiniteAssignmentPass *daa, AstNode **program,
                     int count) {
  daaDestroy(daa->beforeProgram);
  daa->beforeProgram = snapshot(daa);

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_VAR_DECL &&
        program[i]->as.varDecl.initializer == NULL && !program[i]->broken)
      createSlot(daa, &program[i]->as.varDecl.name);
  }
}

void daaCheckTopLevel(DefiniteAssignmentPass *daa, AstNode *node) {
  // A missing part can be where a variable was given its value
  if (node->broken)
    return;

  // Declared by daaBeginProgram
  if (node->kind == NODE_VAR_DECL && node->as.varDecl.initializer == NULL)
    return;

  visit(daa, node);
}

void daaEndProgram(DefiniteAssignmentPass *daa, bool accepted) {
  DefiniteAssignmentPass *before = daa->beforeProgram;
  daa->beforeProgram = NULL;

  if (!accepted) {
    endScope(daa, 0);
    free(daa->variables);

    daa->variables = before->variables;
    daa->count = before->count;
    daa->capacity = before->capacity;
    daa->nextSlot = before->nextSlot;
    setState(daa, cloneState(&before->state));

    before->variables = NULL;
    before->count = 0;
  } else if (!daa->state.reachable) {
    // The program ends in a call that never returns, which stops it. A later
    // program of the same session starts from what was assigned before.
    setState(daa, cloneState(&before->state));
  }

  daaDestroy(before);
}
