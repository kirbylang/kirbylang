#include <stdio.h>
#include <stdlib.h>

#include "chunk.h"
#include "common.h"
#include "gc.h"
#include "loader.h"
#include "object.h"
#include "value.h"
#include "vm.h"

#ifdef DEBUG_PRINT_CODE
#include "debug.h"
#endif

static void allocateFunctions(GC *gc, const CompiledUnit *compiledUnit,
                              ObjFunction **byIndex, int functionCount,
                              bool keepToolingData);
static void copySourcePositions(GC *gc, const CompiledUnit *compiledUnit,
                                const CompiledFn *compiledFn,
                                ObjFunction *fnObj);
static void copyVariableNames(GC *gc, const CompiledUnit *compiledUnit,
                              const CompiledFn *compiledFn, ObjFunction *fnObj);
static void writeByteCodeOpToChunk(GC *gc, const CompiledFn *compiledFn,
                                   Chunk *chunk, int byteCodeIndex);
static void resolveConstsInFunctionsToValues(GC *gc,
                                             const CompiledUnit *compiledUnit,
                                             ObjFunction **byIndex, int n);
static Value resolveConstToValue(GC *gc, const CompiledUnit *compiledUnit,
                                 const CompiledConst *compiledConst,
                                 ObjFunction **byIndex);
static void cleanupFromAllocatingFunctions(int n);

/**
 * Load a CompiledUnit as a ObjFunction
 */
ObjFunction *loadUnit(VM *vm, const CompiledUnit *compiledUnit,
                      bool disassembleCode) {
  int functionCount = compiledUnit->functionCount;

  // Track the ObjFunctions by index so CONST_FUNCTION references resolve, and
  // keep them reachable during loading by parking them on the value stack (the
  // GC can run while we allocate later functions and their constants).
  ObjFunction **byIndex =
      (ObjFunction **)malloc(sizeof(ObjFunction *) * (size_t)functionCount);

  if (byIndex == NULL) {
    fprintf(stderr, "malloc failed in loadUnit");
    exit(EXIT_CODE_OS_ERR);
  }

  allocateFunctions(vm->gc, compiledUnit, byIndex, functionCount,
                    vm->keepToolingData);
  resolveConstsInFunctionsToValues(vm->gc, compiledUnit, byIndex,
                                   functionCount);

#ifdef DEBUG_PRINT_CODE
  if (disassembleCode) {
    for (int i = 0; i < functionCount; i++) {
      ObjFunction *fn = byIndex[i];
      disassembleChunk(&fn->chunk,
                       fn->name != NULL ? fn->name->chars : "<script>");
    }
  }
#else
  (void)disassembleCode;
#endif

  cleanupFromAllocatingFunctions(functionCount);

  ObjFunction *script = byIndex[0];
  free(byIndex);
  return script;
}

/**
 * Map every compiled unit's compiled function in to function objects
 * Allocate every function and copy its bytecode/lines verbatim.
 */
static void allocateFunctions(GC *gc, const CompiledUnit *compiledUnit,
                              ObjFunction **byIndex, int functionCount,
                              bool keepToolingData) {
  for (int i = 0; i < functionCount; i++) {
    const CompiledFn *compiledFn = &compiledUnit->functions[i];
    ObjFunction *fnObj = newFunction(gc);
    pushOnStack(OBJ_VAL(fnObj));

    fnObj->arity = compiledFn->arity;
    fnObj->upvalueCount = compiledFn->upvalueCount;
    fnObj->isStatic = compiledFn->isStatic;
    fnObj->isPublic = compiledFn->isPublic;

    if (compiledFn->nameLength >= 0) {
      fnObj->name =
          copyString(gc, compiledUnit->strings.arena + compiledFn->nameOffset,
                     compiledFn->nameLength);
    } else {
      fnObj->name = NULL;
    }

    for (int j = 0; j < compiledFn->codeCount; j++) {
      writeByteCodeOpToChunk(gc, compiledFn, &fnObj->chunk, j);
    }

    copySourcePositions(gc, compiledUnit, compiledFn, fnObj);

    if (keepToolingData)
      copyVariableNames(gc, compiledUnit, compiledFn, fnObj);

    byIndex[i] = fnObj;
  }
}

static ObjString *toolingString(GC *gc, const CompiledUnit *compiledUnit,
                                int offset, int length) {
  return copyString(gc, compiledUnit->toolingStrings.arena + offset, length);
}

