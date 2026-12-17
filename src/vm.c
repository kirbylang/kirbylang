#include "error_position.h"
#include "sys/stat.h"
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "asserts.h"
#include "ast.h"
#include "common.h"
#include "debug.h"
#include "gc.h"
#include "loader.h"
#include "native.h"
#include "number_ops.h"
#include "object.h"
#include "random.h"
#include "string.h"
#include "version.h"
#include "vm.h"

static void resetStack(void);
void runtimeError(VM *vm, const char *format, ...);
static Value peekStack(int distance);
static InterpretResult run(void);
static void concatenate(void);
static bool call(ObjClosure *function, int argCount);
static InterpretResult run(void);

VM vm;
GC gcInstance;

/**
 * Mark the VM's roots in the garbage collector
 */
static void markVMRoots(GC *gc, void *ctx) {
  (void)ctx;

  for (Value *slot = vm.stack; slot < vm.stackTop; slot++) {
    markValue(gc, *slot);
  }

  for (int i = 0; i < vm.frameCount; i++) {
    markObject(gc, (Obj *)vm.frames[i].closure);
  }

  for (ObjUpvalue *upvalue = vm.openUpvalues; upvalue != NULL;
       upvalue = upvalue->next) {
    markObject(gc, (Obj *)upvalue);
  }

  markTable(gc, &vm.globals);

  for (int i = 0; i < STDLIB_ENUM_COUNT; i++)
    markObject(gc, (Obj *)vm.stdlibEnums[i]);
}

InterpretResult interpretFunction(ObjFunction *function) {
  TRACELN("vm.interpretFunction()");

  if (function == NULL)
    return INTERPRET_COMPILE_ERROR;

  pushOnStack(OBJ_VAL(function));
  ObjClosure *closure = newClosure(vm.gc, function);
  popFromStack();

  pushOnStack(OBJ_VAL(closure));
  call(closure, 0);

  return run();
}

InterpretResult interpret(CompiledUnit *unit, bool disassembleCode) {
  TRACELN("vm.interpret()");

  ObjFunction *function = loadUnit(&vm, unit, disassembleCode);

  freeCompiledUnit(unit);
  free(unit);

  return interpretFunction(function);
}

InterpretResult interpretMain(void) {
  TRACELN("vm.interpretMain()");

  // Nothing allocates between copyString() and tableGet(), so the new string
  // needs no GC protection.
  ObjString *name = copyString(vm.gc, "main", 4);
  Value main;

  if (!tableGet(&vm.globals, name, &main) || !IS_CLOSURE(main)) {
    runtimeError(&vm, "No 'main' function.");
    return INTERPRET_RUNTIME_ERROR;
  }

  pushOnStack(main);

  if (!call(AS_CLOSURE(main), 0))
    return INTERPRET_RUNTIME_ERROR;

  return run();
}

static void resetStack(void) {
  vm.stackTop = vm.stack;
  vm.frameCount = 0;
  vm.openUpvalues = NULL;
}

void runtimeError(VM *vm, const char *format, ...) {
  va_list args;
  va_start(args, format);
  vfprintf(stderr, format, args);
  va_end(args);
  fputs("\n", stderr);

  for (int i = vm->frameCount - 1; i >= 0; i--) {
    CallFrame *frame = &vm->frames[i];
    ObjFunction *function = frame->closure->function;
    size_t instruction = frame->ip - function->chunk.code - 1;

    Span span = chunkSpan(&function->chunk, (int)instruction);
    printErrorPosition(
        function->sourcePath == NULL ? NULL : function->sourcePath->chars,
        span.startLine, span.startColumn);
    fputs(" in ", stderr);

    if (function->name == NULL) {
      fprintf(stderr, "script\n");
    } else {
      fprintf(stderr, "%s()\n", function->name->chars);
    }
  }

  resetStack();
}

void initVM(int argc, char *argv[]) {
  TRACELN("vm.initVM()");
  randomInit();
  resetStack();
  vm.argc = argc;
  vm.argv = argv;
  vm.keepToolingData = false;

  vm.gc = &gcInstance;
  vm.gc->objects = NULL;
  vm.gc->bytesAllocated = 0;
  vm.gc->nextGC = 1024 * 1024;

  vm.gc->grayCount = 0;
  vm.gc->grayCapacity = 0;
  vm.gc->grayStack = NULL;

  initTable(&vm.gc->strings);

  vm.gc->rootMarkerCallback = markVMRoots;
  vm.gc->rootMarkerCtx = NULL;

  initTable(&vm.globals);

  for (int i = 0; i < STDLIB_ENUM_COUNT; i++)
    vm.stdlibEnums[i] = NULL;

  defineAllNatives(&vm);
}

void freeVM(void) {
  TRACELN("vm.freeVM()");
  freeTable(vm.gc, &vm.globals);
  freeTable(vm.gc, &vm.gc->strings);
  freeObjects(vm.gc);
}

void pushOnStack(Value value) {
  *vm.stackTop = value;
  vm.stackTop++;
}

Value popFromStack(void) {
  vm.stackTop--;
  return *vm.stackTop;
}

void popNFromStack(int count) { vm.stackTop -= count; }

static Value peekStack(int distance) { return vm.stackTop[-1 - distance]; }

static bool call(ObjClosure *closure, int argCount) {
  if (argCount != closure->function->arity) {
    runtimeError(&vm, "Expected %d arguments but got %d.",
                 closure->function->arity, argCount);
    return false;
  }

  if (vm.frameCount == FRAMES_MAX) {
    runtimeError(&vm, "Stack overflow.");
    return false;
  }

  CallFrame *frame = &vm.frames[vm.frameCount++];
  frame->closure = closure;
  frame->ip = closure->function->chunk.code;
  frame->slots = vm.stackTop - argCount - 1;
  return true;
}

// Moves the arguments up a slot and puts the receiver before them. The callee's
// slot holds the method itself, as in a plain call of it.
static bool callWithReceiverArgument(ObjBoundMethod *bound, int argCount) {
  Value receiver = bound->receiver;
  ObjClosure *method = bound->method;
  Value *args = vm.stackTop - argCount;

  // The extra slot is only sure to exist while another frame fits
  if (vm.frameCount == FRAMES_MAX) {
    runtimeError(&vm, "Stack overflow.");
    return false;
  }

  memmove(args + 1, args, (size_t)argCount * sizeof(Value));
  args[0] = receiver;
  args[-1] = OBJ_VAL(method);
  vm.stackTop++;

  return call(method, argCount + 1);
}

static bool callValue(Value callee, int argCount) {
  if (IS_OBJ(callee)) {
    switch (OBJ_TYPE(callee)) {
    case OBJ_BOUND_METHOD: {
      ObjBoundMethod *bound = AS_BOUND_METHOD(callee);

      if (bound->receiverIsArgument)
        return callWithReceiverArgument(bound, argCount);

      vm.stackTop[-argCount - 1] = bound->receiver;
      return call(bound->method, argCount);
    }
    case OBJ_CLOSURE:
      return call(AS_CLOSURE(callee), argCount);
    case OBJ_NATIVE: {
      NativeFn native = AS_NATIVE(callee);
      Value result = native(&vm, argCount, vm.stackTop - argCount);
      vm.stackTop -= argCount + 1;
      pushOnStack(result);
      return true;
    }
    default: {
      // Handled below
      break;
    }
    }
  }

  runtimeError(&vm, "Not callable.");

  return false;
}

