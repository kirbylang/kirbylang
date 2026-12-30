#include "compiler.h"
#include "error_position.h"
#include "source_error.h"

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "common.h"
#include "compiled_unit.h"
#include "decl.h"
#include "stringset.h"
#include "token.h"
#include "types.h"

FnCompiler *current = NULL;
LoopCompiler *currentLoop = NULL;

static CompiledUnit *compilingUnit = NULL;

static bool hadError = false;

/**
 * Anonymous lambdas get an auto-generated name ("lambda0x...")
 */
static int lambdaCount = 0;

/**
 * The line most recently entered via compileExpr()/compileStmt()
 */
// Where the code being compiled is. Every instruction takes this span.
static Span currentSpan;

static Token currentImplTargetName;
static bool hasCurrentImplTargetName = false;

/**
 * A resolved variable reference: which opcode pair to use, and the operand
 * (local slot / upvalue index / global-name constant index) to go with it.
 */
typedef struct {
  uint8_t getOp;
  uint8_t setOp;
  uint8_t arg;
  bool isMutable;
} VarRef;

static void compileExpr(AstNode *node);
static void compileStmt(AstNode *node);
static void compileBranchValue(AstNode *branch);
static void compileBlockContents(BlockNode *block, bool returnsValue);
static void compileFunction(FunctionNode *fn, FunctionType type);
static uint8_t makeConstant(CompiledConst value, Token *tok);
static uint8_t stringConstant(const char *chars, int length, Token *tok);
static void emitNumberConstant(NumberKind kind, NumberPayload payload);
static void emitOperatorInvoke(const OperatorTrait *entry, int argCount);
static void emitStringConstant(const char *chars, int length);
static void emitByte(uint8_t byte);
static void emitBytes(uint8_t byte1, uint8_t byte2);
static void emitDisplayToString(void);
static void emitGetNative(const char *name);
static void declareVariable(Token *name, bool isMutable);
static void compileMatch(AstNode *node);
static void compileOptionOrElse(AstNode *node);
static void compilePatternFrom(AstNode *pattern, uint8_t slot, bool isMutable,
                               bool lengthsTested);
static int addHiddenLocal(Span span);
static void defineVariable(uint8_t global);
static void markInitialized(void);
static void allowSelfReference(void);
static void recordLocal(Local *local);
static void endLocalRecord(const Local *local);
static int currentStackHeight(void);
static void beginScope(void);
static void endScope(void);

static void compilerErrorAt(Span span, const char *lexeme, int lexemeLen,
                            const char *message) {
  hadError = true;
  sourceErrorAtSpan(span, lexeme, lexemeLen, message);
}

static void compilerErrorAtToken(Token *token, const char *message) {
  hadError = true;
  sourceErrorAtToken(token, message);
}

static void compilerErrorAtNode(AstNode *node, const char *message) {
  compilerErrorAt(node->span, NULL, 0, message);
}

/**
 * Reports a failed check of the stack height the compiler tracks. A failure
 * means an OpInfo entry is wrong, and compiling on would give locals the
 * wrong slots, so it's checked in every build rather than with assert.
 */
static void checkStackHeight(bool ok, Span span) {
  if (!ok && !hadError)
    compilerErrorAt(span, NULL, 0,
                    "Internal compiler error: stack height mismatch.");
}

// The span of the last byte of `span`, such as the `}` of a block
static Span closingSpan(Span span) {
  span.startOffset = span.endOffset - 1;
  span.startLine = span.endLine;
  span.startColumn = span.endColumn - 1;
  return span;
}

// The span of the name in `object.name`, which ends the node
static Span memberNameSpan(const AstNode *get) {
  const Token *name = &get->as.get.name;
  Span span = get->span;

  span.startOffset = span.endOffset - name->length;
  span.startLine = name->line;
  span.startColumn = name->column;
  return span;
}

/**
 * Generic error handler
 *
 * Line number is recorded as 0.
 */
static void compilerError(const char *message) {
  compilerErrorAt(currentSpan, NULL, 0, message);
}

/**
 * Initialize compiler to compile a function
 */
static void initCompiler(FnCompiler *compiler, FunctionType functionType,
                         Token *nameToken) {
  TRACELN("  compiler.initCompiler()");

  compiler->enclosing = current;
  compiler->type = functionType;
  compiler->localCount = 0;
  // Starts at 1 because slot 0 holds the function, or `self` in a method.
  compiler->stackHeight = 1;
  compiler->isReachable = true;
  compiler->lastOpIsReturn = false;
  compiler->bytesCounted = 0;
  compiler->scopeDepth = 0;
  compiler->upvalueCount = 0;
  compiler->fnIndex = cuAddFunction(compilingUnit);
  compiler->fn = cuGetFnByIndex(compilingUnit, compiler->fnIndex);
  compiler->fn->isStatic = (functionType == TYPE_STATIC_METHOD);
  compiler->enclosingLoop = currentLoop;
  current = compiler;

  currentLoop = NULL;

  // cuAddFunction may realloc the functions array, invalidating cached fn
  // pointers on enclosing compilers. Refresh them from their indices.
  for (FnCompiler *c2 = current->enclosing; c2 != NULL; c2 = c2->enclosing) {
    c2->fn = cuGetFnByIndex(compilingUnit, c2->fnIndex);
  }

  if (nameToken != NULL) {
    Token name = declFullName(*nameToken);
    current->fn->nameOffset =
        cuInternString(compilingUnit, name.start, name.length);
    current->fn->nameLength = name.length;
  } else if (functionType == TYPE_FUNCTION) {
    lambdaCount++;
    char lambdaName[32];
    int len =
        snprintf(lambdaName, sizeof(lambdaName), "lambda0x%x", lambdaCount);
    if (len < 0) {
      len = 0;
    } else if (len >= (int)sizeof(lambdaName)) {
      len = (int)sizeof(lambdaName) - 1;
    }
    current->fn->nameOffset = cuInternString(compilingUnit, lambdaName, len);
    current->fn->nameLength = len;
  }

  Local *local = &current->locals[current->localCount++];
  local->depth = 0;
  local->slot = 0;
  local->isCaptured = false;
  local->isMutable = false;
  local->record = -1;

  if (functionType == TYPE_METHOD) {
    local->name.start = "self";
    local->name.length = 4;
  } else {
    local->name.start = "";
    local->name.length = 0;
  }

  recordLocal(local);
}

/**
 * Get the current function being compiled
 */
static CompiledFn *currentFn(void) { return current->fn; }

/**
 * Make a new constant from an identifier token
 */
// The full name of a top-level declaration, and the text of any other name
static uint8_t identifierConstant(Token *identifier) {
  Token name = declFullName(*identifier);
  return stringConstant(name.start, name.length, identifier);
}

/**
 * Has the local's initializer finished?
 *
 * An uninitialized local's value isn't on the stack yet. The reverse doesn't
 * always hold: a local function is marked initialized before its closure is
 * pushed, so it can call itself.
 */
static bool isInitialized(const Local *local) {
  return local->depth != LOCAL_UNINITIALIZED;
}

/**
 * Resolve local variable by identifier
 *
 * @returns -1 if not found, otherwise the index of the local from the
 * function's locals
 */
static int resolveLocal(FnCompiler *compiler, Token *identifier) {
  // Loop through the locals in reverse order to find by identifier
  for (int i = compiler->localCount - 1; i >= 0; i--) {
    Local *local = &compiler->locals[i];

    if (tokensEqual(identifier, &local->name)) {
      if (!isInitialized(local)) {
        compilerErrorAtToken(
            identifier, "Can't read local variable in its own initializer");
      }

      TRACELN("  compiler.resolveLocal() -> Found local %d", i);

      return i;
    }
  }

  TRACELN("  compiler.resolveLocal() -> Could not find local");

  return -1;
}

static int addUpvalue(FnCompiler *compiler, uint8_t index, bool isLocal,
                      bool isMutable, const Token *name) {
  int upvalueCount = compiler->upvalueCount;

  for (int i = 0; i < upvalueCount; i++) {
    Upvalue *upvalue = &compiler->upvalues[i];
    if (upvalue->index == index && upvalue->isLocal == isLocal) {
      return i;
    }
  }

  if (upvalueCount == UINT8_COUNT) {
    compilerError("Too many closure variables in function.");
    return 0;
  }

  compiler->upvalues[upvalueCount].isLocal = isLocal;
  compiler->upvalues[upvalueCount].index = index;
  compiler->upvalues[upvalueCount].isMutable = isMutable;

  // Entry `i` of the compiled function's list describes upvalue `i`
  cuAddUpvalue(compiler->fn, (CompiledUpvalue){
                                 .isLocal = isLocal,
                                 .index = index,
                                 .nameOffset = cuInternToolingString(
                                     compilingUnit, name->start, name->length),
                                 .nameLength = name->length,
                             });
  return compiler->upvalueCount++;
}

static int resolveUpvalue(FnCompiler *compiler, Token *name) {
  if (compiler->enclosing == NULL)
    return -1;

  int local = resolveLocal(compiler->enclosing, name);
  if (local != -1) {
    compiler->enclosing->locals[local].isCaptured = true;
    return addUpvalue(compiler,
                      (uint8_t)compiler->enclosing->locals[local].slot, true,
                      compiler->enclosing->locals[local].isMutable, name);
  }

  int upvalue = resolveUpvalue(compiler->enclosing, name);
  if (upvalue != -1) {
    return addUpvalue(compiler, (uint8_t)upvalue, false,
                      compiler->enclosing->upvalues[upvalue].isMutable, name);
  }

  return -1;
}

static void addLocal(Token name, bool isMutable) {
  if (current->localCount == UINT8_COUNT) {
    compilerErrorAtToken(&name, "Too many local variables in function.");
    return;
  }

  for (int i = 0; i < current->localCount; i++) {
    Local *existing = &current->locals[i];
    if (tokensEqual(&name, &existing->name) && !existing->isMutable) {
      compilerErrorAtToken(&name, "Already declared in this scope.");
      return;
    }
  }

  // Its value is pushed next, so it lands at the current stack height.
  Local *local = &current->locals[current->localCount];
  local->slot = currentStackHeight();
  current->localCount++;
  local->name = name;
  local->depth = LOCAL_UNINITIALIZED;

  local->isCaptured = false;
  local->isMutable = isMutable;
  local->record = -1;
}

static void declareVariable(Token *name, bool isMutable) {
  if (current->scopeDepth == 0)
    return;

  addLocal(*name, isMutable);
}

/**
 * Immutable bindings e.g. struct, fun, let
 */
static StringSet immutableBindings;

/**
 * Top-level names that can't be assigned. They are known before any body is
 * compiled, because a body can name one that is declared below it.
 */
static StringSet readOnlyGlobals;

/**
 * End a compiler session, freeing everything tracked during it.
 */
void compilerSessionEnd(void) {
  stringSetFree(&immutableBindings);
  stringSetFree(&readOnlyGlobals);
}

static void addImmutableBinding(Token *name) {
  Token full = declFullName(*name);
  stringSetAdd(&immutableBindings, full.start, full.length);
}

static bool isMutuableBinding(Token *name) {
  Token full = declFullName(*name);
  return stringSetContains(&immutableBindings, full.start, full.length);
}

static void checkImmutableRedeclaration(Token *name) {
  if (isMutuableBinding(name)) {
    compilerErrorAtToken(name, "Already declared in this scope.");
  }
}

static void addReadOnlyGlobal(const Token *name, void *context) {
  (void)context;
  Token full = declFullName(*name);
  stringSetAdd(&readOnlyGlobals, full.start, full.length);
}

static bool isReadOnlyGlobal(const Token *name) {
  Token full = declFullName(*name);
  return stringSetContains(&readOnlyGlobals, full.start, full.length);
}

void compilerAddReadOnlyGlobals(AstNode **ast, int count) {
  for (int i = 0; i < count; i++) {
    AstNode *node = ast[i];

    // A native's `@` name is already refused wherever it is assigned
    if (node->kind == NODE_FUNCTION && !node->as.function.isNative)
      addReadOnlyGlobal(&node->as.function.name, NULL);
    else if (node->kind == NODE_VAR_DECL && !node->as.varDecl.isMutable)
      addReadOnlyGlobal(&node->as.varDecl.name, NULL);
    else if (node->kind == NODE_PATTERN_DECL && !node->as.patternDecl.isMutable)
      astPatternForEachName(node->as.patternDecl.pattern, addReadOnlyGlobal,
                            NULL);
  }
}

