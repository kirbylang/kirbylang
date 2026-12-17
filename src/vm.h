#ifndef kirby_vm_h
#define kirby_vm_h

#include "chunk.h"
#include "compiled_unit.h"
#include "gc.h"
#include "hashtable.h"
#include "object.h"
#include "value.h"

#define FRAMES_MAX 64
#define STACK_MAX (FRAMES_MAX * UINT8_COUNT)

typedef struct {
  ObjClosure *closure;
  uint8_t *ip;
  Value *slots;
} CallFrame;

/**
 * An enum that the standard library declares and natives build values of. See
 * `stdlibEnum()`.
 */
typedef enum {
  STDLIB_ENUM_OPTION,
  STDLIB_ENUM_RESULT,
  STDLIB_ENUM_COUNT,
} StdlibEnumId;

/**
 * Bytecode Virtual Machine
 */
struct VM {
  // A copy of `argc` passed to `main`
  int argc;

  // A copy of `argv` passed to `main`
  char **argv;

  CallFrame frames[FRAMES_MAX];
  int frameCount;

  Chunk *chunk;
  uint8_t *ip;

  Value stack[STACK_MAX];
  Value *stackTop;

  Table globals;

  // The standard library enums that natives build values of, found on first
  // use. A slot is NULL until then. The collector treats them as roots.
  ObjEnum *stdlibEnums[STDLIB_ENUM_COUNT];

  ObjUpvalue *openUpvalues;

  GC *gc; // heap context (borrowed)

  // Set before loading to keep what tools such as a debugger read: file names,
  // variable names and columns. Off by default.
  bool keepToolingData;
};

extern VM vm;

typedef enum {
  INTERPRET_OK,
  INTERPRET_COMPILE_ERROR,
  INTERPRET_RUNTIME_ERROR
} InterpretResult;

/**
 * Initialize the VM.
 *
 * Initializes:
 *
 * - Stack
 * - Garbage Collector
 * - Globals Table
 * - Internerned String Table
 * - Intern Struct Initializer String
 * - Define Native Functions
 */
void initVM(int argc, char *argv[]);

/**
 * Shutdown the VM.
 *
 * - Free globals
 * - Free interned strings
 * - Free all objects
 */
void freeVM(void);

/**
 * Interpret a compiled function's bytecode
 *
 * @return One of INTERPRET_OK, INTERPRET_COMPILE_ERROR, INTERPRET_RUNTIME_ERROR
 */
InterpretResult interpretFunction(ObjFunction *function);

/**
 * Load and run a compiled unit.
 *
 * Takes ownership of `unit`: it is materialized into live ObjFunctions via
 * loadUnit(), then freed. The caller is responsible for producing `unit` via
 * parse()+compile() first -- interpret() no longer does that itself, so the
 * VM has no dependency on the compiler.
 */
InterpretResult interpret(CompiledUnit *unit, bool disassembleCode);

/**
 * Call the global function `main` with no arguments and run it.
 *
 * @return INTERPRET_RUNTIME_ERROR if there is no `main`.
 */
InterpretResult interpretMain(void);

void runtimeError(VM *vm, const char *format, ...)
    __attribute__((format(printf, 2, 3)));

// Push a value on to the VM's stack
void pushOnStack(Value value);

// Pop a value from the VM's stack and returns it
// @return The popped value
Value popFromStack(void);

// Pop n values from the VM's stack
void popNFromStack(int count);

#endif