// The struct or enum whose private members the currently executing code may
// touch, or NULL at the top level / inside a plain function.
static Obj *currentOwner(void) {
  if (vm.frameCount == 0)
    return NULL;

  return vm.frames[vm.frameCount - 1].closure->owner;
}

// Visibility is per-type, not per-instance: a method of struct T may read the
// private fields of any T struct, not only its own `self`.
static bool canAccess(Obj *declaration, bool isPublic) {
  return isPublic || currentOwner() == declaration;
}

// A trait's method is named `Source[i64].next` when the impl gave the trait
// type arguments. Returns the name as `Source.next`, or NULL when it has none.
static ObjString *withoutTraitArguments(ObjString *name) {
  const char *open = strchr(name->chars, '[');

  if (open == NULL)
    return NULL;

  const char *close = open;
  int depth = 0;

  do {
    if (*close == '[')
      depth++;
    else if (*close == ']')
      depth--;
    close++;
  } while (depth > 0 && *close != '\0');

  int prefix = (int)(open - name->chars);
  int suffix = name->length - (int)(close - name->chars);
  char *plain = (char *)malloc((size_t)(prefix + suffix) + 1);

  if (plain == NULL) {
    fprintf(stderr, "malloc failed in withoutTraitArguments\n");
    exit(1);
  }

  memcpy(plain, name->chars, (size_t)prefix);
  memcpy(plain + prefix, close, (size_t)suffix);

  ObjString *result = copyString(vm.gc, plain, prefix + suffix);
  free(plain);
  return result;
}

// The method with the name, or the one for the trait without its arguments:
// generic code names `Source[i64].next`, while an impl that leaves the
// arguments open, as `impl[T] Source[T] for Box[T]`, has `Source.next`.
static bool findMethod(Obj *declaration, ObjString *name, Value *method) {
  Table *methods = declarationMethods(declaration);

  if (tableGet(methods, name, method))
    return true;

  ObjString *plain = withoutTraitArguments(name);
  return plain != NULL && tableGet(methods, plain, method);
}

static bool invokeFromDeclaration(Obj *declaration, ObjString *name,
                                  int argCount) {
  Value method;
  if (!findMethod(declaration, name, &method)) {
    runtimeError(&vm, "Undefined property '%s'.", name->chars);
    return false;
  }

  if (AS_CLOSURE(method)->function->isStatic) {
    runtimeError(&vm,
                 "'%s' is a static method. Call it on '%s' instead of on an "
                 "instance.",
                 name->chars, declarationName(declaration)->chars);
    return false;
  }

  if (!canAccess(declaration, AS_CLOSURE(method)->function->isPublic)) {
    runtimeError(&vm, "Method '%s' is private to '%s'.", name->chars,
                 declarationName(declaration)->chars);
    return false;
  }

  return call(AS_CLOSURE(method), argCount);
}

static bool invokeStatic(Obj *declaration, ObjString *name, int argCount) {
  Value method;
  if (!tableGet(declarationMethods(declaration), name, &method)) {
    runtimeError(&vm, "Undefined property '%s'.", name->chars);
    return false;
  }

  if (!AS_CLOSURE(method)->function->isStatic) {
    runtimeError(&vm,
                 "'%s' is an instance method and needs an instance of '%s' to "
                 "be called on.",
                 name->chars, declarationName(declaration)->chars);
    return false;
  }

  if (!canAccess(declaration, AS_CLOSURE(method)->function->isPublic)) {
    runtimeError(&vm, "Method '%s' is private to '%s'.", name->chars,
                 declarationName(declaration)->chars);
    return false;
  }

  return call(AS_CLOSURE(method), argCount);
}

// Replaces the value and the method on top of the stack with the two bound
// together
static void bindArgumentMethod(void) {
  ObjBoundMethod *bound =
      newBoundMethod(vm.gc, peekStack(1), AS_CLOSURE(peekStack(0)));
  bound->receiverIsArgument = true;
  popFromStack();
  popFromStack();
  pushOnStack(OBJ_VAL(bound));
}

// Binds a number on top of the stack to its method for an operator trait, such
// as `Add.add`, which the standard library declares as `u8.Add.add`
static bool bindNumberMethod(ObjString *name) {
  const char *kind = numberKindInfo(peekStack(0).as.number.kind)->name;
  char global[64];
  int length = snprintf(global, sizeof(global), "%s.%s", kind, name->chars);

  Value method;

  if (length >= (int)sizeof(global) ||
      !tableGet(&vm.globals, copyString(vm.gc, global, length), &method)) {
    runtimeError(&vm, "Undefined property '%s'.", name->chars);
    return false;
  }

  pushOnStack(method);
  bindArgumentMethod();
  return true;
}

// Calls a method that the standard library or the program wrote for a
// primitive type, such as `i64.Display.to_string`. The receiver is the first
// argument. Generic code reaches such a method by its name, since a primitive
// has no method table.
static bool invokePrimitiveMethod(const char *owner, ObjString *name,
                                  int argCount) {
  char global[256];
  int length = snprintf(global, sizeof(global), "%s.%s", owner, name->chars);

  Value method;

  if (length >= (int)sizeof(global) ||
      !tableGet(&vm.globals, copyString(vm.gc, global, length), &method)) {
    // Generic code names the trait with its arguments, and the impl may not
    ObjString *plain = withoutTraitArguments(name);
    char plainGlobal[256];
    int plainLength = plain == NULL ? 0
                                    : snprintf(plainGlobal, sizeof(plainGlobal),
                                               "%s.%s", owner, plain->chars);

    if (plain == NULL || plainLength >= (int)sizeof(plainGlobal) ||
        !tableGet(&vm.globals, copyString(vm.gc, plainGlobal, plainLength),
                  &method)) {
      runtimeError(&vm, "Only instances have methods.");
      return false;
    }
  }

  // Make room below the receiver for the function, as a call expects
  pushOnStack(UNIT_VAL);
  Value *receiver = vm.stackTop - argCount - 2;
  memmove(receiver + 1, receiver, sizeof(Value) * (size_t)(argCount + 1));
  *receiver = method;

  return call(AS_CLOSURE(method), argCount + 1);
}

#define NUMBERS_OF_SAME_TYPE "Operands must be two numbers of the same type."

static bool numberBinary(NumberOp op, const char *mismatchMessage);
static bool numberNegate(void);
static bool numberThreeWayCompare(void);

