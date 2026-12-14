#ifndef kirby_native_h
#define kirby_native_h

#include "hashtable.h"
#include "object.h"
#include "vm.h"

typedef struct {
  const char *name;
  NativeFn function;
} NativeDefinition;

extern const NativeDefinition nativeDefinitions[];
extern const int nativeDefinitionCount;

void defineNative(VM *vm, const char *name, NativeFn function);
void defineAllNatives(VM *vm);

// The enum the standard library declares for `id`, such as `Option`. The first
// call finds it in the globals and keeps it. Stops the program if the standard
// library doesn't declare it.
ObjEnum *stdlibEnum(VM *vm, StdlibEnumId id);

#endif