// Copies what errors report. `fnObj` must be reachable by the collector.
static void copySourcePositions(GC *gc, const CompiledUnit *compiledUnit,
                                const CompiledFn *compiledFn,
                                ObjFunction *fnObj) {
  if (compiledUnit->sourceCount > 0) {
    const CompiledSource *source = &compiledUnit->sources[0];
    fnObj->sourcePath =
        toolingString(gc, compiledUnit, source->offset, source->length);
  }

  for (int i = 0; i < compiledFn->spans.count; i++) {
    const SpanEntry *entry = &compiledFn->spans.entries[i];
    spanTableAdd(&fnObj->chunk.spans, entry->pc, entry->span);
  }
}

// Copies what only tools read. `fnObj` must be reachable by the collector.
static void copyVariableNames(GC *gc, const CompiledUnit *compiledUnit,
                              const CompiledFn *compiledFn,
                              ObjFunction *fnObj) {
  // The counts cover only the entries the collector can already mark
  if (compiledFn->localCount > 0) {
    fnObj->locals = ALLOCATE(gc, LocalVariable, compiledFn->localCount);

    for (int i = 0; i < compiledFn->localCount; i++)
      fnObj->locals[i].name = NULL;

    fnObj->localCount = compiledFn->localCount;

    for (int i = 0; i < compiledFn->localCount; i++) {
      const CompiledLocal *local = &compiledFn->locals[i];
      fnObj->locals[i].slot = local->slot;
      fnObj->locals[i].startPc = local->startPc;
      fnObj->locals[i].endPc = local->endPc;
      fnObj->locals[i].name =
          toolingString(gc, compiledUnit, local->nameOffset, local->nameLength);
    }
  }

  if (compiledFn->upvalueCount > 0 &&
      compiledFn->upvalueDescCount == compiledFn->upvalueCount) {
    ObjString **names = ALLOCATE(gc, ObjString *, compiledFn->upvalueCount);

    for (int i = 0; i < compiledFn->upvalueCount; i++)
      names[i] = NULL;

    fnObj->upvalueNames = names;

    for (int i = 0; i < compiledFn->upvalueCount; i++) {
      const CompiledUpvalue *upvalue = &compiledFn->upvalues[i];
      names[i] = toolingString(gc, compiledUnit, upvalue->nameOffset,
                               upvalue->nameLength);
    }
  }
}

static void writeByteCodeOpToChunk(GC *gc, const CompiledFn *compiledFn,
                                   Chunk *chunk, int byteCodeIndex) {
  uint8_t byte = compiledFn->code[byteCodeIndex];
  int line = spanTableFind(&compiledFn->spans, byteCodeIndex).startLine;

  writeChunk(gc, chunk, byte, line);
}

/**
 * Clean up all the ObjFunction objects pushed on the stack allocating functions
 */
static void cleanupFromAllocatingFunctions(int n) {
  for (int i = 0; i < n; i++) {
    popFromStack();
  }
}

/**
 * Resolve each function's constant pool into real Values.
 *
 * Done after all functions exist so CONST_FUNCTION indices resolve to real
 * pointers.
 *
 * Constants inserted in to ObjFunction's chunk constants.
 */
static void resolveConstsInFunctionsToValues(GC *gc,
                                             const CompiledUnit *compiledUnit,
                                             ObjFunction **byIndex,
                                             int functionCount) {
  for (int i = 0; i < functionCount; i++) {
    const CompiledFn *cfn = &compiledUnit->functions[i];
    ObjFunction *fn = byIndex[i];

    for (int j = 0; j < cfn->constantCount; j++) {
      Value resolvedValue =
          resolveConstToValue(gc, compiledUnit, &cfn->constants[j], byIndex);
      pushOnStack(resolvedValue);
      writeValueArray(gc, &fn->chunk.constants, resolvedValue);
      popFromStack();
    }
  }
}

/**
 * Resolve a CompiledConst into a runtime Value.
 *
 * Strings are interned into the GC's string table here (the compiler never
 * interns). Nested-function references (CONST_FUNCTION) resolve to the
 * ObjFunction the loader has already built for that index.
 */
static Value resolveConstToValue(GC *gc, const CompiledUnit *compiledUnit,
                                 const CompiledConst *compiledConst,
                                 ObjFunction **byIndex) {
  switch (compiledConst->kind) {
  case CONST_NUMBER:
    return numberValue(compiledConst->as.number.kind,
                       compiledConst->as.number.as);
  case CONST_BOOL:
    return BOOL_VAL(compiledConst->as.boolean);
  case CONST_STRING: {
    char *chars = compiledUnit->strings.arena + compiledConst->as.string.offset;
    int length = compiledConst->as.string.length;
    ObjString *strObj = copyString(gc, chars, length);
    return OBJ_VAL(strObj);
  }
  case CONST_FUNCTION:
    return OBJ_VAL(byIndex[compiledConst->as.functionIndex]);
  }

  return UNIT_VAL; // unreachable
}