// The methods a number has for the operator traits (Add, Sub, Mul, Div, Mod,
// Neg, Eq and Ord), so generic code that calls them works when the type
// argument is a number. They are called by their trait-qualified names, such
// as `Add.add`.
static bool invokeNumber(ObjString *name, int argCount) {
  static const struct {
    const char *name;
    NumberOp op;
  } arithmetic[] = {
      {"Add.add", NUMBER_OP_ADD},      {"Sub.sub", NUMBER_OP_SUBTRACT},
      {"Mul.mul", NUMBER_OP_MULTIPLY}, {"Div.div", NUMBER_OP_DIVIDE},
      {"Mod.mod", NUMBER_OP_MODULO},
  };

  for (size_t i = 0; i < sizeof(arithmetic) / sizeof(arithmetic[0]); i++) {
    if (strcmp(name->chars, arithmetic[i].name) == 0 && argCount == 1)
      return numberBinary(arithmetic[i].op, NUMBERS_OF_SAME_TYPE);
  }

  if (strcmp(name->chars, "Neg.neg") == 0 && argCount == 0)
    return numberNegate();

  if (strcmp(name->chars, "Eq.equals") == 0 && argCount == 1) {
    Value b = popFromStack();
    Value a = popFromStack();
    pushOnStack(BOOL_VAL(valuesEqual(a, b)));
    return true;
  }

  if (strcmp(name->chars, "Ord.cmp") == 0 && argCount == 1)
    return numberThreeWayCompare();

  return invokePrimitiveMethod(
      numberKindInfo(peekStack(argCount).as.number.kind)->name, name, argCount);
}

static bool invoke(ObjString *name, int argCount) {
  Value caller = peekStack(argCount);

  if (IS_STRUCT(caller) || IS_ENUM(caller)) {
    return invokeStatic(AS_OBJ(caller), name, argCount);
  }

  if (IS_NUMBER(caller))
    return invokeNumber(name, argCount);

  if (IS_VARIANT(caller))
    return invokeFromDeclaration((Obj *)AS_VARIANT(caller)->enum_, name,
                                 argCount);

  if (IS_BOOL(caller))
    return invokePrimitiveMethod("bool", name, argCount);

  if (IS_UNIT(caller))
    return invokePrimitiveMethod("unit", name, argCount);

  if (IS_STRING(caller))
    return invokePrimitiveMethod("string", name, argCount);

  if (IS_LIST(caller))
    return invokePrimitiveMethod("list", name, argCount);

  if (IS_ARRAY(caller))
    return invokePrimitiveMethod("array", name, argCount);

  if (IS_TUPLE(caller)) {
    const char *owner = tupleOwnerName(AS_TUPLE(caller)->count);

    if (owner != NULL)
      return invokePrimitiveMethod(owner, name, argCount);
  }

  if (!IS_INSTANCE(caller)) {
    runtimeError(&vm, "Only instances have methods.");
    return false;
  }

  ObjInstance *instance = AS_INSTANCE(caller);

  int slot;

  if (structFieldSlot(instance->struct_, name, &slot)) {
    if (!canAccess((Obj *)instance->struct_,
                   instance->struct_->fieldPublic[slot])) {
      Value method;
      if (tableGet(&instance->struct_->methods, name, &method))
        return invokeFromDeclaration((Obj *)instance->struct_, name, argCount);

      runtimeError(&vm, "Field '%s' is private to '%s'.", name->chars,
                   instance->struct_->name->chars);
      return false;
    }

    Value fieldValue = instance->fields[slot];

    // Swap the receiver with the field value where the field value is a
    // function
    //
    // | argCount |          -argCount - 1 |
    // |----------|------------------------|
    // |        0 |                     -1 |
    // |        1 |                     -2 |
    // |        2 |                     -3 |
    // |        3 |                     -4 |
    vm.stackTop[-argCount - 1] = fieldValue;

    return callValue(fieldValue, argCount);
  }

  return invokeFromDeclaration((Obj *)instance->struct_, name, argCount);
}

typedef enum {
  // Method is not defined
  BIND_NOT_FOUND,
  BIND_OK,
  // Indicates the method was accessed incorrectly (static methods called on
  // instance)
  BIND_ERROR,
} BindResult;

static BindResult bindMethod(Obj *declaration, ObjString *name) {
  Value method;
  if (!tableGet(declarationMethods(declaration), name, &method)) {
    return BIND_NOT_FOUND;
  }

  if (AS_CLOSURE(method)->function->isStatic) {
    runtimeError(&vm,
                 "'%s' is a static method. Access it on '%s' instead of on an "
                 "instance.",
                 name->chars, declarationName(declaration)->chars);
    return BIND_ERROR;
  }

  if (!canAccess(declaration, AS_CLOSURE(method)->function->isPublic)) {
    runtimeError(&vm, "Method '%s' is private to '%s'.", name->chars,
                 declarationName(declaration)->chars);
    return BIND_ERROR;
  }

  ObjBoundMethod *bound =
      newBoundMethod(vm.gc, peekStack(0), AS_CLOSURE(method));
  popFromStack();
  pushOnStack(OBJ_VAL(bound));
  return BIND_OK;
}

static ObjUpvalue *captureUpvalue(Value *local) {
  ObjUpvalue *prevUpvalue = NULL;
  ObjUpvalue *upvalue = vm.openUpvalues;
  while (upvalue != NULL && upvalue->location > local) {
    prevUpvalue = upvalue;
    upvalue = upvalue->next;
  }

  if (upvalue != NULL && upvalue->location == local) {
    return upvalue;
  }

  ObjUpvalue *createdUpvalue = newUpvalue(vm.gc, local);

  createdUpvalue->next = upvalue;

  if (prevUpvalue == NULL) {
    vm.openUpvalues = createdUpvalue;
  } else {
    prevUpvalue->next = createdUpvalue;
  }

  return createdUpvalue;
}

static void closeUpvalues(Value *last) {
  while (vm.openUpvalues != NULL && vm.openUpvalues->location >= last) {
    ObjUpvalue *upvalue = vm.openUpvalues;
    upvalue->closed = *upvalue->location;
    upvalue->location = &upvalue->closed;
    vm.openUpvalues = upvalue->next;
  }
}

// Binds the closure on top of the stack to the struct below it as `name`, and
// also as `qualifiedName` when that isn't NULL.
static bool defineMethod(ObjString *name, ObjString *qualifiedName) {
  Value method = peekStack(0);
  Value target = peekStack(1);

  if (!IS_STRUCT(target) && !IS_ENUM(target)) {
    runtimeError(&vm, "Only structs and enums can have implementations");
    return false;
  }

  Obj *declaration = AS_OBJ(target);
  Table *methods = declarationMethods(declaration);

  // Membership is recorded per closure rather than per function so that a
  // struct declared inside a function (a fresh ObjStruct on every call) still
  // pairs with the closures created alongside it.
  AS_CLOSURE(method)->owner = declaration;

  Value existing;

  // A trait method takes the plain name only if no other method has it
  if (qualifiedName == NULL || !tableGet(methods, name, &existing))
    tableSet(vm.gc, methods, name, method);

  if (qualifiedName != NULL)
    tableSet(vm.gc, methods, qualifiedName, method);

  // `Source[i64].next` is also `Source.next` when no other impl has taken it,
  // for generic code that can't name the arguments
  ObjString *plain =
      qualifiedName == NULL ? NULL : withoutTraitArguments(qualifiedName);

  if (plain != NULL && !tableGet(methods, plain, &existing)) {
    pushOnStack(OBJ_VAL(plain));
    tableSet(vm.gc, methods, plain, method);
    popFromStack();
  }

  popFromStack();
  return true;
}