// Resolves `name` as a local, then an upvalue, then falls back to treating
// it as a global
static VarRef resolveVariable(Token *name) {
  VarRef ref;

  int arg = resolveLocal(current, name);

  if (arg != -1) {
    ref.getOp = OP_GET_LOCAL;
    ref.setOp = OP_SET_LOCAL;
    ref.arg = (uint8_t)current->locals[arg].slot;
    ref.isMutable = current->locals[arg].isMutable;
  } else if ((arg = resolveUpvalue(current, name)) != -1) {
    ref.getOp = OP_GET_UPVALUE;
    ref.setOp = OP_SET_UPVALUE;
    ref.arg = (uint8_t)arg;
    ref.isMutable = current->upvalues[arg].isMutable;
  } else {
    // Swap `Self` for the real type name
    if (hasCurrentImplTargetName && tokenTextEquals(name, "Self")) {
      name = &currentImplTargetName;
    }

    ref.arg = identifierConstant(name);
    ref.getOp = OP_GET_GLOBAL;
    ref.setOp = OP_SET_GLOBAL;
    ref.isMutable = !isMutuableBinding(name) && !isReadOnlyGlobal(name);
  }

  return ref;
}

static uint8_t parseVariableFromToken(Token *name, bool isMutable) {
  declareVariable(name, isMutable);
  if (current->scopeDepth > 0)
    return 0;

  checkImmutableRedeclaration(name);

  // identifierConstant() interns the name into the chunk's constant table,
  // which keeps it reachable for the GC before it is stored below.
  uint8_t constant = identifierConstant(name);

  if (!isMutable)
    addImmutableBinding(name);

  return constant;
}

// Starts the record of a variable that has a value from the next instruction.
// Hidden locals have no name and are not recorded.
static void recordLocal(Local *local) {
  if (local->name.length == 0 || local->record >= 0)
    return;

  local->record =
      cuAddLocal(currentFn(),
                 (CompiledLocal){
                     .nameOffset = cuInternToolingString(
                         compilingUnit, local->name.start, local->name.length),
                     .nameLength = local->name.length,
                     .slot = (uint8_t)local->slot,
                     .startPc = currentFn()->codeCount,
                     .endPc = -1,
                 });
}

// The variable is gone from the next instruction on
static void endLocalRecord(const Local *local) {
  if (local->record >= 0)
    currentFn()->locals[local->record].endPc = currentFn()->codeCount;
}

// Lets the newest local be named, without giving it a value yet
static void allowSelfReference(void) {
  if (current->scopeDepth == 0)
    return;
  current->locals[current->localCount - 1].depth = current->scopeDepth;
}

/**
 * Initialize a new local variable
 */
static void markInitialized(void) {
  if (current->scopeDepth == 0)
    return;

  allowSelfReference();
  recordLocal(&current->locals[current->localCount - 1]);
}

static void defineVariable(uint8_t global) {
  TRACELN("  compiler.defineVariable()");

  if (current->scopeDepth > 0) {
    markInitialized();
    return;
  }

  emitBytes(OP_DEFINE_GLOBAL, global);
}

static void applyStackEffect(OpCode op, int count) {
  const OpInfo *info = opInfo(op);

  current->stackHeight += info->stackEffect + info->perCount * count;

  // Nothing falls through these, so the next instruction is only reached by
  // a jump.
  if (op == OP_JUMP || op == OP_LOOP || op == OP_RETURN || op == OP_NO_MATCH)
    current->isReachable = false;
}

/**
 * Applies the stack effect of each instruction emitted since the last call.
 *
 * Only called between instructions, never partway through writing one, so
 * each instruction can be read whole. Every instruction is counted, so code
 * that pushes a value doesn't have to remember to update the height.
 */
static void countEmittedCode(void) {
  while (current->bytesCounted < currentFn()->codeCount) {
    uint8_t *code = &currentFn()->code[current->bytesCounted];
    OpCode op = (OpCode)code[0];
    const OpInfo *info = opInfo(op);

    // Without an entry the instruction's length is unknown, so counting
    // can't go on.
    if (info == NULL || !info->isKnownOp) {
      if (!hadError)
        compilerErrorAt(currentSpan, NULL, 0,
                        "Internal compiler error: opcode has no OpInfo entry.");
      current->bytesCounted = currentFn()->codeCount;
      return;
    }

    int length = 1 + info->operandBytes;

    // A closure's length depends on its function: 2 more bytes per captured
    // variable, which OpInfo can't hold.
    if (op == OP_CLOSURE) {
      int fnIndex = currentFn()->constants[code[1]].as.functionIndex;
      length += 2 * cuGetFnByIndex(compilingUnit, fnIndex)->upvalueCount;
    }

    int count = info->countOperand >= 0 ? code[1 + info->countOperand] : 0;

    applyStackEffect(op, count);
    current->lastOpIsReturn = op == OP_RETURN;
    current->bytesCounted += length;
  }
}

static int currentStackHeight(void) {
  countEmittedCode();
  return current->stackHeight;
}

// Catches up first, so code already emitted isn't counted on top of `height`.
static void resetStackHeight(int height) {
  countEmittedCode();
  current->stackHeight = height;
}

static void emitByte(uint8_t byte) {
  cuWriteByte(currentFn(), byte, currentSpan);
}

// An instruction followed by a variant's position in its enum and its name. The
// name is only for listings.
static void emitVariantOp(uint8_t op, int index, Token *name) {
  emitByte(op);
  emitByte((uint8_t)(index >> 8));
  emitByte((uint8_t)(index & 0xff));
  emitByte(identifierConstant(name));
}

static void emitBytes(uint8_t byte1, uint8_t byte2) {
  emitByte(byte1);
  emitByte(byte2);
}

static void emitLoop(int loopStart) {
  emitByte(OP_LOOP);

  int offset = currentFn()->codeCount - loopStart + 2;
  if (offset > UINT16_MAX)
    compilerError("Loop body too large.");

  emitByte((offset >> 8) & 0xff);
  emitByte(offset & 0xff);
}

/**
 * Until patched, the jump's operand holds the stack height at the jump.
 * patchJump needs it to know the height of the code the jump lands on.
 */
static int emitJump(uint8_t instruction) {
  TRACELN("  compiler.emitJump()");

  int height = currentStackHeight();

  emitByte(instruction);
  emitBytes((height >> 8) & 0xff, height & 0xff);
  return currentFn()->codeCount - 2;
}

static void patchJump(int offset) {
  int heightAtJump =
      (currentFn()->code[offset] << 8) | currentFn()->code[offset + 1];

  // If nothing falls through to here, this jump is the only way in, so the
  // code starts at the jump's height. Otherwise both ways in must agree.
  int height = currentStackHeight();

  if (current->isReachable) {
    checkStackHeight(height == heightAtJump, currentSpan);
  } else {
    resetStackHeight(heightAtJump);
    current->isReachable = true;
  }

  int jump = currentFn()->codeCount - offset - 2;

  if (jump > UINT16_MAX) {
    compilerError("Too much code to jump over");
  }

  currentFn()->code[offset] = (jump >> 8) & 0xff;
  currentFn()->code[offset + 1] = jump & 0xff;
}

static uint8_t makeConstant(CompiledConst value, Token *tok) {
  int constant = cuAddConstant(currentFn(), value);

  if (constant > UINT8_MAX) {
    if (tok != NULL) {
      compilerErrorAtToken(tok, "Too many constants in one chunk.");
    } else {
      compilerError("Too many constants in one chunk.");
    }
    return 0;
  }

  return (uint8_t)constant;
}

static uint8_t stringConstant(const char *chars, int length, Token *tok) {
  CompiledConst k;
  k.kind = CONST_STRING;
  k.as.string.offset = cuInternString(compilingUnit, chars, length);
  k.as.string.length = length;
  return makeConstant(k, tok);
}

static void emitNumberConstant(NumberKind kind, NumberPayload payload) {
  CompiledConst const_;
  const_.kind = CONST_NUMBER;
  const_.as.number.kind = kind;
  const_.as.number.as = payload;

  emitBytes(OP_CONSTANT, makeConstant(const_, NULL));
}

static void emitStringConstant(const char *chars, int length) {
  emitBytes(OP_CONSTANT, stringConstant(chars, length, NULL));
}

static void beginScope(void) { current->scopeDepth++; }

/**
 * Called at the end of a scope
 *
 * This either pops locals off the stack or makes them upvalues if they were
 * captured by a lambda
 */
static void captureOrCleanLocalsGoingOutOfScope(void) {
  while (current->localCount > 0 &&
         current->locals[current->localCount - 1].depth > current->scopeDepth) {

    // now reads the NEXT local down
    if (current->locals[current->localCount - 1].isCaptured) {
      emitByte(OP_CLOSE_UPVALUE);
    } else {
      emitByte(OP_POP);
    }

    current->localCount--;
    endLocalRecord(&current->locals[current->localCount]);
  }
}

static void endScope(void) {
  current->scopeDepth--;

  captureOrCleanLocalsGoingOutOfScope();
}

/**
 * Used for loop breaks
 *
 * Emits the pops needed to discard every local declared deeper than
 * `targetDepth`
 *
 * This leaves the current->localCount or scopeDepth unmodified;
 *
 * A break jumpsout of the loop from the middle of a scope that is still
 * open, so the locals must be popped at runtime while remaining declared
 * at compile time (statements after the `break` are still in that scope
 * and still address those slots). Mutating localCount here would corrupt
 * every subsequent slot index in the loop body.
 *
 * It emits one opcode per local, OP_CLOSE_UPVALUE for captured ones
 * but walks a local copy of the index instead of mutating the compiler's.
 */
static void emitPopsToDepth(int targetDepth) {
  int i = current->localCount;

  while (i > 0 && current->locals[i - 1].depth > targetDepth) {
    if (current->locals[i - 1].isCaptured) {
      emitByte(OP_CLOSE_UPVALUE);
    } else {
      emitByte(OP_POP);
    }

    i--;
  }
}

/**
 * Closes the scope for a block used in EXPRESSION position
 *
 * Counts how many locals are going out of scope and emits a single
 * OP_CLOSE_BLOCK_EXPR, which pops that many slots *below* the block's
 * result value while leaving the result itself on top of the stack.
 */
static void compileBlockExprClose(void) {
  current->scopeDepth--;

  int locals = 0;
  while (current->localCount > 0 &&
         current->locals[current->localCount - 1].depth > current->scopeDepth) {
    locals++;
    current->localCount--;
  }

  emitBytes(OP_CLOSE_BLOCK_EXPR, (uint8_t)locals);

  // The popped locals are still in the array, just past the end
  for (int i = 0; i < locals; i++)
    endLocalRecord(&current->locals[current->localCount + i]);
}

static void emitImplicitReturn(void) {
  TRACELN("  compiler.emitImplicitReturn()");

  emitByte(OP_UNIT);
  emitByte(OP_RETURN);
}

static void emitValueReturn(void) {
  TRACELN("  compiler.emitValueReturn()");

  emitByte(OP_RETURN);
}

static int endCompiler(void) {
  TRACELN("  compiler.endCompiler()");

  currentLoop = current->enclosingLoop;

  // The last byte may be an operand, so ask about the last whole instruction.
  countEmittedCode();
  if (!current->lastOpIsReturn) {
    emitImplicitReturn();
  }

  // The locals of the outermost scope last to the end of the function
  for (int i = 0; i < current->localCount; i++)
    endLocalRecord(&current->locals[i]);

  current->fn->upvalueCount = current->upvalueCount;
  int index = current->fnIndex;

  current = current->enclosing;

  return index;
}

// The global a primitive type's method is stored in, such as `string.len`, or
// `string.Display.show` for a method of a trait. A `.` can't appear in a user's
// name, so it can't collide with one.
static uint8_t primitiveMethodConstant(const char *owner, int ownerLength,
                                       const char *trait, int traitLength,
                                       const Token *method) {
  int length =
      ownerLength + 1 + method->length + (trait != NULL ? traitLength + 1 : 0);
  char *name = (char *)malloc((size_t)length);
  if (name == NULL) {
    fprintf(stderr, "malloc failed in primitiveMethodConstant\n");
    exit(1);
  }

  int at = 0;
  memcpy(name, owner, (size_t)ownerLength);
  at += ownerLength;
  name[at++] = '.';
  if (trait != NULL) {
    memcpy(name + at, trait, (size_t)traitLength);
    at += traitLength;
    name[at++] = '.';
  }
  memcpy(name + at, method->start, (size_t)method->length);

  uint8_t constant = stringConstant(name, length, NULL);
  free(name);
  return constant;
}

