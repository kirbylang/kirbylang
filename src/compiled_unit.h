#ifndef kirby_compiled_unit_h
#define kirby_compiled_unit_h

#include "common.h"
#include "number_kind.h"
#include "span_table.h"
#include "stringset.h"

typedef enum {
  CONST_NUMBER,
  CONST_BOOL,
  CONST_STRING,   // a slice into CompiledUnit.strings
  CONST_FUNCTION, // an index into CompiledUnit.functions
} CompiledConstKind;

typedef struct {
  CompiledConstKind kind;
  union {
    struct {
      NumberKind kind;
      NumberPayload as;
    } number;

    bool boolean;
    struct {
      int offset;
      int length;
    } string;
    int functionIndex;
  } as;
} CompiledConst;

/**
 * An upvalue captured in a compiled function
 */
typedef struct {
  bool isLocal;
  uint8_t index;
  int nameOffset; // Offset in to the unit's tooling strings
  int nameLength;
} CompiledUpvalue;

/**
 * A named local variable of a compiled function. Tooling data only.
 */
typedef struct {
  int nameOffset; // Offset in to the unit's tooling strings
  int nameLength;
  uint8_t slot; // The operand OP_GET_LOCAL uses for this variable
  int startPc;  // First bytecode position where the variable has a value
  int endPc;    // First bytecode position after the variable is gone
} CompiledLocal;

/**
 * A compiled function.
 *
 * This is translated to an ObjFunction at runtime in the VM.
 */
typedef struct {
  int arity;
  int upvalueCount;

  // Function Bytecode

  uint8_t *code; // Bytecode opcodes
  int codeCount;
  int codeCapacity;
  SpanTable spans; // Where each bytecode op came from

  // Function Constants

  CompiledConst *constants;
  int constantCount;
  int constantCapacity;

  // Function Upvalues

  CompiledUpvalue *upvalues;
  int upvalueDescCount;
  int upvalueDescCapacity;

  // Function Local Variables (tooling data)

  CompiledLocal *locals;
  int localCount;
  int localCapacity;

  // Function Name

  int nameOffset; // Offset in to the compiled unit's string blob
  int nameLength; // Negative length is a lambda

  // Function Modifiers

  bool isStatic;
  bool isPublic;
} CompiledFn;

/**
 * The name of a source that a unit was compiled from: a file path, or a name
 * such as `<repl>`.
 */
typedef struct {
  int offset; // Offset in to the unit's tooling strings
  int length;
} CompiledSource;

/**
 * A compiled program. A *.krb file.
 */
typedef struct {
  // Interned Strings

  StringSet strings;

  // Functions

  CompiledFn *functions; // functions[0] is always the implict top-level script
                         // function of the file.
  int functionCount;
  int functionCapacity;

  // Names only tools read. Kept apart from `strings`, so the byte form of a
  // unit doesn't carry them.

  StringSet toolingStrings;

  // Source names. Only a unit loaded from bytes has one, at position 0, which
  // is the fileId its spans carry. A unit made by compileSource has none, and
  // its spans carry ids from the caller's SourceFileSet. Tooling data only.

  CompiledSource *sources;
  int sourceCount;
  int sourceCapacity;
} CompiledUnit;

/**
 * Free a CompiledUnit and everything it owns. Plain free -- the artifact is not
 * GC-managed.
 */
void freeCompiledUnit(CompiledUnit *compiledUnit);

// Builder API used by the compiler to emit a CompiledUnit. None of this touches
// the GC; it is all plain malloc-backed growth.

/**
 * Initialize a compiled unit
 */
void cuInit(CompiledUnit *compiledUnit);

/**
 * Append `length` bytes to the unit's string blob and return the offset at
 * which they start. The blob is not NUL-terminated between entries; each entry
 * is addressed by (offset, length).
 */
int cuInternString(CompiledUnit *compiledUnit, const char *chars, int length);

// Append to the unit's tooling strings and return the offset
int cuInternToolingString(CompiledUnit *compiledUnit, const char *chars,
                          int length);

// Add a source name and return its position in the unit's list
int cuAddSource(CompiledUnit *compiledUnit, const char *name);

/**
 * Reserve a new CompiledFn slot and return its index. Returns the index; the
 * caller fills the slot in via cuFn(unit, index).
 */
int cuAddFunction(CompiledUnit *compiledUnit);

/**
 * Get a CompiledFn point at a given index in the CompiledUnit
 */
CompiledFn *cuGetFnByIndex(CompiledUnit *compiledUnit, int index);

/**
 * Write a single byte to the compiled function
 */
void cuWriteByte(CompiledFn *compiledFn, uint8_t byte, Span span);

int cuAddConstant(CompiledFn *compiledFn, CompiledConst compiledConst);

int cuAddUpvalue(CompiledFn *compiledFn, CompiledUpvalue upvalue);

int cuAddLocal(CompiledFn *compiledFn, CompiledLocal local);

// Units that run in order
typedef struct {
  CompiledUnit **items;
  int count;
} CompiledUnits;

// Frees the units and the list. A NULL item is skipped.
void compiledUnitsFree(CompiledUnits *units);

#endif