static bool isFalsey(Value value) { return IS_BOOL(value) && !AS_BOOL(value); }

static void concatenate(void) {
  ObjString *b = AS_STRING(peekStack(0));
  ObjString *a = AS_STRING(peekStack(1));

  int length = a->length + b->length;
  char *chars = ALLOCATE(vm.gc, char, length + 1);
  memcpy(chars, a->chars, a->length);
  memcpy(chars + a->length, b->chars, b->length);
  chars[length] = '\0';

  ObjString *result = takeString(vm.gc, chars, length);
  popFromStack();
  popFromStack();
  pushOnStack(OBJ_VAL(result));
}

// Turns an index of any number kind into a position in the array. Returns an
// error message when it is not a whole number inside the array.
static const char *arrayPosition(Value index, int count, int *position) {
  NumberKind kind = index.as.number.kind;
  const NumberKindInfo *info = numberKindInfo(kind);
  NumberPayload payload = index.as.number.as;

  if (info->isFloat) {
    if (payload.f64 != floor(payload.f64))
      return "Array index must be a whole number.";

    if (payload.f64 < 0 || payload.f64 >= count)
      return "Array index out of bounds.";

    *position = (int)payload.f64;
    return NULL;
  }

  if (info->isSigned ? (payload.i64 < 0 || payload.i64 >= count)
                     : payload.u64 >= (uint64_t)count)
    return "Array index out of bounds.";

  *position = (int)payload.u64;
  return NULL;
}

static bool sameNumberKind(Value a, Value b) {
  return IS_NUMBER(a) && IS_NUMBER(b) && a.as.number.kind == b.as.number.kind;
}

// Reports an integer result that doesn't fit its kind, e.g. "Integer
// overflow: 255 + 1 doesn't fit in u8, which holds 0 to 255."
static void integerOverflowError(NumberKind kind, const char *expression) {
  char min[NUMBER_STRING_MAX];
  char max[NUMBER_STRING_MAX];

  formatNumber(kind, (NumberPayload){.i64 = numberKindMin(kind)}, min,
               sizeof(min));
  formatNumber(kind, (NumberPayload){.u64 = numberKindMax(kind)}, max,
               sizeof(max));

  runtimeError(&vm,
               "Integer overflow: %s doesn't fit in %s, which holds %s to %s.",
               expression, numberKindInfo(kind)->name, min, max);
}

static const char *numberOpSymbol(NumberOp op) {
  switch (op) {
  case NUMBER_OP_ADD:
    return "+";
  case NUMBER_OP_SUBTRACT:
    return "-";
  case NUMBER_OP_MULTIPLY:
    return "*";
  case NUMBER_OP_DIVIDE:
    return "/";
  case NUMBER_OP_MODULO:
    return "%";
  }

  return "?";
}

static bool numberBinary(NumberOp op, const char *mismatchMessage) {
  Value b = peekStack(0);
  Value a = peekStack(1);

  if (!sameNumberKind(a, b)) {
    runtimeError(&vm, "%s", mismatchMessage);
    return false;
  }

  NumberKind kind = a.as.number.kind;
  bool isFloat = numberKindInfo(kind)->isFloat;

  if (op == NUMBER_OP_DIVIDE || (op == NUMBER_OP_MODULO && !isFloat))
    assertNonZeroNumber(&vm, op == NUMBER_OP_DIVIDE ? "/" : "%", b, 1);

  NumberPayload result;

  if (!numberArithmetic(kind, op, a.as.number.as, b.as.number.as, &result)) {
    char left[NUMBER_STRING_MAX];
    char right[NUMBER_STRING_MAX];
    char expression[2 * NUMBER_STRING_MAX + 8];

    formatNumber(kind, a.as.number.as, left, sizeof(left));
    formatNumber(kind, b.as.number.as, right, sizeof(right));
    snprintf(expression, sizeof(expression), "%s %s %s", left,
             numberOpSymbol(op), right);
    integerOverflowError(kind, expression);
    return false;
  }

  popFromStack();
  popFromStack();
  pushOnStack(numberValue(kind, result));

  return true;
}

// Replaces the number on top of the stack with its negation.
static bool numberNegate(void) {
  Value value = peekStack(0);

  if (!IS_NUMBER(value)) {
    runtimeError(&vm, "Operand must be a number.");
    return false;
  }

  NumberKind kind = value.as.number.kind;
  NumberPayload result;

  if (!numberNegateValue(kind, value.as.number.as, &result)) {
    char operand[NUMBER_STRING_MAX];
    char expression[NUMBER_STRING_MAX + 4];

    formatNumber(kind, value.as.number.as, operand, sizeof(operand));
    snprintf(expression, sizeof(expression), "-(%s)", operand);
    integerOverflowError(kind, expression);
    return false;
  }

  popFromStack();
  pushOnStack(numberValue(kind, result));

  return true;
}

// Replaces two numbers with -1, 0 or 1 for whether the first is less than,
// equal to or greater than the second. NaN sorts below every number, and level
// with NaN.
static bool numberThreeWayCompare(void) {
  Value b = peekStack(0);
  Value a = peekStack(1);

  if (!sameNumberKind(a, b)) {
    runtimeError(&vm, NUMBERS_OF_SAME_TYPE);
    return false;
  }

  NumberKind kind = a.as.number.kind;
  int64_t order = 0;

  bool aIsNan = numberKindInfo(kind)->isFloat && isnan(a.as.number.as.f64);
  bool bIsNan = numberKindInfo(kind)->isFloat && isnan(b.as.number.as.f64);

  if (aIsNan || bIsNan)
    order = (int64_t)bIsNan - (int64_t)aIsNan;
  else if (numberOpLessThan(kind, a.as.number.as, b.as.number.as))
    order = -1;
  else if (numberOpLessThan(kind, b.as.number.as, a.as.number.as))
    order = 1;

  popFromStack();
  popFromStack();
  pushOnStack(numberValue(NUMBER_KIND_I64, (NumberPayload){.i64 = order}));
  return true;
}

// Runs `<`, `>`, `<=` or `>=`. The greater forms swap the operands, so every
// comparison with NaN is false.
static bool numberCompare(bool greater, bool orEqual) {
  Value b = peekStack(0);
  Value a = peekStack(1);

  if (!sameNumberKind(a, b)) {
    runtimeError(&vm, NUMBERS_OF_SAME_TYPE);
    return false;
  }

  NumberKind kind = a.as.number.kind;
  NumberPayload left = greater ? b.as.number.as : a.as.number.as;
  NumberPayload right = greater ? a.as.number.as : b.as.number.as;
  bool result = orEqual ? numberOpLessOrEqual(kind, left, right)
                        : numberOpLessThan(kind, left, right);

  popFromStack();
  popFromStack();
  pushOnStack(BOOL_VAL(result));
  return true;
}