// The name a trait's method is stored under in a struct, such as
// `Display.show`, next to its plain name. A call that has to run the trait's
// version uses it, so a method of the struct with the plain name can't hide it.
// A `.` can't appear in a user's name.
static uint8_t traitMethodConstant(const char *trait, int traitLength,
                                   const char *method, int methodLength) {
  int length = traitLength + 1 + methodLength;
  char *name = (char *)malloc((size_t)length);
  if (name == NULL) {
    fprintf(stderr, "malloc failed in traitMethodConstant\n");
    exit(1);
  }

  memcpy(name, trait, (size_t)traitLength);
  name[traitLength] = '.';
  memcpy(name + traitLength + 1, method, (size_t)methodLength);

  uint8_t constant = stringConstant(name, length, NULL);
  free(name);
  return constant;
}

static void emitGetPrimitiveMethod(const GetNode *g) {
  emitBytes(OP_GET_GLOBAL,
            primitiveMethodConstant(
                g->primitiveOwner, (int)strlen(g->primitiveOwner),
                g->primitiveTrait,
                g->primitiveTrait != NULL ? (int)strlen(g->primitiveTrait) : 0,
                &g->name));
}

// The name to look a method or field up by
static uint8_t propertyConstant(const GetNode *g) {
  if (g->viaTrait != NULL)
    return traitMethodConstant(g->viaTrait, (int)strlen(g->viaTrait),
                               g->name.start, g->name.length);

  return identifierConstant((Token *)&g->name);
}

// The operand for `tuple.0`. The scanner reads a position as digits only, and
// the type checker keeps it below 255.
static uint8_t tuplePosition(const Token *name) {
  int position = 0;

  for (int i = 0; i < name->length; i++)
    position = position * 10 + (name->start[i] - '0');

  assert(position < UINT8_MAX);
  return (uint8_t)position;
}

// `Shape::Circle(2.0)`: the enum, then the values, become the variant
static void compileVariantCall(CallNode *c) {
  VariantNode *variant = &c->callee->as.variant;

  emitBytes(OP_GET_GLOBAL, identifierConstant(&variant->enumName));

  for (int i = 0; i < c->argCount; i++)
    compileExpr(c->args[i]);

  emitVariantOp(OP_NEW_VARIANT, variant->index, &variant->name);
  emitByte((uint8_t)c->argCount);
}

// `Shape::Rect { height: 2.0, width: 1.0 }`: values are worked out in the order
// written but the variant holds them in the order declared. When the two
// differ, each is kept in a hidden local until all are known.
static void compileVariantInit(StructInitNode *si) {
  VariantNode *variant = &si->variant->as.variant;
  bool inOrder = true;

  for (int i = 0; i < si->fieldCount; i++)
    inOrder = inOrder && si->fields[i].position == i;

  uint8_t slots[UINT8_MAX];

  if (!inOrder)
    beginScope();

  for (int i = 0; i < si->fieldCount && !inOrder; i++) {
    int hidden = addHiddenLocal(si->fields[i].value->span);
    if (hidden < 0)
      return;

    slots[i] = (uint8_t)current->locals[hidden].slot;
    compileExpr(si->fields[i].value);
    markInitialized();
  }

  emitBytes(OP_GET_GLOBAL, identifierConstant(&variant->enumName));

  for (int position = 0; position < si->fieldCount; position++) {
    for (int i = 0; i < si->fieldCount; i++) {
      if (si->fields[i].position != position)
        continue;

      if (inOrder)
        compileExpr(si->fields[i].value);
      else
        emitBytes(OP_GET_LOCAL, slots[i]);
    }
  }

  currentSpan = closingSpan(currentSpan);
  emitVariantOp(OP_NEW_VARIANT, variant->index, &variant->name);
  emitByte((uint8_t)si->fieldCount);

  if (!inOrder)
    compileBlockExprClose();
}

// Writes a string with a print native, such as `@print`
static void emitPrintText(const char *native, const char *text) {
  emitGetNative(native);
  emitStringConstant(text, (int)strlen(text));
  emitBytes(OP_CALL, 1);
  emitByte(OP_POP);
}

static void emitPrintPlan(const DisplayPlan *plan, uint8_t slot,
                          const char *native, Span at);

// Writes each item of the list or array in `slot` with `plan->items[0]`
static void emitPrintItems(const DisplayPlan *plan, uint8_t slot,
                           const char *native, Span at) {
  const char *length =
      plan->kind == DISPLAY_PLAN_LIST ? "@list_len" : "@arr_len";

  emitPrintText(native, "[");
  beginScope();

  int indexLocal = addHiddenLocal(at);
  if (indexLocal < 0)
    return;
  uint8_t index = (uint8_t)current->locals[indexLocal].slot;
  emitNumberConstant(NUMBER_KIND_I64, (NumberPayload){.i64 = 0});
  markInitialized();

  int loopStart = currentFn()->codeCount;
  emitBytes(OP_GET_LOCAL, index);
  emitGetNative(length);
  emitBytes(OP_GET_LOCAL, slot);
  emitBytes(OP_CALL, 1);
  emitByte(OP_LESS);
  int exitJump = emitJump(OP_JUMP_IF_FALSE);
  emitByte(OP_POP);

  emitBytes(OP_GET_LOCAL, index);
  emitNumberConstant(NUMBER_KIND_I64, (NumberPayload){.i64 = 0});
  emitByte(OP_GREATER);
  int firstJump = emitJump(OP_JUMP_IF_FALSE);
  emitByte(OP_POP);
  emitPrintText(native, ", ");
  int afterJump = emitJump(OP_JUMP);
  patchJump(firstJump);
  emitByte(OP_POP);
  patchJump(afterJump);

  beginScope();
  int itemLocal = addHiddenLocal(at);
  if (itemLocal < 0)
    return;
  uint8_t item = (uint8_t)current->locals[itemLocal].slot;
  emitBytes(OP_GET_LOCAL, slot);
  emitBytes(OP_GET_LOCAL, index);
  emitByte(OP_GET_INDEX);
  markInitialized();
  emitPrintPlan(plan->items[0], item, native, at);
  endScope();

  emitBytes(OP_GET_LOCAL, index);
  emitNumberConstant(NUMBER_KIND_I64, (NumberPayload){.i64 = 1});
  emitByte(OP_ADD);
  emitBytes(OP_SET_LOCAL, index);
  emitByte(OP_POP);
  emitLoop(loopStart);

  patchJump(exitJump);
  emitByte(OP_POP);
  endScope();
  emitPrintText(native, "]");
}

// Writes each item of the tuple in `slot` with its own part of the plan
static void emitPrintTupleItems(const DisplayPlan *plan, uint8_t slot,
                                const char *native, Span at) {
  emitPrintText(native, "(");

  for (int i = 0; i < plan->itemCount; i++) {
    if (i > 0)
      emitPrintText(native, ", ");

    beginScope();
    int itemLocal = addHiddenLocal(at);
    if (itemLocal < 0)
      return;
    uint8_t item = (uint8_t)current->locals[itemLocal].slot;
    emitBytes(OP_GET_LOCAL, slot);
    emitBytes(OP_GET_TUPLE_ITEM, (uint8_t)i);
    markInitialized();
    emitPrintPlan(plan->items[i], item, native, at);
    endScope();
  }

  if (plan->itemCount == 1)
    emitPrintText(native, ",");

  emitPrintText(native, ")");
}

// Writes the value in `slot` with a print native, one part at a time, so that
// the parts with a Display impl are written with their to_string().
static void emitPrintPlan(const DisplayPlan *plan, uint8_t slot,
                          const char *native, Span at) {
  switch (plan->kind) {
  case DISPLAY_PLAN_AS_IS:
  case DISPLAY_PLAN_DISPLAY:
    emitGetNative(native);
    emitBytes(OP_GET_LOCAL, slot);
    if (plan->kind == DISPLAY_PLAN_DISPLAY)
      emitDisplayToString();
    emitBytes(OP_CALL, 1);
    emitByte(OP_POP);
    break;
  case DISPLAY_PLAN_LIST:
  case DISPLAY_PLAN_ARRAY:
    emitPrintItems(plan, slot, native, at);
    break;
  case DISPLAY_PLAN_TUPLE:
    emitPrintTupleItems(plan, slot, native, at);
    break;
  }
}

// A print native called on a value with parts that have a Display impl. The
// program's native is called last with an empty string, so that it ends the
// line and gives the call its value.
static void compilePrintWithPlan(CallNode *c) {
  Span at = c->callee->span;
  const char *name = c->callee->as.variable.name.start;
  const char *piece = name[1] == 'e' ? "@eprint" : "@print";

  beginScope();
  int hidden = addHiddenLocal(at);
  if (hidden < 0)
    return;
  uint8_t slot = (uint8_t)current->locals[hidden].slot;
  compileExpr(c->args[0]);
  markInitialized();

  emitPrintPlan(c->argDisplayPlan, slot, piece, at);

  compileExpr(c->callee);
  emitStringConstant("", 0);
  emitBytes(OP_CALL, 1);
  compileBlockExprClose();
}

static void compileCall(CallNode *c) {
  if (c->callee->kind == NODE_VARIANT) {
    compileVariantCall(c);
    return;
  }

  if (c->argDisplayPlan != NULL) {
    compilePrintWithPlan(c);
    return;
  }

  // The value a method runs on, and the arguments after it. `Trait.method(x)`
  // has the value as its first argument, and any other method call has it as
  // the callee's object.
  AstNode *receiver = NULL;
  AstNode **args = c->args;
  int argCount = c->argCount;

  // `pair.0()` calls the value of an item, so it isn't a method call
  bool isMember = c->callee->kind == NODE_GET &&
                  c->callee->as.get.name.type != TOKEN_NUMBER;

  if (isMember) {
    receiver = c->callee->as.get.object;

    if (c->isTraitCall) {
      receiver = args[0];
      args++;
      argCount--;
    }
  }

  if (isMember && c->callee->as.get.primitiveOwner != NULL) {
    GetNode *g = &c->callee->as.get;
    // The checker matched the count to the method, which has at most 254
    // parameters plus the receiver
    assert(argCount + 1 <= UINT8_MAX);
    Span name = memberNameSpan(c->callee);
    currentSpan = name;
    emitGetPrimitiveMethod(g);
    // A static method has no receiver value
    int receiverCount = g->primitiveIsStatic ? 0 : 1;
    if (receiverCount == 1)
      compileExpr(receiver);
    for (int i = 0; i < argCount; i++) {
      compileExpr(args[i]);
    }
    currentSpan = name;
    emitBytes(OP_CALL, (uint8_t)(argCount + receiverCount));
    return;
  }

  // Compile method calls to OP_INVOKE instead of OP_GET_PROPERTY -> OP_CALL
  if (isMember) {
    GetNode *g = &c->callee->as.get;
    compileExpr(receiver);
    uint8_t name = propertyConstant(g);
    for (int i = 0; i < argCount; i++) {
      compileExpr(args[i]);
    }
    currentSpan = memberNameSpan(c->callee);
    emitBytes(OP_INVOKE, name);
    emitByte((uint8_t)argCount);
    return;
  }

  compileExpr(c->callee);
  for (int i = 0; i < c->argCount; i++) {
    compileExpr(c->args[i]);

    if (i == 0 && c->argUsesDisplay)
      emitDisplayToString();
  }
  emitBytes(OP_CALL, (uint8_t)c->argCount);
}

// Natives are always globals, and users can't declare `@` names, so a native
// can be referenced by name without resolving locals or upvalues.
static void emitGetNative(const char *name) {
  emitBytes(OP_GET_GLOBAL, stringConstant(name, (int)strlen(name), NULL));
}

/**
 * Joining strings: `@str_concat([s1, s2, ...])`.
 *
 * Shared by string interpolation and `+` chains of strings. It copies each
 * string once, instead of copying a growing result for every string added.
 * Call emitNativeStrConcatStart, compile the strings, then call
 * emitNativeStrConcatEnd.
 */
static void emitNativeStrConcatStart(void) { emitGetNative("@str_concat"); }

static void emitNativeStrConcatEnd(int count) {
  assert(count <= UINT8_MAX);

  emitBytes(OP_LIST, (uint8_t)count);
  emitBytes(OP_CALL, 1);
}

/**
 * String interpolation: `$"Hello {name}!"`.
 *
 * Each part is either literal text or a placeholder, converted to a string
 * the way the type checker chose.
 */

// Calls a native with a single argument, e.g. `@number_to_string(n)`
static void compileNativeCall(const char *name, AstNode *arg) {
  emitGetNative(name);
  compileExpr(arg);
  emitBytes(OP_CALL, 1);
}

/**
 * Compiles `expr` and converts its value to a string, leaving the string on
 * the stack.
 *
 * Conversions differ in shape: a native call wraps the value, but
 * Display's to_string() is called on the value after it's compiled.
 */
static void compileToString(AstNode *expr, StringConversion conversion) {
  switch (conversion) {
  case STRING_CONVERSION_UNDEFINED:
    compilerErrorAtNode(expr, "Internal error: no string conversion was chosen "
                              "for this placeholder.");
    break;
  case STRING_CONVERSION_STRING:
    compileExpr(expr);
    break;
  case STRING_CONVERSION_NUMBER:
    compileNativeCall("@number_to_string", expr);
    break;
  case STRING_CONVERSION_BOOL:
    compileNativeCall("@bool_to_string", expr);
    break;
  case STRING_CONVERSION_DISPLAY:
    compileExpr(expr);
    emitDisplayToString();
    break;
  }
}

static void compileInterpString(AstNode *node) {
  InterpStringNode *interpString = &node->as.interpString;

  if (interpString->count > UINT8_MAX) {
    compilerErrorAtNode(node, "Too many parts in interpolated string.");
    return;
  }

  // A single part needs no join.
  if (interpString->count == 1) {
    compileToString(interpString->parts[0].expr,
                    interpString->parts[0].conversion);
    return;
  }

  emitNativeStrConcatStart();

  for (int i = 0; i < interpString->count; i++) {
    compileToString(interpString->parts[i].expr,
                    interpString->parts[i].conversion);
  }

  emitNativeStrConcatEnd(interpString->count);
}

/**
 * `+` chains of strings: `a + b + c + d`.
 *
 * The parser builds `((a + b) + c) + d`, a tree of `+` nodes with the strings
 * as leaves. The compiler flattens it into a list of those strings and joins
 * them all at once.
 */

static AstNode *skipGroupings(AstNode *node) {
  while (node->kind == NODE_GROUPING)
    node = node->as.grouping.inner;
  return node;
}

// Is this `+` on two strings, possibly in parentheses?
static bool isStringConcatOperation(AstNode *node) {
  node = skipGroupings(node);
  return node->kind == NODE_BINARY && node->as.binary.isStringConcat;
}

// How many strings a chain like `a + (b + c) + d` joins. Parentheses don't
// change the result of joining strings, so they're looked through.
static int countStringConcatOperands(AstNode *node) {
  if (!isStringConcatOperation(node))
    return 1;

  node = skipGroupings(node);
  return countStringConcatOperands(node->as.binary.left) +
         countStringConcatOperands(node->as.binary.right);
}

// Writes the chain's leaves into `operands`, left to right. `count` is the
// next free slot, shared by every recursive call.
static void collectStringConcatOperands(AstNode *node, AstNode **operands,
                                        int *count) {
  if (!isStringConcatOperation(node)) {
    operands[(*count)++] = node;
    return;
  }

  node = skipGroupings(node);
  collectStringConcatOperands(node->as.binary.left, operands, count);
  collectStringConcatOperands(node->as.binary.right, operands, count);
}

/**
 * Compiles a chain of three or more strings joined with `+` as one join.
 *
 * Returns false without emitting anything when the chain is better left to
 * OP_ADD: two strings are cheaper with a single OP_ADD, and OP_LIST holds at
 * most 255 items.
 */
static bool compileStringConcatChain(AstNode *node) {
  if (!node->as.binary.isStringConcat)
    return false;

  int count = countStringConcatOperands(node);

  if (count < 3 || count > UINT8_MAX)
    return false;

  AstNode **operands =
      (AstNode **)astAllocRaw((size_t)count * sizeof(AstNode *));
  int collected = 0;

  collectStringConcatOperands(node, operands, &collected);

  emitNativeStrConcatStart();

  for (int i = 0; i < count; i++) {
    compileExpr(operands[i]);
  }

  emitNativeStrConcatEnd(count);
  return true;
}

// Calls the trait method of an operator. The receiver and arguments are
// already on the stack, and the result replaces them.
static void emitOperatorInvoke(const OperatorTrait *entry, int argCount) {
  emitBytes(OP_INVOKE,
            traitMethodConstant(entry->trait, (int)strlen(entry->trait),
                                entry->method, (int)strlen(entry->method)));
  emitByte((uint8_t)argCount);
}

// The positions that lead from a tuple to one of its items, innermost first
typedef struct TuplePath {
  const struct TuplePath *outer;
  uint8_t position;
} TuplePath;

static void emitTupleItem(const TuplePath *path) {
  if (path == NULL)
    return;

  emitTupleItem(path->outer);
  emitBytes(OP_GET_TUPLE_ITEM, path->position);
}

// The jumps that leave a comparison at the first unequal item
typedef struct {
  int *offsets;
  int count;
  int capacity;
} ExitJumps;

static void addExitJump(ExitJumps *jumps, int offset) {
  if (jumps->count == jumps->capacity) {
    jumps->capacity = jumps->capacity < 8 ? 8 : jumps->capacity * 2;
    jumps->offsets =
        (int *)realloc(jumps->offsets, (size_t)jumps->capacity * sizeof(int));

    if (jumps->offsets == NULL) {
      fprintf(stderr, "realloc failed in addExitJump\n");
      exit(1);
    }
  }

  jumps->offsets[jumps->count++] = offset;
}

// Compares the items of the tuples in two stack slots, leaving one bool
static void compileTupleItems(const TupleComparison *comparison,
                              uint8_t leftSlot, uint8_t rightSlot,
                              const TuplePath *outer, bool *isFirst,
                              ExitJumps *jumps) {
  for (int i = 0; i < comparison->count; i++) {
    const TupleItemComparison *item = &comparison->items[i];
    TuplePath path = {outer, (uint8_t)i};

    if (item->tuple != NULL) {
      compileTupleItems(item->tuple, leftSlot, rightSlot, &path, isFirst,
                        jumps);
      continue;
    }

    // The result so far is false: leave it as the answer. Otherwise drop it
    if (!*isFirst) {
      addExitJump(jumps, emitJump(OP_JUMP_IF_FALSE));
      emitByte(OP_POP);
    }

    *isFirst = false;

    emitBytes(OP_GET_LOCAL, leftSlot);
    emitTupleItem(&path);
    emitBytes(OP_GET_LOCAL, rightSlot);
    emitTupleItem(&path);

    if (item->traitDispatch != NULL)
      emitOperatorInvoke(item->traitDispatch, /*argCount=*/1);
    else
      emitByte(OP_EQUAL);
  }
}

// Compares two tuples that are already pushed, leaving whether they are equal.
// The operands stay on the stack while their items are read, so each is
// evaluated once.
static void emitTupleEquality(const TupleComparison *comparison, Token *at) {
  int rightSlot = currentStackHeight() - 1;

  if (rightSlot > UINT8_MAX) {
    compilerErrorAtToken(at, "Too many local variables in function.");
    return;
  }

  ExitJumps jumps = {NULL, 0, 0};
  bool isFirst = true;

  compileTupleItems(comparison, (uint8_t)(rightSlot - 1), (uint8_t)rightSlot,
                    NULL, &isFirst, &jumps);

  // The first jump is the longest, so it alone tells whether they all fit
  if (jumps.count > 0 &&
      currentFn()->codeCount - jumps.offsets[0] - 2 > UINT16_MAX) {
    compilerErrorAtToken(at, "Tuples are too large to compare.");
  } else {
    for (int i = 0; i < jumps.count; i++)
      patchJump(jumps.offsets[i]);
  }

  free(jumps.offsets);

  emitBytes(OP_CLOSE_BLOCK_EXPR, 2);
}

// `==` and `!=` on tuples, with both operands already pushed
static void compileTupleComparison(BinaryNode *b) {
  emitTupleEquality(b->tupleComparison, &b->op);

  if (b->op.type == TOKEN_BANG_EQUAL)
    emitByte(OP_NOT);
}

// Compiles a binary operator on structs or generic parameters, with both
// operands already pushed. `==` and `!=` call equals(). The ordering operators
// call cmp() and compare its result with 0.
static void compileTraitOperator(BinaryNode *b) {
  emitOperatorInvoke(b->traitDispatch, /*argCount=*/1);

  switch (b->op.type) {
  case TOKEN_BANG_EQUAL:
    emitByte(OP_NOT);
    break;
  case TOKEN_LESS:
    emitNumberConstant(NUMBER_KIND_I64, (NumberPayload){.i64 = 0});
    emitByte(OP_LESS);
    break;
  case TOKEN_GREATER:
    emitNumberConstant(NUMBER_KIND_I64, (NumberPayload){.i64 = 0});
    emitByte(OP_GREATER);
    break;
  case TOKEN_LESS_EQUAL:
    emitNumberConstant(NUMBER_KIND_I64, (NumberPayload){.i64 = 0});
    emitBytes(OP_GREATER, OP_NOT);
    break;
  case TOKEN_GREATER_EQUAL:
    emitNumberConstant(NUMBER_KIND_I64, (NumberPayload){.i64 = 0});
    emitBytes(OP_LESS, OP_NOT);
    break;
  default:
    break;
  }
}

// Replaces the value on top of the stack with the string its Display impl's
// to_string() returns.
static void emitDisplayToString(void) {
  emitBytes(OP_INVOKE, traitMethodConstant("Display", 7, "to_string", 9));
  emitByte(0);
}

/**
 * Is there a receiver in scope for `self` to refer to?
 *
 * True inside an instance method, and inside any closure nested within one
 * (where `self` is reached as an upvalue). False at the top level, inside a
 * plain function, and inside a static method.
 */
static bool selfInScope(void) {
  for (FnCompiler *c = current; c != NULL; c = c->enclosing) {
    if (c->type == TYPE_METHOD || c->type == TYPE_PRIMITIVE_METHOD)
      return true;
  }
  return false;
}

static void compileExprNode(AstNode *node);

// Instructions take the span of the innermost node being compiled
static void compileExpr(AstNode *node) {
  if (node == NULL)
    return;

  Span outer = currentSpan;
  currentSpan = node->span;
  compileExprNode(node);
  currentSpan = outer;
}