static bool castNumber(Value value, NumberKind target) {
  NumberKind source = value.as.number.kind;
  NumberPayload result;
  NumberCastResult status =
      numberCast(source, value.as.number.as, target, &result);

  if (status != NUMBER_CAST_OK) {
    char text[NUMBER_STRING_MAX];
    formatNumber(source, value.as.number.as, text, sizeof(text));

    if (numberKindInfo(target)->isFloat) {
      runtimeError(&vm, "can't convert %s %s to %s, out of range.",
                   numberKindInfo(source)->name, text,
                   numberKindInfo(target)->name);
    } else {
      char min[NUMBER_STRING_MAX];
      char max[NUMBER_STRING_MAX];

      formatNumber(target, (NumberPayload){.i64 = numberKindMin(target)}, min,
                   sizeof(min));
      formatNumber(target, (NumberPayload){.u64 = numberKindMax(target)}, max,
                   sizeof(max));

      runtimeError(&vm,
                   "can't convert %s %s to %s, expected an integer from %s "
                   "to %s.",
                   numberKindInfo(source)->name, text,
                   numberKindInfo(target)->name, min, max);
    }
    return false;
  }

  pushOnStack(numberValue(target, result));
  return true;
}

static InterpretResult run(void) {
  CallFrame *frame = &vm.frames[vm.frameCount - 1];
#define READ_BYTE() (*frame->ip++)
#define READ_CONSTANT()                                                        \
  (frame->closure->function->chunk.constants.values[READ_BYTE()])
#define READ_SHORT()                                                           \
  (frame->ip += 2, (uint16_t)((frame->ip[-2] << 8) | frame->ip[-1]))
#define READ_STRING() AS_STRING(READ_CONSTANT())
  TRACELN("vm.run()");

  for (;;) {
#ifdef DEBUG_TRACE_EXECUTION
    fprintf(stderr, "          ");
    for (Value *slot = vm.stack; slot < vm.stackTop; slot++) {
      fprintf(stderr, "[ ");
      printValueToErr(*slot);
      fprintf(stderr, " ]");
    }

    fprintf(stderr, "\n");

    disassembleInstruction(
        &frame->closure->function->chunk,
        (int)(frame->ip - frame->closure->function->chunk.code));
#endif

    uint8_t instruction;
    switch (instruction = READ_BYTE()) {
    case OP_CONSTANT: {
      // Reads then next byte operand as an index into the constant table
      // Looks up constant Value by index
      Value constant = READ_CONSTANT();
      pushOnStack(constant);
      break;
    }
    case OP_UNIT:
      pushOnStack(UNIT_VAL);
      break;
    case OP_TRUE:
      pushOnStack(BOOL_VAL(true));
      break;
    case OP_FALSE:
      pushOnStack(BOOL_VAL(false));
      break;
    case OP_ADD: {
      Value operand_b = peekStack(0);
      Value operand_a = peekStack(1);

      if (IS_STRING(operand_b) && IS_STRING(operand_a)) {
        concatenate();
      } else if (!numberBinary(
                     NUMBER_OP_ADD,
                     "Operands must be two numbers or two strings.")) {
        return INTERPRET_RUNTIME_ERROR;
      }
      break;
    }
    case OP_SUBTRACT:
      if (!numberBinary(NUMBER_OP_SUBTRACT, NUMBERS_OF_SAME_TYPE))
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_MULTIPLY:
      if (!numberBinary(NUMBER_OP_MULTIPLY, NUMBERS_OF_SAME_TYPE))
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_DIVIDE:
      if (!numberBinary(NUMBER_OP_DIVIDE, NUMBERS_OF_SAME_TYPE))
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_MODULO:
      if (!numberBinary(NUMBER_OP_MODULO, NUMBERS_OF_SAME_TYPE))
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_NOT: {
      Value result = BOOL_VAL(isFalsey(popFromStack()));
      pushOnStack(result);
      break;
    }
    case OP_NEGATE:
      if (!numberNegate())
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_CAST: {
      uint8_t target = READ_BYTE();
      Value value = popFromStack();

      if (target >= NUMBER_KIND_COUNT) {
        runtimeError(&vm, "Internal: unknown cast target %d.", target);
        return INTERPRET_RUNTIME_ERROR;
      }

      // A variant casts as its number
      if (IS_VARIANT(value) && IS_NUMBER(variantNumber(AS_VARIANT(value))))
        value = variantNumber(AS_VARIANT(value));

      if (!IS_NUMBER(value)) {
        runtimeError(&vm, "can't cast a value that is not a number.");
        return INTERPRET_RUNTIME_ERROR;
      }

      if (!castNumber(value, (NumberKind)target))
        return INTERPRET_RUNTIME_ERROR;
      break;
    }
    case OP_PRINT: {
      Value value = popFromStack();

      printValue(value);
      printf("\n");
      break;
    }
    case OP_RETURN: {
      Value result = popFromStack();
      closeUpvalues(frame->slots);

      vm.frameCount--;
      if (vm.frameCount == 0) {
        popFromStack();
        return INTERPRET_OK;
      }

      vm.stackTop = frame->slots;
      pushOnStack(result);
      frame = &vm.frames[vm.frameCount - 1];
      break;
    }
    case OP_EQUAL: {
      Value b = popFromStack();
      Value a = popFromStack();
      pushOnStack(BOOL_VAL(valuesEqual(a, b)));
      break;
    }
    case OP_GREATER:
      if (!numberCompare(/*greater=*/true, /*orEqual=*/false))
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_LESS:
      if (!numberCompare(/*greater=*/false, /*orEqual=*/false))
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_LESS_EQUAL:
      if (!numberCompare(/*greater=*/false, /*orEqual=*/true))
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_GREATER_EQUAL:
      if (!numberCompare(/*greater=*/true, /*orEqual=*/true))
        return INTERPRET_RUNTIME_ERROR;
      break;
    case OP_POP: {
      popFromStack();
      break;
    }
    case OP_GET_LOCAL: {
      uint8_t slot = READ_BYTE();
      Value value = frame->slots[slot];

      pushOnStack(value);
      break;
    }
    case OP_SET_LOCAL: {
      uint8_t slot = READ_BYTE();
      Value value = peekStack(0);

      frame->slots[slot] = value;
      break;
    }
    case OP_GET_GLOBAL: {
      ObjString *name = READ_STRING();
      Value value;

      if (!tableGet(&vm.globals, name, &value)) {
        runtimeError(&vm, "Undefined variable '%s'.", name->chars);
        return INTERPRET_RUNTIME_ERROR;
      }

      pushOnStack(value);
      break;
    }
    case OP_SET_GLOBAL: {
      ObjString *name = READ_STRING();
      Value value = peekStack(0);

      bool isNewKey = tableSet(vm.gc, &vm.globals, name, value);

      if (isNewKey) {
        tableDelete(&vm.globals, name);
        runtimeError(&vm, "Undefined variable %s", name->chars);
        return INTERPRET_RUNTIME_ERROR;
      }

      break;
    }
    case OP_DEFINE_GLOBAL: {
      ObjString *name = READ_STRING();
      Value value = peekStack(0);
      tableSet(vm.gc, &vm.globals, name, value);
      popFromStack();
      break;
    }
    case OP_JUMP_IF_FALSE: {
      uint16_t jumpOffset = READ_SHORT();
      if (isFalsey(peekStack(0)))
        frame->ip += jumpOffset;
      break;
    }
    case OP_JUMP: {
      uint16_t jumpOffset = READ_SHORT();
      frame->ip += jumpOffset;
      break;
    }
    case OP_LOOP: {
      uint16_t jumpOffset = READ_SHORT();
      frame->ip -= jumpOffset;
      break;
    }
    case OP_CALL: {
      int argCount = READ_BYTE();
      Value callee = peekStack(argCount);

      if (!callValue(callee, argCount)) {
        return INTERPRET_RUNTIME_ERROR;
      }

      frame = &vm.frames[vm.frameCount - 1];

      break;
    }
    case OP_CLOSURE: {
      ObjFunction *function = AS_FUNCTION(READ_CONSTANT());
      ObjClosure *closure = newClosure(vm.gc, function);

      // A lambda or nested function written inside a method keeps that
      // method's access. OP_METHOD overwrites this for the method itself.
      closure->owner = frame->closure->owner;

      pushOnStack(OBJ_VAL(closure));

      for (int i = 0; i < closure->upvalueCount; i++) {
        uint8_t isLocal = READ_BYTE();
        uint8_t index = READ_BYTE();
        if (isLocal) {
          closure->upvalues[i] = captureUpvalue(frame->slots + index);
        } else {
          closure->upvalues[i] = frame->closure->upvalues[index];
        }
      }

      break;
    }
    case OP_GET_UPVALUE: {
      uint8_t slot = READ_BYTE();
      pushOnStack(*frame->closure->upvalues[slot]->location);
      break;
    }
    case OP_SET_UPVALUE: {
      uint8_t slot = READ_BYTE();
      *frame->closure->upvalues[slot]->location = peekStack(0);
      break;
    }
    case OP_CLOSE_UPVALUE:
      closeUpvalues(vm.stackTop - 1);
      popFromStack();
      break;
    case OP_STRUCT:
      pushOnStack(OBJ_VAL(newStruct(vm.gc, READ_STRING())));
      break;
    case OP_ENUM:
      pushOnStack(OBJ_VAL(newEnum(vm.gc, READ_STRING())));
      break;
    case OP_STRUCT_INIT: {
      int fieldCount = READ_BYTE();
      // [ Point ][ y ][ 20.000000 ][ x ][ 10.000000 ]
      //          ^ pairs
      // ^ pairs - 1
      Value *pairs = vm.stackTop - 2 * fieldCount;
      Value structValue = pairs[-1];

      if (!IS_STRUCT(structValue)) {
        runtimeError(&vm, "Only structs can be initialized with '{}'.");
        return INTERPRET_RUNTIME_ERROR;
      }

      ObjStruct *struct_ = AS_STRUCT(structValue);

      bool provided[256];
      for (int i = 0; i < struct_->fieldCount; i++) {
        provided[i] = false;
      }

      ObjInstance *instance = newInstance(vm.gc, struct_);

      // Handle any `field: value,` passed
      //
      // i=0:  pairs[2*0]   = pairs[0] = 'y'      pairs[2*0+1] = pairs[1] = 10
      // i=1:  pairs[2*1]   = pairs[2] = 'x'      pairs[2*1+1] = pairs[3] = 30
      // i=2:  pairs[2*2]   = pairs[0] = 'a'      pairs[2*2+1] = pairs[5] = 50
      // i=3:  pairs[2*3]   = pairs[2] = 'b'      pairs[2*3+1] = pairs[7] = 70
      for (int i = 0; i < fieldCount; i++) {

        ObjString *field = AS_STRING(pairs[2 * i]);

        int slot;

        if (!structFieldSlot(struct_, field, &slot)) {
          runtimeError(&vm, "Undefined field '%s'.", field->chars);
          return INTERPRET_RUNTIME_ERROR;
        }

        if (!canAccess((Obj *)struct_, struct_->fieldPublic[slot])) {
          runtimeError(&vm, "Field '%s' is private to '%s'.", field->chars,
                       struct_->name->chars);
          return INTERPRET_RUNTIME_ERROR;
        }

        provided[slot] = true;
        instance->fields[slot] = pairs[2 * i + 1];
      }

      // Validate all fields without default values were passed
      for (int i = 0; i < struct_->fieldCount; i++) {
        if (provided[i])
          continue;

        ObjString *missing = structFieldName(struct_, i);

        runtimeError(&vm, "Missing required field '%s'.",
                     missing == NULL ? "?" : missing->chars);
        return INTERPRET_RUNTIME_ERROR;
      }

      // Swap the struct for the instance on the stack
      vm.stackTop = pairs - 1;
      pushOnStack(OBJ_VAL(instance));

      break;
    }
    case OP_GET_PROPERTY: {
      if (IS_STRUCT(peekStack(0)) || IS_ENUM(peekStack(0))) {
        Obj *declaration = AS_OBJ(peekStack(0));
        ObjString *name = READ_STRING();

        Value method;

        if (!tableGet(declarationMethods(declaration), name, &method)) {
          runtimeError(&vm, "Undefined property '%s'.", name->chars);
          return INTERPRET_RUNTIME_ERROR;
        }

        if (!AS_CLOSURE(method)->function->isStatic) {
          runtimeError(&vm,
                       "'%s' is an instance method and needs an instance of "
                       "'%s' to be called on.",
                       name->chars, declarationName(declaration)->chars);
          return INTERPRET_RUNTIME_ERROR;
        }

        if (!canAccess(declaration, AS_CLOSURE(method)->function->isPublic)) {
          runtimeError(&vm, "Method '%s' is private to '%s'.", name->chars,
                       declarationName(declaration)->chars);
          return INTERPRET_RUNTIME_ERROR;
        }

        popFromStack(); // struct or enum
        pushOnStack(method);
        break;
      }

      if (IS_NUMBER(peekStack(0))) {
        if (!bindNumberMethod(READ_STRING()))
          return INTERPRET_RUNTIME_ERROR;

        break;
      }

      if (IS_VARIANT(peekStack(0))) {
        Obj *enum_ = (Obj *)AS_VARIANT(peekStack(0))->enum_;
        ObjString *name = READ_STRING();
        BindResult bound = bindMethod(enum_, name);

        if (bound == BIND_NOT_FOUND)
          runtimeError(&vm, "Undefined property '%s'.", name->chars);

        if (bound != BIND_OK)
          return INTERPRET_RUNTIME_ERROR;

        break;
      }

      if (!IS_INSTANCE(peekStack(0))) {
        runtimeError(&vm, "Only instances have properties.");
        return INTERPRET_RUNTIME_ERROR;
      }

      ObjInstance *instance = AS_INSTANCE(peekStack(0));
      ObjString *name = READ_STRING();

      int slot;

      if (structFieldSlot(instance->struct_, name, &slot)) {
        Value shadowed;

        if (!canAccess((Obj *)instance->struct_,
                       instance->struct_->fieldPublic[slot]) &&
            !tableGet(&instance->struct_->methods, name, &shadowed)) {
          runtimeError(&vm, "Field '%s' is private to '%s'.", name->chars,
                       instance->struct_->name->chars);
          return INTERPRET_RUNTIME_ERROR;
        }

        if (canAccess((Obj *)instance->struct_,
                      instance->struct_->fieldPublic[slot])) {
          Value value = instance->fields[slot];

          popFromStack(); // instance
          pushOnStack(value);
          break;
        }
      }

      switch (bindMethod((Obj *)instance->struct_, name)) {
      case BIND_OK:
        break;
      case BIND_ERROR:
        return INTERPRET_RUNTIME_ERROR;
      case BIND_NOT_FOUND:
        runtimeError(&vm, "Undefined property '%s'.", name->chars);
        return INTERPRET_RUNTIME_ERROR;
      }

      break;
    }
    case OP_SET_PROPERTY: {
      if (!IS_INSTANCE(peekStack(1))) {
        runtimeError(&vm, "Only instances have fields.");
        return INTERPRET_RUNTIME_ERROR;
      }

      ObjInstance *instance = AS_INSTANCE(peekStack(1));
      ObjString *name = READ_STRING();

      int slot;

      if (!structFieldSlot(instance->struct_, name, &slot)) {
        runtimeError(&vm, "Undefined field '%s'.", name->chars);
        return INTERPRET_RUNTIME_ERROR;
      }

      if (!canAccess((Obj *)instance->struct_,
                     instance->struct_->fieldPublic[slot])) {
        runtimeError(&vm, "Field '%s' is private to '%s'.", name->chars,
                     instance->struct_->name->chars);
        return INTERPRET_RUNTIME_ERROR;
      }

      if (!instance->struct_->fieldMutable[slot]) {
        runtimeError(&vm, "Field '%s' is immutable", name->chars);
        return INTERPRET_RUNTIME_ERROR;
      }

      instance->fields[slot] = peekStack(0);

      Value value = popFromStack(); // value
      popFromStack();               // instance
      pushOnStack(value);
      break;
    }
    case OP_FIELD: {
      ObjString *field_name = READ_STRING();
      bool isPublic = READ_BYTE() != 0;
      bool isMutable = READ_BYTE() != 0;

      Value value = peekStack(0);

      if (!IS_STRUCT(value)) {
        runtimeError(&vm, "Field declaration outside struct.");
        return INTERPRET_RUNTIME_ERROR;
      }

      ObjStruct *struct_ = AS_STRUCT(value);

      Value existing;

      if (tableGet(&struct_->fields, field_name, &existing)) {
        runtimeError(&vm, "Duplicate field '%s'.", field_name->chars);
        return INTERPRET_RUNTIME_ERROR;
      }

      if (struct_->fieldCount >= 256) {
        runtimeError(&vm, "A struct can't have more than 256 fields.");
        return INTERPRET_RUNTIME_ERROR;
      }

      tableSet(vm.gc, &struct_->fields, field_name,
               NUMBER_F64_VAL(struct_->fieldCount));

      struct_->fieldPublic[struct_->fieldCount] = isPublic;
      struct_->fieldMutable[struct_->fieldCount] = isMutable;

      struct_->fieldCount++;

      break;
    }
    case OP_VARIANT: {
      ObjString *name = READ_STRING();
      int valueCount = READ_BYTE();

      if (!IS_ENUM(peekStack(0))) {
        runtimeError(&vm, "Variant declaration outside enum.");
        return INTERPRET_RUNTIME_ERROR;
      }

      enumAddVariant(vm.gc, AS_ENUM(peekStack(0)), name, valueCount);
      break;
    }
    case OP_GET_VARIANT: {
      int index = READ_SHORT();
      frame->ip++; // the name, which is only for listings

      if (!IS_ENUM(peekStack(0)) ||
          index >= AS_ENUM(peekStack(0))->variantCount ||
          AS_ENUM(peekStack(0))->variants[index].shared == NULL) {
        runtimeError(&vm, "Undefined variant.");
        return INTERPRET_RUNTIME_ERROR;
      }

      Value variant = OBJ_VAL(AS_ENUM(peekStack(0))->variants[index].shared);
      popFromStack(); // enum
      pushOnStack(variant);
      break;
    }
    case OP_NEW_VARIANT: {
      int index = READ_SHORT();
      frame->ip++; // the name, which is only for listings
      int count = READ_BYTE();

      if (!IS_ENUM(peekStack(count)) ||
          index >= AS_ENUM(peekStack(count))->variantCount ||
          AS_ENUM(peekStack(count))->variants[index].valueCount != count) {
        runtimeError(&vm, "Undefined variant.");
        return INTERPRET_RUNTIME_ERROR;
      }

      // The enum and values stay on the stack until the variant holds them
      ObjVariant *variant =
          newVariant(vm.gc, AS_ENUM(peekStack(count)), index, count);

      for (int i = 0; i < count; i++)
        variant->values[i] = peekStack(count - 1 - i);

      popNFromStack(count + 1);
      pushOnStack(OBJ_VAL(variant));
      break;
    }
    case OP_VARIANT_NUMBER: {
      int index = READ_SHORT();
      frame->ip++; // the name, which is only for listings

      if (!IS_ENUM(peekStack(1)) || !IS_NUMBER(peekStack(0)) ||
          index >= AS_ENUM(peekStack(1))->variantCount) {
        runtimeError(&vm, "Undefined variant.");
        return INTERPRET_RUNTIME_ERROR;
      }

      AS_ENUM(peekStack(1))->variants[index].number = popFromStack();
      break;
    }
    case OP_METHOD: {
      // Reads next byte operand as an index in to the constants table
      // Read constant value as a string
      ObjString *method_name = READ_STRING();

      if (!defineMethod(method_name, NULL)) {
        return INTERPRET_RUNTIME_ERROR;
      }

      break;
    }
    case OP_TRAIT_METHOD: {
      ObjString *method_name = READ_STRING();
      ObjString *qualified_name = READ_STRING();

      if (!defineMethod(method_name, qualified_name)) {
        return INTERPRET_RUNTIME_ERROR;
      }

      break;
    }
    case OP_BIND_METHOD: {
      bindArgumentMethod();
      break;
    }
    case OP_INVOKE: {
      ObjString *method = READ_STRING();
      int argCount = READ_BYTE();
      if (!invoke(method, argCount)) {
        return INTERPRET_RUNTIME_ERROR;
      }
      frame = &vm.frames[vm.frameCount - 1];
      break;
    }
    case OP_LIST: {
      int count = READ_BYTE();

      ObjList *list = newList(vm.gc);

      pushOnStack(OBJ_VAL(list));

      for (int i = count - 1; i >= 0; i--) {
        // Stack layout right now: [..., elem_{count-1}, ..., elem_0, array]
        // so the i-th element (counting from the end) sits one slot further
        // from the top than it did before `array` was pushed.
        writeValueToListObj(vm.gc, list, peekStack(i + 1));
      }

      Value arrayValue = popFromStack();
      popNFromStack(count);

      pushOnStack(arrayValue);

      break;
    }
    case OP_ARRAY: {
      int count = READ_BYTE();

      ObjArray *array = newArray(vm.gc, count);

      for (int i = 0; i < count; i++) {
        array->values[i] =
            peekStack((count - 1 /* account for off by one */) - i);
      }

      popNFromStack(count);
      pushOnStack(OBJ_VAL(array));

      break;
    }
    case OP_TUPLE: {
      int count = READ_BYTE();

      ObjTuple *tuple = newTuple(vm.gc, count);

      for (int i = 0; i < count; i++) {
        tuple->items[i] = peekStack(count - 1 - i);
      }

      popNFromStack(count);
      pushOnStack(OBJ_VAL(tuple));

      break;
    }
    case OP_GET_TUPLE_ITEM: {
      int position = READ_BYTE();
      Value target = popFromStack();

      if (!IS_TUPLE(target) || position >= AS_TUPLE(target)->count) {
        runtimeError(&vm, "Value has no tuple position %d.", position);
        return INTERPRET_RUNTIME_ERROR;
      }

      pushOnStack(AS_TUPLE(target)->items[position]);
      break;
    }
    case OP_ASSERT_LENGTH:
    case OP_ASSERT_MIN_LENGTH: {
      bool atLeast = instruction == OP_ASSERT_MIN_LENGTH;
      int expected = READ_BYTE();
      Value target = popFromStack();

      if (!IS_LIST(target) && !IS_ARRAY(target)) {
        runtimeError(&vm, "Can only destructure a list or an array.");
        return INTERPRET_RUNTIME_ERROR;
      }

      int count =
          IS_LIST(target) ? AS_LIST(target)->count : AS_ARRAY(target)->count;

      if (atLeast ? count < expected : count != expected) {
        runtimeError(&vm, "Expected %s with %s%d %s, got %s with %d %s.",
                     IS_LIST(target) ? "a list" : "an array",
                     atLeast ? "at least " : "", expected,
                     expected == 1 ? "item" : "items",
                     IS_LIST(target) ? "a list" : "an array", count,
                     count == 1 ? "item" : "items");
        return INTERPRET_RUNTIME_ERROR;
      }

      break;
    }
    case OP_TEST_LENGTH:
    case OP_TEST_MIN_LENGTH: {
      bool atLeast = instruction == OP_TEST_MIN_LENGTH;
      int expected = READ_BYTE();
      Value target = popFromStack();

      if (!IS_LIST(target) && !IS_ARRAY(target)) {
        runtimeError(&vm, "Can only destructure a list or an array.");
        return INTERPRET_RUNTIME_ERROR;
      }

      int count =
          IS_LIST(target) ? AS_LIST(target)->count : AS_ARRAY(target)->count;

      pushOnStack(BOOL_VAL(atLeast ? count >= expected : count == expected));
      break;
    }
    case OP_TEST_VARIANT: {
      int index = READ_SHORT();
      frame->ip++; // the name, which is only for listings
      Value target = popFromStack();

      if (!isObjType(target, OBJ_VARIANT)) {
        runtimeError(&vm, "Can only match a variant.");
        return INTERPRET_RUNTIME_ERROR;
      }

      pushOnStack(BOOL_VAL(AS_VARIANT(target)->index == index));
      break;
    }
    case OP_GET_VARIANT_VALUE: {
      int position = READ_BYTE();
      Value target = popFromStack();

      if (!isObjType(target, OBJ_VARIANT) ||
          position >= AS_VARIANT(target)->valueCount) {
        runtimeError(&vm, "The variant doesn't hold that value.");
        return INTERPRET_RUNTIME_ERROR;
      }

      pushOnStack(AS_VARIANT(target)->values[position]);
      break;
    }
    case OP_NO_MATCH:
      runtimeError(&vm, "No arm of the match fits the value.");
      return INTERPRET_RUNTIME_ERROR;
    case OP_GET_FIXED_INDEX: {
      int index = READ_BYTE();
      Value target = popFromStack();

      if (!IS_LIST(target) && !IS_ARRAY(target)) {
        runtimeError(&vm, "Can only destructure a list or an array.");
        return INTERPRET_RUNTIME_ERROR;
      }

      int count =
          IS_LIST(target) ? AS_LIST(target)->count : AS_ARRAY(target)->count;
      Value *values =
          IS_LIST(target) ? AS_LIST(target)->values : AS_ARRAY(target)->values;

      if (index >= count) {
        runtimeError(&vm, "Array index out of bounds.");
        return INTERPRET_RUNTIME_ERROR;
      }

      pushOnStack(values[index]);
      break;
    }
    case OP_GET_INDEX: {
      Value index = popFromStack();
      Value target = popFromStack();

      if (!IS_LIST(target) && !IS_ARRAY(target)) {
        runtimeError(&vm, "Can only index arrays.");
        return INTERPRET_RUNTIME_ERROR;
      }

      if (!IS_NUMBER(index)) {
        runtimeError(&vm, "Array index must be number.");
        return INTERPRET_RUNTIME_ERROR;
      }

      int count =
          IS_LIST(target) ? AS_LIST(target)->count : AS_ARRAY(target)->count;
      Value *values =
          IS_LIST(target) ? AS_LIST(target)->values : AS_ARRAY(target)->values;

      int i;
      const char *indexError = arrayPosition(index, count, &i);
      if (indexError != NULL) {
        runtimeError(&vm, "%s", indexError);
        return INTERPRET_RUNTIME_ERROR;
      }

      pushOnStack(values[i]);

      break;
    }
    case OP_SET_INDEX: {
      Value value = popFromStack();
      Value index = popFromStack();
      Value target = popFromStack();

      if (!IS_LIST(target) && !IS_ARRAY(target)) {
        runtimeError(&vm, "Can only index arrays.");
        return INTERPRET_RUNTIME_ERROR;
      }

      if (!IS_NUMBER(index)) {
        runtimeError(&vm, "Array index must be number.");
        return INTERPRET_RUNTIME_ERROR;
      }

      int count =
          IS_LIST(target) ? AS_LIST(target)->count : AS_ARRAY(target)->count;
      Value *values =
          IS_LIST(target) ? AS_LIST(target)->values : AS_ARRAY(target)->values;

      int i;
      const char *indexError = arrayPosition(index, count, &i);
      if (indexError != NULL) {
        runtimeError(&vm, "%s", indexError);
        return INTERPRET_RUNTIME_ERROR;
      }

      values[i] = value;

      pushOnStack(value);

      break;
    }
    case OP_CLOSE_BLOCK_EXPR: {
      int locals = READ_BYTE();

      Value result = popFromStack();

      closeUpvalues(vm.stackTop - locals);

      vm.stackTop -= locals;

      pushOnStack(result);

      break;
    }
    }
  }
#undef READ_BYTE
#undef READ_SHORT
#undef READ_CONSTANT
#undef READ_STRING
}