static void compileExprNode(AstNode *node) {
  switch (node->kind) {
  case NODE_ERROR:
    assert(false); // a file with a parse error is not compiled
    break;
  case NODE_LITERAL: {
    LiteralNode *literal = &node->as.literal;

    switch (literal->kind) {
    case LITERAL_UNIT:
      emitByte(OP_UNIT);
      break;
    case LITERAL_BOOL:
      emitByte(literal->as.boolean ? OP_TRUE : OP_FALSE);
      break;
    case LITERAL_NUMBER:
      emitNumberConstant(literal->as.number.kind, literal->as.number.as);
      break;
    case LITERAL_STRING:
      emitStringConstant(literal->as.string.chars, literal->as.string.length);
      break;
    }

    break;
  }

  case NODE_UNARY: {
    UnaryNode *u = &node->as.unary;
    compileExpr(u->operand);
    switch (u->op.type) {
    case TOKEN_BANG:
      emitByte(OP_NOT);
      break;
    case TOKEN_MINUS:
      if (u->traitDispatch != NULL)
        emitOperatorInvoke(u->traitDispatch, /*argCount=*/0);
      else
        emitByte(OP_NEGATE);
      break;
    default:
      break; // unreachable
    }
    break;
  }

  case NODE_BINARY: {
    BinaryNode *b = &node->as.binary;

    if (compileStringConcatChain(node))
      break;

    compileExpr(b->left);
    compileExpr(b->right);

    if (b->tupleComparison != NULL) {
      compileTupleComparison(b);
      break;
    }

    if (b->traitDispatch != NULL) {
      compileTraitOperator(b);
      break;
    }

    switch (b->op.type) {
    case TOKEN_BANG_EQUAL:
      emitBytes(OP_EQUAL, OP_NOT);
      break;
    case TOKEN_GREATER:
      emitByte(OP_GREATER);
      break;
    case TOKEN_GREATER_EQUAL:
      emitByte(OP_GREATER_EQUAL);
      break;
    case TOKEN_LESS:
      emitByte(OP_LESS);
      break;
    case TOKEN_LESS_EQUAL:
      emitByte(OP_LESS_EQUAL);
      break;
    case TOKEN_EQUAL_EQUAL:
      emitByte(OP_EQUAL);
      break;
    case TOKEN_PLUS:
      emitByte(OP_ADD);
      break;
    case TOKEN_MINUS:
      emitByte(OP_SUBTRACT);
      break;
    case TOKEN_STAR:
      emitByte(OP_MULTIPLY);
      break;
    case TOKEN_SLASH:
      emitByte(OP_DIVIDE);
      break;
    case TOKEN_MODULO:
      emitByte(OP_MODULO);
      break;
    default:
      break; // unreachable
    }
    break;
  }

  case NODE_GROUPING:
    compileExpr(node->as.grouping.inner);
    break;

  case NODE_CAST: {
    CastNode *c = &node->as.cast;

    // The operand stays under the result, so the net stack effect is zero.
    compileExpr(c->expr);
    emitByte(OP_CAST);
    emitByte(c->target);
    break;
  }

  case NODE_VARIABLE: {
    VariableNode *variable = &node->as.variable;

    if (variable->structName.length > 0) {
      // A struct named through a type alias, which a local can't hide
      emitBytes(OP_GET_GLOBAL, identifierConstant(&variable->structName));
      break;
    }

    VarRef ref = resolveVariable(&variable->name);
    emitBytes(ref.getOp, ref.arg);
    break;
  }

  case NODE_ASSIGN: {
    AssignNode *a = &node->as.assign;

    if (a->name.length > 0 && a->name.start[0] == '@') {
      compilerErrorAtToken(&a->name, "'@' is a reserved character");
    }

    VarRef ref = resolveVariable(&a->name);
    if (!ref.isMutable) {
      compilerErrorAtToken(&a->name, "Cannot assign to immutable binding");
    }
    compileExpr(a->value);
    emitBytes(ref.setOp, ref.arg);
    break;
  }

  case NODE_AND: {
    LogicalNode *l = &node->as.logical;
    compileExpr(l->left);
    int endJump = emitJump(OP_JUMP_IF_FALSE);
    emitByte(OP_POP);
    compileExpr(l->right);
    patchJump(endJump);
    break;
  }

  case NODE_OR: {
    LogicalNode *l = &node->as.logical;
    compileExpr(l->left);
    int elseJump = emitJump(OP_JUMP_IF_FALSE);
    int endJump = emitJump(OP_JUMP);
    patchJump(elseJump);
    emitByte(OP_POP);
    compileExpr(l->right);
    patchJump(endJump);
    break;
  }

  case NODE_OR_ELSE:
    compileOptionOrElse(node);
    break;

  case NODE_CALL:
    compileCall(&node->as.call);
    break;

  case NODE_STRUCT_INIT: {
    StructInitNode *si = &node->as.structInit;

    if (si->variant != NULL) {
      compileVariantInit(si);
      break;
    }

    if (si->structName.length > 0) {
      // A struct named through a type alias, which a local can't hide
      emitBytes(OP_GET_GLOBAL, identifierConstant(&si->structName));
    } else {
      VarRef ref = resolveVariable(&si->name);
      emitBytes(ref.getOp, ref.arg);
    }

    for (int i = 0; i < si->fieldCount; i++) {
      StructInitFieldNode *field = &si->fields[i];

      currentSpan = field->value->span;
      emitBytes(OP_CONSTANT, identifierConstant(&field->name));

      compileExpr(field->value);
    }

    currentSpan = closingSpan(node->span);
    emitBytes(OP_STRUCT_INIT, (uint8_t)si->fieldCount);
    break;
  }

  case NODE_VARIANT: {
    VariantNode *variant = &node->as.variant;
    // Enums are always globals, whatever a local of the same name holds
    emitBytes(OP_GET_GLOBAL, identifierConstant(&variant->enumName));
    emitVariantOp(OP_GET_VARIANT, variant->index, &variant->name);
    break;
  }

  case NODE_GET: {
    GetNode *g = &node->as.get;

    if (g->primitiveOwner != NULL) {
      // A static method is the function itself
      if (!g->primitiveIsStatic)
        compileExpr(g->object);

      emitGetPrimitiveMethod(g);

      if (!g->primitiveIsStatic)
        emitByte(OP_BIND_METHOD);
      break;
    }

    compileExpr(g->object);

    if (g->name.type == TOKEN_NUMBER) {
      emitBytes(OP_GET_TUPLE_ITEM, tuplePosition(&g->name));
      break;
    }

    emitBytes(OP_GET_PROPERTY, propertyConstant(g));
    break;
  }

  case NODE_SET: {
    SetNode *s = &node->as.set;
    compileExpr(s->object);
    uint8_t name = identifierConstant(&s->name);
    compileExpr(s->value);
    emitBytes(OP_SET_PROPERTY, name);
    break;
  }

  case NODE_SELF: {
    if (!selfInScope()) {
      if (current->type == TYPE_STATIC_METHOD) {
        compilerErrorAtToken(
            &node->as.self_.keyword,
            "Can't use 'self' in a static method. Add 'self' as the "
            "first parameter to make it an instance method.");
      } else {
        compilerErrorAtToken(&node->as.self_.keyword,
                             "Can't use 'self' outside of an instance method.");
      }
      emitByte(OP_UNIT);
      break;
    }
    VarRef ref = resolveVariable(&node->as.self_.keyword);
    emitBytes(ref.getOp, ref.arg);
    break;
  }

  case NODE_INDEX_GET: {
    IndexGetNode *ig = &node->as.indexGet;
    compileExpr(ig->object);
    compileExpr(ig->index);
    emitByte(OP_GET_INDEX);
    break;
  }

  case NODE_INDEX_SET: {
    IndexSetNode *is = &node->as.indexSet;
    compileExpr(is->object);
    compileExpr(is->index);
    compileExpr(is->value);
    emitByte(OP_SET_INDEX);
    break;
  }

  case NODE_ARRAY: {
    ArrayNode *arr = &node->as.array;
    if (arr->count > UINT8_MAX) {
      compilerErrorAtNode(node, "Too many elements in array literal.");
    }
    for (int i = 0; i < arr->count; i++) {
      compileExpr(arr->items[i]);
    }
    emitBytes(arr->isFixedSize ? OP_ARRAY : OP_LIST, (uint8_t)arr->count);
    break;
  }

  case NODE_TUPLE: {
    TupleNode *tuple = &node->as.tuple;

    // The parser allows at most 255 items
    for (int i = 0; i < tuple->count; i++) {
      compileExpr(tuple->items[i]);
    }
    emitBytes(OP_TUPLE, (uint8_t)tuple->count);
    break;
  }

  case NODE_INTERP_STRING:
    compileInterpString(node);
    break;

  // A lambda expression, e.g. `var f = fun (x) { x };`
  //
  // Compiles the closure and leaves it on the stack
  case NODE_FUNCTION:
    compileFunction(&node->as.function, TYPE_FUNCTION);
    break;

  case NODE_IF: {
    IfNode *f = &node->as.if_;
    compileExpr(f->condition);

    int thenJump = emitJump(OP_JUMP_IF_FALSE);
    emitByte(OP_POP);
    compileBranchValue(f->thenBranch);

    currentSpan = closingSpan(f->thenBranch->span);
    int elseJump = emitJump(OP_JUMP);
    currentSpan = node->span;

    patchJump(thenJump);
    emitByte(OP_POP);

    if (f->elseBranch != NULL) {
      compileBranchValue(f->elseBranch);
    } else {
      emitByte(OP_UNIT);
    }

    patchJump(elseJump);
    break;
  }

  case NODE_MATCH:
    compileMatch(node);
    break;

  // A block used as an EXPRESSION, e.g. `var x = { foo(); 5 };`.
  case NODE_BLOCK: {
    beginScope();
    BlockNode *blk = &node->as.block;
    currentSpan = closingSpan(node->span);
    for (int i = 0; i < blk->count; i++) {
      compileStmt(blk->stmts[i]);
    }
    if (blk->value != NULL) {
      compileExpr(blk->value);
    } else {
      emitByte(OP_UNIT);
    }

    compileBlockExprClose();
    break;
  }

  default:
    compilerErrorAtNode(node, "Internal error: not a valid expression node.");
    break;
  }
}

static void compileMatch(AstNode *node);

// True when an array pattern has to test the length of the value. `[..]` fits
// every list and array.
static bool arrayPatternTestsLength(PatternArrayNode *pa) {
  return pa->checkLength && !(pa->hasRest && pa->count == 0);
}

// True when a value can fail to fit the pattern, through a literal inside it or
// the length of a list inside it
static bool patternCanFail(AstNode *pattern) {
  if (pattern->kind == NODE_PATTERN_LITERAL ||
      pattern->kind == NODE_PATTERN_VARIANT)
    return true;

  if (pattern->kind == NODE_PATTERN_ARRAY) {
    PatternArrayNode *pa = &pattern->as.patternArray;

    if (arrayPatternTestsLength(pa))
      return true;

    for (int i = 0; i < pa->count; i++) {
      if (patternCanFail(pa->items[i]))
        return true;
    }

    return false;
  }

  if (pattern->kind == NODE_PATTERN_STRUCT) {
    PatternStructNode *ps = &pattern->as.patternStruct;

    for (int i = 0; i < ps->fieldCount; i++) {
      if (patternCanFail(ps->fields[i].pattern))
        return true;
    }
  } else if (pattern->kind == NODE_PATTERN_TUPLE) {
    PatternTupleNode *pt = &pattern->as.patternTuple;

    for (int i = 0; i < pt->count; i++) {
      if (patternCanFail(pt->items[i]))
        return true;
    }
  }

  return false;
}

// The number of tests that can fail in `pattern`: one for each literal, for
// each variant and for each length of a list
static int patternTestCount(AstNode *pattern) {
  int count = 0;

  if (pattern->kind == NODE_PATTERN_LITERAL)
    return 1;

  if (pattern->kind == NODE_PATTERN_VARIANT) {
    PatternVariantNode *pv = &pattern->as.patternVariant;

    count = 1;

    for (int i = 0; i < pv->itemCount; i++)
      count += patternTestCount(pv->items[i]);

    return count;
  }

  if (pattern->kind == NODE_PATTERN_ARRAY) {
    PatternArrayNode *pa = &pattern->as.patternArray;

    count = arrayPatternTestsLength(pa) ? 1 : 0;

    for (int i = 0; i < pa->count; i++)
      count += patternTestCount(pa->items[i]);

    return count;
  }

  if (pattern->kind == NODE_PATTERN_STRUCT) {
    PatternStructNode *ps = &pattern->as.patternStruct;

    for (int i = 0; i < ps->fieldCount; i++)
      count += patternTestCount(ps->fields[i].pattern);
  } else if (pattern->kind == NODE_PATTERN_TUPLE) {
    PatternTupleNode *pt = &pattern->as.patternTuple;

    for (int i = 0; i < pt->count; i++)
      count += patternTestCount(pt->items[i]);
  }

  return count;
}

// How to reach a part of the matched value from the value itself
typedef struct PatternStep {
  const struct PatternStep *parent;
  OpCode readOp;
  uint8_t operand;
} PatternStep;

static void emitPatternPath(const PatternStep *step) {
  if (step == NULL)
    return;

  emitPatternPath(step->parent);
  emitBytes(step->readOp, step->operand);
}

// Tests each literal, variant and list length in `pattern` against its part of
// the value in the local at `slot`. A test that fails jumps, with the `bool`
// still on the stack, and the jump is added to `failJumps`. Nothing stays on
// the stack when a test passes. A list's length is tested before its items are
// read.
static void compilePatternTests(AstNode *pattern, uint8_t slot,
                                const PatternStep *path, int *failJumps,
                                int *failCount) {
  if (pattern->kind == NODE_PATTERN_LITERAL) {
    currentSpan = pattern->span;
    emitBytes(OP_GET_LOCAL, slot);
    emitPatternPath(path);
    compileExpr(pattern->as.patternLiteral.value);
    emitByte(OP_EQUAL);
    failJumps[(*failCount)++] = emitJump(OP_JUMP_IF_FALSE);
    emitByte(OP_POP);
  } else if (pattern->kind == NODE_PATTERN_VARIANT) {
    PatternVariantNode *pv = &pattern->as.patternVariant;

    currentSpan = pattern->span;
    emitBytes(OP_GET_LOCAL, slot);
    emitPatternPath(path);

    if (pv->itemCount == 0) {
      compileExpr(pv->variant);
      emitByte(OP_EQUAL);
    } else {
      emitVariantOp(OP_TEST_VARIANT, pv->variant->as.variant.index,
                    &pv->variant->as.variant.name);
    }

    failJumps[(*failCount)++] = emitJump(OP_JUMP_IF_FALSE);
    emitByte(OP_POP);

    for (int i = 0; i < pv->itemCount; i++) {
      PatternStep step = {path, OP_GET_VARIANT_VALUE,
                          (uint8_t)pv->positions[i]};

      compilePatternTests(pv->items[i], slot, &step, failJumps, failCount);
    }
  } else if (pattern->kind == NODE_PATTERN_STRUCT) {
    PatternStructNode *ps = &pattern->as.patternStruct;

    for (int i = 0; i < ps->fieldCount; i++) {
      PatternStep step = {path, OP_GET_PROPERTY,
                          identifierConstant(&ps->fields[i].name)};

      compilePatternTests(ps->fields[i].pattern, slot, &step, failJumps,
                          failCount);
    }
  } else if (pattern->kind == NODE_PATTERN_TUPLE) {
    PatternTupleNode *pt = &pattern->as.patternTuple;

    for (int i = 0; i < pt->count; i++) {
      PatternStep step = {path, OP_GET_TUPLE_ITEM, (uint8_t)i};

      compilePatternTests(pt->items[i], slot, &step, failJumps, failCount);
    }
  } else if (pattern->kind == NODE_PATTERN_ARRAY) {
    PatternArrayNode *pa = &pattern->as.patternArray;

    if (arrayPatternTestsLength(pa)) {
      currentSpan = pattern->span;
      emitBytes(OP_GET_LOCAL, slot);
      emitPatternPath(path);
      emitBytes(pa->hasRest ? OP_TEST_MIN_LENGTH : OP_TEST_LENGTH,
                (uint8_t)pa->count);
      failJumps[(*failCount)++] = emitJump(OP_JUMP_IF_FALSE);
      emitByte(OP_POP);
    }

    for (int i = 0; i < pa->count; i++) {
      PatternStep step = {path, OP_GET_FIXED_INDEX, (uint8_t)i};

      compilePatternTests(pa->items[i], slot, &step, failJumps, failCount);
    }
  }
}

// Compiles a `match`, leaving the value of the arm that fits on the stack. The
// matched value is kept in a hidden local while the arms are tried in order.
// An arm that doesn't fit jumps to the next one. The type checker has already
// shown that some arm fits every value, so ending without one is only a guard
// that stops the program, and an arm that takes any value ends the search.
static void compileMatch(AstNode *node) {
  MatchNode *m = &node->as.match_;

  beginScope();

  int hidden = addHiddenLocal(node->span);
  if (hidden < 0)
    return;
  uint8_t slot = (uint8_t)current->locals[hidden].slot;

  compileExpr(m->value);
  markInitialized();

  int *endJumps = (int *)malloc((size_t)m->armCount * sizeof(int));
  int endJumpCount = 0;
  bool takesAnyValue = false;

  for (int i = 0; i < m->armCount && !takesAnyValue; i++) {
    AstNode *armPattern = m->arms[i].pattern;
    int *failJumps = NULL;
    int failCount = 0;
    bool hasName = armPattern->kind == NODE_PATTERN_NAME;
    bool takesApart = armPattern->kind == NODE_PATTERN_STRUCT ||
                      armPattern->kind == NODE_PATTERN_TUPLE ||
                      armPattern->kind == NODE_PATTERN_ARRAY ||
                      (armPattern->kind == NODE_PATTERN_VARIANT &&
                       armPattern->as.patternVariant.itemCount > 0);

    Span matchSpan = currentSpan;
    currentSpan = armPattern->span;

    if (patternCanFail(armPattern)) {
      failJumps =
          (int *)malloc((size_t)patternTestCount(armPattern) * sizeof(int));
      compilePatternTests(armPattern, slot, NULL, failJumps, &failCount);
    } else {
      takesAnyValue = true;
    }

    if (hasName) {
      beginScope();

      uint8_t global =
          parseVariableFromToken(&armPattern->as.patternName.name, false);
      emitBytes(OP_GET_LOCAL, slot);
      defineVariable(global);
    } else if (takesApart) {
      beginScope();
      compilePatternFrom(armPattern, slot, false, /*lengthsTested=*/true);
    }

    compileBranchValue(m->arms[i].body);
    currentSpan = closingSpan(m->arms[i].body->span);

    if (hasName || takesApart)
      compileBlockExprClose();

    if (!takesAnyValue) {
      endJumps[endJumpCount++] = emitJump(OP_JUMP);

      for (int j = 0; j < failCount; j++)
        patchJump(failJumps[j]);

      emitByte(OP_POP);
    }

    free(failJumps);
    currentSpan = matchSpan;
  }

  if (!takesAnyValue) {
    emitByte(OP_NO_MATCH);
  }

  for (int i = 0; i < endJumpCount; i++)
    patchJump(endJumps[i]);

  free(endJumps);

  currentSpan = closingSpan(node->span);
  compileBlockExprClose();
}

// `a ?? b` where `a` is an Option. A Some gives its value, otherwise the
// fallback runs.
static void compileOptionOrElse(AstNode *node) {
  LogicalNode *l = &node->as.logical;
  Token some = tokenFromCString("Some");

  beginScope();

  int hidden = addHiddenLocal(node->span);
  if (hidden < 0)
    return;
  uint8_t slot = (uint8_t)current->locals[hidden].slot;

  compileExpr(l->left);
  markInitialized();

  emitBytes(OP_GET_LOCAL, slot);
  emitVariantOp(OP_TEST_VARIANT, l->someVariant, &some);
  int notSome = emitJump(OP_JUMP_IF_FALSE);
  emitByte(OP_POP);
  emitBytes(OP_GET_LOCAL, slot);
  emitBytes(OP_GET_VARIANT_VALUE, 0);
  int done = emitJump(OP_JUMP);

  patchJump(notSome);
  emitByte(OP_POP);
  compileExpr(l->right);
  patchJump(done);

  compileBlockExprClose();
}

// An `if` branch used as a value. A statement branch has no value of its own.
static void compileBranchValue(AstNode *branch) {
  switch (branch->kind) {
  case NODE_RETURN:
  case NODE_BREAK:
  case NODE_CONTINUE:
  case NODE_WHILE:
  case NODE_FOR:
    compileStmt(branch);
    emitByte(OP_UNIT);
    break;
  default:
    compileExpr(branch);
    break;
  }
}

static void compileVarDecl(AstNode *node) {
  VarDeclNode *vd = &node->as.varDecl;
  uint8_t global = parseVariableFromToken(&vd->name, vd->isMutable);

  if (vd->initializer != NULL) {
    compileExpr(vd->initializer);
  } else {
    emitByte(OP_UNIT);
  }
  defineVariable(global);
}

// A local that nothing a program writes can refer to. It holds a value that a
// pattern destructures.
static int addHiddenLocal(Span at) {
  if (current->localCount == UINT8_COUNT) {
    compilerErrorAt(at, NULL, 0, "Too many local variables in function.");
    return -1;
  }

  Local *local = &current->locals[current->localCount];
  local->slot = currentStackHeight();
  local->name = tokenFromCString("");
  local->record = -1;
  local->depth = LOCAL_UNINITIALIZED;
  local->isCaptured = false;
  local->isMutable = false;

  return current->localCount++;
}

// Declares the variables of one part of a pattern. The part is read from the
// value in the local at `slot` with `readOp`.
static void compilePatternPartIn(AstNode *part, uint8_t slot, bool isMutable,
                                 bool lengthsTested, OpCode readOp,
                                 uint8_t operand, Span span) {
  // Every instruction for a part takes the part's span
  currentSpan = span;

  bool isGlobal = current->scopeDepth == 0;

  // A literal, or a variant that holds no values, is tested before any name is
  // declared
  if (part->kind == NODE_PATTERN_LITERAL ||
      (part->kind == NODE_PATTERN_VARIANT &&
       part->as.patternVariant.itemCount == 0))
    return;

  // `_` takes no value. A struct field is still read and dropped, so a private
  // field fails the same way as for a name.
  if (part->kind == NODE_PATTERN_WILDCARD) {
    if (readOp == OP_GET_PROPERTY) {
      emitBytes(OP_GET_LOCAL, slot);
      emitBytes(readOp, operand);
      emitByte(OP_POP);
    }
    return;
  }

  if (part->kind == NODE_PATTERN_NAME) {
    uint8_t global =
        parseVariableFromToken(&part->as.patternName.name, isMutable);

    emitBytes(OP_GET_LOCAL, slot);
    emitBytes(readOp, operand);
    defineVariable(global);
    return;
  }

  // The part is held on the stack while its own parts are read. Inside a
  // function it stays as a hidden local until the scope ends. At the top level
  // it is dropped as soon as it has been read.
  uint8_t partSlot = (uint8_t)currentStackHeight();

  if (!isGlobal) {
    int hidden = addHiddenLocal(span);
    if (hidden < 0)
      return;
    partSlot = (uint8_t)current->locals[hidden].slot;
  }

  emitBytes(OP_GET_LOCAL, slot);
  emitBytes(readOp, operand);
  markInitialized();

  compilePatternFrom(part, partSlot, isMutable, lengthsTested);

  if (isGlobal)
    emitByte(OP_POP);
}

static void compilePatternPart(AstNode *part, uint8_t slot, bool isMutable,
                               bool lengthsTested, OpCode readOp,
                               uint8_t operand, Span span) {
  Span outer = currentSpan;
  compilePatternPartIn(part, slot, isMutable, lengthsTested, readOp, operand,
                       span);
  currentSpan = outer;
}

// Declares the variables of `pattern`. Each is read from the value held in
// the local at `slot`. A list's length is stopped on unless `lengthsTested`,
// which is when the lengths were tested before.
static void compilePatternFrom(AstNode *pattern, uint8_t slot, bool isMutable,
                               bool lengthsTested) {
  if (pattern->kind == NODE_PATTERN_STRUCT) {
    PatternStructNode *ps = &pattern->as.patternStruct;

    for (int i = 0; i < ps->fieldCount; i++) {
      PatternFieldNode *field = &ps->fields[i];

      compilePatternPart(field->pattern, slot, isMutable, lengthsTested,
                         OP_GET_PROPERTY, identifierConstant(&field->name),
                         field->pattern->span);
    }
  } else if (pattern->kind == NODE_PATTERN_TUPLE) {
    PatternTupleNode *pt = &pattern->as.patternTuple;

    for (int i = 0; i < pt->count; i++)
      compilePatternPart(pt->items[i], slot, isMutable, lengthsTested,
                         OP_GET_TUPLE_ITEM, (uint8_t)i, pt->items[i]->span);
  } else if (pattern->kind == NODE_PATTERN_VARIANT) {
    PatternVariantNode *pv = &pattern->as.patternVariant;

    for (int i = 0; i < pv->itemCount; i++)
      compilePatternPart(pv->items[i], slot, isMutable, lengthsTested,
                         OP_GET_VARIANT_VALUE, (uint8_t)pv->positions[i],
                         pv->items[i]->span);
  } else if (pattern->kind == NODE_PATTERN_ARRAY) {
    PatternArrayNode *pa = &pattern->as.patternArray;

    if (!lengthsTested && arrayPatternTestsLength(pa)) {
      currentSpan = pattern->span;
      emitBytes(OP_GET_LOCAL, slot);
      emitBytes(pa->hasRest ? OP_ASSERT_MIN_LENGTH : OP_ASSERT_LENGTH,
                (uint8_t)pa->count);
    }

    for (int i = 0; i < pa->count; i++)
      compilePatternPart(pa->items[i], slot, isMutable, lengthsTested,
                         OP_GET_FIXED_INDEX, (uint8_t)i, pa->items[i]->span);
  }
}

static void compilePatternDecl(AstNode *node) {
  PatternDeclNode *pd = &node->as.patternDecl;

  // At the top level the value sits on the stack while the globals are
  // defined, and is dropped after.
  if (current->scopeDepth == 0) {
    uint8_t slot = (uint8_t)currentStackHeight();

    compileExpr(pd->initializer);
    compilePatternFrom(pd->pattern, slot, pd->isMutable,
                       /*lengthsTested=*/false);
    emitByte(OP_POP);
    return;
  }

  // Inside a function the value stays in a hidden local until the scope ends.
  int hidden = addHiddenLocal(node->span);
  if (hidden < 0)
    return;

  uint8_t slot = (uint8_t)current->locals[hidden].slot;

  compileExpr(pd->initializer);
  markInitialized();
  compilePatternFrom(pd->pattern, slot, pd->isMutable,
                     /*lengthsTested=*/false);
}

static void compileFunction(FunctionNode *fn, FunctionType type) {
  Span outer = currentSpan;
  Span span = astFunctionSpan(fn);
  // For the returns that end the body. The body's nodes set their own spans.
  currentSpan = closingSpan(span);

  FnCompiler compiler;
  initCompiler(&compiler, type, fn->isLambda ? NULL : &fn->name);
  current->fn->isPublic = fn->isPublic;
  beginScope();

  int receiverCount = type == TYPE_PRIMITIVE_METHOD ? 1 : 0;

  current->fn->arity = fn->arity + receiverCount;
  if (current->fn->arity > 255) {
    compilerErrorAtToken(&fn->name, "Can't have more than 255 parameters.");
  }
  if (receiverCount == 1) {
    Token self = tokenFromCString("self");
    declareVariable(&self, /*isMutable=*/false);
    markInitialized();
    resetStackHeight(currentStackHeight() + 1);
  }
  for (int i = 0; i < fn->arity; i++) {
    declareVariable(&fn->params[i], /*isMutable=*/true);
    markInitialized();
    // Arguments are already on the stack when the call starts, so no
    // instruction pushes them.
    resetStackHeight(currentStackHeight() + 1);
  }

  if (fn->exprBody != NULL) {
    compileExpr(fn->exprBody);
    emitValueReturn();
  } else {
    compileBlockContents(&fn->body, /*returnsValue=*/true);
  }

  int compiledIndex = endCompiler();
  int compiledUpvalueCount =
      cuGetFnByIndex(compilingUnit, compiledIndex)->upvalueCount;

  CompiledConst k;
  k.kind = CONST_FUNCTION;
  k.as.functionIndex = compiledIndex;
  currentSpan = span;
  emitBytes(OP_CLOSURE, makeConstant(k, NULL));

  for (int i = 0; i < compiledUpvalueCount; i++) {
    emitByte(compiler.upvalues[i].isLocal ? 1 : 0);
    emitByte(compiler.upvalues[i].index);
  }

  currentSpan = outer;
}

static void compileFunctionDeclStmt(AstNode *node) {
  FunctionNode *fn = &node->as.function;
  uint8_t global = parseVariableFromToken(&fn->name, /*isMutable=*/false);
  // Marked initialized *before* compiling the body so the function can call
  // itself recursively through its own local slot.
  allowSelfReference();
  compileFunction(fn, TYPE_FUNCTION);
  defineVariable(global);
}

static void compileStructDecl(AstNode *node) {
  StructNode *sn = &node->as.struct_;

  uint8_t nameConstant = identifierConstant(&sn->name);

  if (current->scopeDepth == 0) {
    checkImmutableRedeclaration(&sn->name);
    addImmutableBinding(&sn->name);
  }

  declareVariable(&sn->name, /*isMutable=*/false);

  emitBytes(OP_STRUCT, nameConstant);
  defineVariable(nameConstant);

  // Push the struct back onto the stack so the fields can be bound to it
  VarRef ref = resolveVariable(&sn->name);
  emitBytes(ref.getOp, ref.arg);

  for (int i = 0; i < sn->fieldCount; i++) {
    VarDeclNode *field = &sn->fields[i];

    currentSpan = field->span;
    uint8_t constant = identifierConstant(&field->name);
    emitBytes(OP_FIELD, constant);
    emitByte(field->isPublic ? 1 : 0);
    emitByte(field->isMutable ? 1 : 0);
  }

  currentSpan = closingSpan(node->span);
  emitByte(OP_POP);
}

static bool isPrimitiveImpl(const AstNode *node) {
  return node->kind == NODE_IMPL && node->as.impl.primitiveOwner != NULL;
}

// The most constants a function can hold, with room kept for the two a method
// takes in its installer: the closure and the global's name
#define INSTALLER_CONSTANT_LIMIT (UINT8_MAX + 1 - 2)

// Starts a function that defines methods of primitive types as globals, and is
// called once by the script
static void beginMethodInstaller(FnCompiler *installer) {
  // Named, so it doesn't take a number from the lambdas
  Token name = tokenFromCString("installMethods");
  initCompiler(installer, TYPE_FUNCTION, &name);
  beginScope();
}

// Ends the installer, and has the script call it
static void endMethodInstaller(void) {
  int index = endCompiler();

  CompiledConst k;
  k.kind = CONST_FUNCTION;
  k.as.functionIndex = index;
  emitBytes(OP_CLOSURE, makeConstant(k, NULL));
  emitBytes(OP_CALL, 0);
  emitByte(OP_POP);
}

// `impl string { ... }` and `impl Trait for string { ... }`: each method
// becomes a global function. The standard library has many of them, and a
// function has room for only so many constants, so they are defined by
// installer functions that each take as many as fit.
static void compilePrimitiveImpls(AstNode **ast, int count) {
  FnCompiler installer;
  bool open = false;

  for (int i = 0; i < count; i++) {
    if (!isPrimitiveImpl(ast[i]))
      continue;

    ImplNode *impl = &ast[i]->as.impl;
    currentSpan = ast[i]->span;

    for (int j = 0; j < impl->methodCount; j++) {
      FunctionNode *method = impl->methods[j];

      if (open && current->fn->constantCount > INSTALLER_CONSTANT_LIMIT) {
        endMethodInstaller();
        open = false;
      }

      if (!open) {
        beginMethodInstaller(&installer);
        open = true;
      }

      Span implSpan = currentSpan;
      currentSpan = astFunctionSpan(method);

      // A static method has no receiver, so it is an ordinary function
      compileFunction(method,
                      method->hasSelf ? TYPE_PRIMITIVE_METHOD : TYPE_FUNCTION);
      Token trait = declFullName(impl->traitName);
      emitBytes(OP_DEFINE_GLOBAL,
                primitiveMethodConstant(
                    impl->primitiveOwner, (int)strlen(impl->primitiveOwner),
                    impl->hasTraitName ? trait.start : NULL,
                    impl->hasTraitName ? trait.length : 0, &method->name));
      currentSpan = implSpan;
    }
  }

  if (open)
    endMethodInstaller();
}

// The `Eq` method of an enum, which an `impl Eq` replaces
static void emitDefaultEnumEquals(void) {
  FnCompiler compiler;
  Token name = tokenFromCString("equals");
  initCompiler(&compiler, TYPE_METHOD, &name);
  current->fn->isPublic = true;
  current->fn->arity = 1;
  beginScope();

  Token other = tokenFromCString("other");
  declareVariable(&other, /*isMutable=*/false);
  markInitialized();
  resetStackHeight(currentStackHeight() + 1);

  emitBytes(OP_GET_LOCAL, 0);
  emitBytes(OP_GET_LOCAL, 1);
  emitByte(OP_EQUAL);
  emitValueReturn();

  CompiledConst k;
  k.kind = CONST_FUNCTION;
  k.as.functionIndex = endCompiler();
  emitBytes(OP_CLOSURE, makeConstant(k, NULL));
  // Stored only under the trait's name, so it takes no other method's name
  emitBytes(OP_METHOD, traitMethodConstant("Eq", 2, "equals", 6));
}

// The `Eq` method of an enum with values. A variant with values is equal to one
// of the same variant whose values are all equal. A variant with no values is
// one shared object, so those are compared by identity.
static void emitEnumValuesEquals(const EnumNode *en, Span enumEnd) {
  FnCompiler compiler;
  Token name = tokenFromCString("equals");
  initCompiler(&compiler, TYPE_METHOD, &name);
  current->fn->isPublic = true;
  current->fn->arity = 1;
  beginScope();

  Token other = tokenFromCString("other");
  declareVariable(&other, /*isMutable=*/false);
  markInitialized();
  resetStackHeight(currentStackHeight() + 1);

  // Jumps that land with `false` on the stack
  ExitJumps notEqual = {NULL, 0, 0};

  for (int i = 0; i < en->variantCount; i++) {
    const EnumVariantNode *variant = &en->variants[i];

    if (variant->valueCount == 0)
      continue;

    currentSpan = variant->span;
    emitBytes(OP_GET_LOCAL, 0);
    emitVariantOp(OP_TEST_VARIANT, i, (Token *)&variant->name);
    int notThisVariant = emitJump(OP_JUMP_IF_FALSE);
    emitByte(OP_POP);

    emitBytes(OP_GET_LOCAL, 1);
    emitVariantOp(OP_TEST_VARIANT, i, (Token *)&variant->name);
    addExitJump(&notEqual, emitJump(OP_JUMP_IF_FALSE));
    emitByte(OP_POP);

    for (int j = 0; j < variant->valueCount; j++) {
      const TupleItemComparison *item = &variant->valueEquals[j];

      if (j > 0) {
        addExitJump(&notEqual, emitJump(OP_JUMP_IF_FALSE));
        emitByte(OP_POP);
      }

      emitBytes(OP_GET_LOCAL, 0);
      emitBytes(OP_GET_VARIANT_VALUE, (uint8_t)j);
      emitBytes(OP_GET_LOCAL, 1);
      emitBytes(OP_GET_VARIANT_VALUE, (uint8_t)j);

      if (item->tuple != NULL)
        emitTupleEquality(item->tuple, (Token *)&en->name);
      else if (item->traitDispatch != NULL)
        emitOperatorInvoke(item->traitDispatch, /*argCount=*/1);
      else
        emitByte(OP_EQUAL);
    }

    emitValueReturn();
    patchJump(notThisVariant);
    emitByte(OP_POP);
  }

  currentSpan = enumEnd;
  emitBytes(OP_GET_LOCAL, 0);
  emitBytes(OP_GET_LOCAL, 1);
  emitByte(OP_EQUAL);

  for (int i = 0; i < notEqual.count; i++)
    patchJump(notEqual.offsets[i]);

  free(notEqual.offsets);
  emitValueReturn();

  CompiledConst k;
  k.kind = CONST_FUNCTION;
  k.as.functionIndex = endCompiler();
  emitBytes(OP_CLOSURE, makeConstant(k, NULL));
  emitBytes(OP_METHOD, traitMethodConstant("Eq", 2, "equals", 6));
}

// How many variants one installer adds, which leaves room for its other
// constants
#define VARIANTS_PER_INSTALLER 100

static bool enumHasValues(const EnumNode *en) {
  for (int i = 0; i < en->variantCount; i++) {
    if (en->variants[i].valueCount > 0)
      return true;
  }

  return false;
}

// An enum is a struct whose variants are added by installer functions, because
// a function has room for only so many constants
static void compileEnumDecl(AstNode *node) {
  EnumNode *en = &node->as.enum_;

  if (en->variantCount > UINT16_MAX) {
    compilerErrorAtToken(&en->name, "Too many variants in one enum.");
    return;
  }

  uint8_t nameConstant = identifierConstant(&en->name);
  checkImmutableRedeclaration(&en->name);
  addImmutableBinding(&en->name);
  declareVariable(&en->name, /*isMutable=*/false);

  emitBytes(OP_ENUM, nameConstant);
  defineVariable(nameConstant);

  for (int first = 0; first < en->variantCount;
       first += VARIANTS_PER_INSTALLER) {
    FnCompiler installer;
    beginMethodInstaller(&installer);

    emitBytes(OP_GET_GLOBAL, identifierConstant(&en->name));

    for (int i = first;
         i < en->variantCount && i < first + VARIANTS_PER_INSTALLER; i++) {
      EnumVariantNode *variant = &en->variants[i];
      currentSpan = variant->span;
      uint8_t name = identifierConstant(&variant->name);
      emitBytes(OP_VARIANT, name);
      emitByte((uint8_t)variant->valueCount);

      if (variant->hasNumber) {
        emitNumberConstant(variant->numberKind, variant->number);
        emitVariantOp(OP_VARIANT_NUMBER, i, (Token *)&variant->name);
      }
    }

    currentSpan = closingSpan(node->span);

    if (first == 0 && en->generateEquals) {
      if (enumHasValues(en))
        emitEnumValuesEquals(en, currentSpan);
      else
        emitDefaultEnumEquals();
    }

    emitByte(OP_POP);
    endMethodInstaller();
  }
}

static void compileImplDecl(AstNode *node) {
  ImplNode *impl = &node->as.impl;

  assert(impl->primitiveOwner == NULL); // compilePrimitiveImpls handles those

  Token structName =
      impl->targetType != NULL
          ? internedNameToToken(typeDeclaredName(impl->targetType))
          : impl->targetName;

  // Push the struct onto the stack so the methods can be bound to it
  VarRef ref = resolveVariable(&structName);
  emitBytes(ref.getOp, ref.arg);

  Token previousImplTargetName = currentImplTargetName;
  bool hadCurrentImplTargetName = hasCurrentImplTargetName;
  currentImplTargetName = structName;
  hasCurrentImplTargetName = true;

  for (int i = 0; i < impl->methodCount; i++) {
    FunctionNode *method = impl->methods[i];
    currentSpan = astFunctionSpan(method);
    uint8_t constant = identifierConstant(&method->name);

    FunctionType type = method->hasSelf ? TYPE_METHOD : TYPE_STATIC_METHOD;

    compileFunction(method, type);

    if (impl->hasTraitName) {
      // Also stored under the trait's name, which no method of the struct
      // can take
      emitBytes(OP_TRAIT_METHOD, constant);
      Token traitName = declFullName(impl->traitName);
      const char *trait =
          impl->traitKey != NULL ? impl->traitKey : traitName.start;
      int traitLength = impl->traitKey != NULL ? (int)strlen(impl->traitKey)
                                               : traitName.length;

      emitByte(traitMethodConstant(trait, traitLength, method->name.start,
                                   method->name.length));
    } else {
      emitBytes(OP_METHOD, constant);
    }
  }

  currentImplTargetName = previousImplTargetName;
  hasCurrentImplTargetName = hadCurrentImplTargetName;

  currentSpan = closingSpan(node->span);
  emitByte(OP_POP); // pop the struct off the stack
}

static void compileReturn(AstNode *node) {
  ReturnNode *r = &node->as.return_;

  if (current->type == TYPE_SCRIPT) {
    compilerErrorAtNode(node, "Can't return from top-level code.");
  }

  if (r->value == NULL) {
    emitByte(OP_UNIT);
  } else {
    compileExpr(r->value);
  }

  emitValueReturn();
}

static void compileBreak(AstNode *node) {
  if (currentLoop == NULL) {
    compilerErrorAtNode(node, "Can't use 'break' outside of a loop.");
    return;
  }

  if (currentLoop->breakCount == UINT8_COUNT) {
    compilerErrorAtNode(node, "Too many breaks in one loop.");
    return;
  }

  emitPopsToDepth(currentLoop->scopeDepth); // non-destructive
  currentLoop->breakJumps[currentLoop->breakCount++] = emitJump(OP_JUMP);
}

static void compileContinue(AstNode *node) {
  if (currentLoop == NULL) {
    compilerErrorAtNode(node, "Can't use 'continue' outside of a loop.");
    return;
  }

  emitPopsToDepth(currentLoop->continueDepth); // non-destructive
  emitLoop(currentLoop->continueTarget);
}

/**
 * @param int The scope depth when entering the loop. This is what the break
 * statement will jump to.
 */
static void beginLoop(LoopCompiler *loop, int scopeDepth) {
  loop->enclosing = currentLoop;
  loop->scopeDepth = scopeDepth;
  loop->breakCount = 0;
  currentLoop = loop;
}

/**
 * Patches every `break` in this loop to jump here, then pops the loop.
 */
static void endLoop(void) {
  for (int i = 0; i < currentLoop->breakCount; i++) {
    patchJump(currentLoop->breakJumps[i]);
  }

  currentLoop = currentLoop->enclosing;
}

static void compileIf(AstNode *node) {
  IfNode *f = &node->as.if_;

  compileExpr(f->condition);

  int thenJump = emitJump(OP_JUMP_IF_FALSE);
  emitByte(OP_POP);
  compileStmt(f->thenBranch);

  currentSpan = closingSpan(f->thenBranch->span);
  int elseJump = emitJump(OP_JUMP);
  currentSpan = node->span;

  patchJump(thenJump);
  emitByte(OP_POP);

  if (f->elseBranch != NULL) {
    compileStmt(f->elseBranch);
  }

  patchJump(elseJump);
}

static void compileWhile(AstNode *node) {
  WhileNode *w = &node->as.while_;

  int loopStart = currentFn()->codeCount;

  compileExpr(w->condition);

  int exitJump = emitJump(OP_JUMP_IF_FALSE);
  emitByte(OP_POP);

  LoopCompiler loop;
  beginLoop(&loop, current->scopeDepth);
  loop.continueTarget = loopStart;
  loop.continueDepth = current->scopeDepth;

  compileStmt(w->body);

  currentSpan = closingSpan(node->span);
  emitLoop(loopStart);

  patchJump(exitJump);
  emitByte(OP_POP);

  endLoop();
}

static void compileFor(AstNode *node) {
  ForNode *f = &node->as.for_;

  int outerDepth = current->scopeDepth;

  if (f->init != NULL) {
    beginScope();
    compileStmt(f->init);
  }

  int loopStart = currentFn()->codeCount;

  compileExpr(f->condition);

  int exitJump = emitJump(OP_JUMP_IF_FALSE);
  emitByte(OP_POP);

  if (f->increment != NULL) {
    int bodyJump = emitJump(OP_JUMP);
    int incrementStart = currentFn()->codeCount;
    compileExpr(f->increment);
    currentSpan = f->increment->span;
    emitByte(OP_POP);
    emitLoop(loopStart);
    currentSpan = node->span;
    loopStart = incrementStart;
    patchJump(bodyJump);
  }

  LoopCompiler loop;
  beginLoop(&loop, outerDepth);
  loop.continueTarget = loopStart;
  loop.continueDepth = current->scopeDepth;

  compileStmt(f->body);

  currentSpan = closingSpan(node->span);
  emitLoop(loopStart);

  patchJump(exitJump);
  emitByte(OP_POP);

  if (f->init != NULL) {
    endScope();
  }

  endLoop();
}

// Used for function declarations (where an implicit return is used)
// and block statements (where an implicit return is disguarded)
// Only a function body returns its final value. In any other block it is
// discarded.
static void compileBlockContents(BlockNode *block, bool returnsValue) {
  for (int i = 0; i < block->count; i++) {
    compileStmt(block->stmts[i]);
  }

  if (block->value != NULL) {
    compileExpr(block->value);

    if (returnsValue) {
      emitValueReturn();
    } else {
      emitByte(OP_POP);
    }
  }
}

static void compileStmtNode(AstNode *node);

static void compileStmt(AstNode *node) {
  if (node == NULL)
    return;

  Span outer = currentSpan;
  currentSpan = node->span;
  compileStmtNode(node);
  currentSpan = outer;
}

static void compileStmtNode(AstNode *node) {
  int heightBefore = currentStackHeight();
  int localsBefore = current->localCount;

  switch (node->kind) {
  case NODE_USE:
    break;

  case NODE_EXPR_STMT:
    compileExpr(node->as.exprStmt.expr);
    emitByte(OP_POP);
    break;

  case NODE_VAR_DECL:
    compileVarDecl(node);
    break;

  case NODE_PATTERN_DECL:
    compilePatternDecl(node);
    break;

  case NODE_BLOCK:
    beginScope();
    currentSpan = closingSpan(node->span);
    compileBlockContents(&node->as.block, /*returnsValue=*/false);
    endScope();
    break;

  case NODE_IF:
    compileIf(node);
    break;

  case NODE_WHILE:
    compileWhile(node);
    break;

  case NODE_FOR:
    compileFor(node);
    break;

  // These leave through a jump or return, so code right after them never
  // runs. Restoring the height keeps that dead code consistent with the
  // locals still in scope.
  case NODE_RETURN: {
    int height = currentStackHeight();
    compileReturn(node);
    resetStackHeight(height);
    break;
  }

  case NODE_BREAK: {
    int height = currentStackHeight();
    compileBreak(node);
    resetStackHeight(height);
    break;
  }

  case NODE_CONTINUE: {
    int height = currentStackHeight();
    compileContinue(node);
    resetStackHeight(height);
    break;
  }

  case NODE_FUNCTION:
    // The VM defines natives itself
    if (!node->as.function.isNative)
      compileFunctionDeclStmt(node);
    break;

  case NODE_ENUM:
    compileEnumDecl(node);
    break;

  case NODE_STRUCT:
    compileStructDecl(node);
    break;

  case NODE_IMPL:
    compileImplDecl(node);
    break;

  case NODE_TYPE_ALIAS:
  case NODE_TRAIT:
    // No runtime representation, skip compilation.
    break;

  default:
    compileExpr(node);
    emitByte(OP_POP);
    break;
  }

  countEmittedCode();

  // A statement leaves only the locals it declares on the stack. Anything
  // else means an OpInfo entry is wrong.
  checkStackHeight(!current->isReachable ||
                       current->stackHeight - heightBefore ==
                           current->localCount - localsBefore,
                   node->span);
}

CompiledUnit *compile(AstNode **ast, int count, Span end,
                      const char *sourceName) {
  TRACELN("  compiler.compile()");

  CompiledUnit *unit = malloc(sizeof(CompiledUnit));
  if (unit == NULL) {
    fprintf(stderr, "malloc failed in compile");
    exit(EXIT_CODE_OS_ERR);
  }
  cuInit(unit);
  cuAddSource(unit, sourceName);

  compilingUnit = unit;
  hadError = false;

  FnCompiler compiler;
  initCompiler(&compiler, TYPE_SCRIPT, NULL);

  compilerAddReadOnlyGlobals(ast, count);

  // Hoist top-level function declarations.
  for (int i = 0; i < count; i++) {
    if (ast[i]->kind == NODE_FUNCTION) {
      compileStmt(ast[i]);
    }
  }

  // Hoist top-level struct and enum declarations.
  for (int i = 0; i < count; i++) {
    if (ast[i]->kind == NODE_STRUCT || ast[i]->kind == NODE_ENUM) {
      compileStmt(ast[i]);
    }
  }

  compilePrimitiveImpls(ast, count);

  // Hoist trait implementation blocks
  for (int i = 0; i < count; i++) {
    if (ast[i]->kind == NODE_IMPL && ast[i]->as.impl.hasTraitName &&
        !isPrimitiveImpl(ast[i])) {
      compileStmt(ast[i]);
    }
  }

  // Compile everything else
  for (int i = 0; i < count; i++) {
    bool alreadyCompiled =
        ast[i]->kind == NODE_FUNCTION || ast[i]->kind == NODE_STRUCT ||
        ast[i]->kind == NODE_ENUM ||
        (ast[i]->kind == NODE_IMPL && ast[i]->as.impl.hasTraitName) ||
        isPrimitiveImpl(ast[i]);

    if (!alreadyCompiled)
      compileStmt(ast[i]);
  }

  currentSpan = end;

  endCompiler();

  bool ok = !hadError;
  compilingUnit = NULL;

  if (!ok) {
    freeCompiledUnit(unit);
    free(unit);
    return NULL;
  }

  return unit;
}
