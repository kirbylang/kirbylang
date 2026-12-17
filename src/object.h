#ifndef kirby_object_h
#define kirby_object_h

#include "chunk.h"
#include "common.h"
#include "hashtable.h"
#include "value.h"

typedef struct VM VM;
#include "gc.h"

#define OBJ_TYPE(value) (AS_OBJ(value)->type)

#define IS_STRUCT(value) isObjType(value, OBJ_STRUCT)
#define IS_ENUM(value) isObjType(value, OBJ_ENUM)
#define IS_INSTANCE(value) isObjType(value, OBJ_INSTANCE)
#define IS_BOUND_METHOD(value) isObjType(value, OBJ_BOUND_METHOD)
#define IS_STRING(value) isObjType(value, OBJ_STRING)
#define IS_FUNCTION(value) isObjType(value, OBJ_FUNCTION)
#define IS_NATIVE(value) isObjType(value, OBJ_NATIVE)
#define IS_CLOSURE(value) isObjType(value, OBJ_CLOSURE)
#define IS_LIST(value) isObjType(value, OBJ_LIST)
#define IS_ARRAY(value) isObjType(value, OBJ_ARRAY)
#define IS_TUPLE(value) isObjType(value, OBJ_TUPLE)
#define IS_VARIANT(value) isObjType(value, OBJ_VARIANT)

#define AS_STRUCT(value) ((ObjStruct *)AS_OBJ(value))
#define AS_ENUM(value) ((ObjEnum *)AS_OBJ(value))
#define AS_INSTANCE(value) ((ObjInstance *)AS_OBJ(value))
#define AS_BOUND_METHOD(value) ((ObjBoundMethod *)AS_OBJ(value))
#define AS_STRING(value) ((ObjString *)AS_OBJ(value))
#define AS_CSTRING(value) (((ObjString *)AS_OBJ(value))->chars)
#define AS_FUNCTION(value) ((ObjFunction *)AS_OBJ(value))
#define AS_NATIVE(value) (((ObjNative *)AS_OBJ(value))->function)
#define AS_CLOSURE(value) ((ObjClosure *)AS_OBJ(value))
#define AS_LIST(value) ((ObjList *)AS_OBJ(value))
#define AS_ARRAY(value) ((ObjArray *)AS_OBJ(value))
#define AS_TUPLE(value) ((ObjTuple *)AS_OBJ(value))
#define AS_VARIANT(value) ((ObjVariant *)AS_OBJ(value))

typedef enum {
  OBJ_STRUCT,
  OBJ_INSTANCE,
  OBJ_BOUND_METHOD,
  OBJ_CLOSURE,
  OBJ_FUNCTION,
  OBJ_NATIVE,
  OBJ_STRING,
  OBJ_UPVALUE,
  OBJ_LIST,
  OBJ_ARRAY,
  OBJ_VARIANT,
  OBJ_TUPLE,
  OBJ_ENUM,
} ObjType;

struct Obj {
  ObjType type;
  bool isMarked;
  struct Obj *next;
};

struct ObjString {
  Obj obj;
  int length;
  char *chars;
  uint32_t hash;
};

typedef struct {
  Obj obj;
  int count;
  int capacity;
  Value *values;
} ObjList;

/**
 * A fixed size array. Its length is set when it is made and never changes.
 */
typedef struct {
  Obj obj;
  int count;
  Value *values;
} ObjArray;

/**
 * A tuple. Its items are set when it is made and never change.
 */
typedef struct {
  Obj obj;
  int count;
  Value *items;
} ObjTuple;

typedef struct ObjUpvalue {
  Obj obj;
  Value *location;
  Value closed;
  struct ObjUpvalue *next;
} ObjUpvalue;

// A named local variable of a function
typedef struct {
  ObjString *name;
  uint8_t slot;
  int startPc; // First bytecode position where the variable has a value
  int endPc;   // First bytecode position after the variable is gone
} LocalVariable;

typedef struct {
  Obj obj;
  int arity;
  int upvalueCount;
  Chunk chunk;
  ObjString *name;
  // The source the function came from, or NULL if not recorded
  ObjString *sourcePath;
  // Only filled when the VM keeps tooling data
  LocalVariable *locals;
  int localCount;
  // One name for each upvalue, or NULL
  ObjString **upvalueNames;
  bool isStatic;
  bool isPublic;
} ObjFunction;

typedef struct {
  Obj obj;
  ObjFunction *function;
  ObjUpvalue **upvalues;
  int upvalueCount;
  /**
   * The struct or enum this closure is allowed to see the private members of,
   * or NULL for closures compiled outside any `impl` block. Set when the method
   * is bound by OP_METHOD, and inherited by nested closures/lambdas.
   */
  Obj *owner;
} ObjClosure;

struct ObjVariant;

// What an enum keeps about one of its variants
typedef struct {
  ObjString *name;
  int valueCount;
  // The one object of a variant that holds no values, so equal ones are the
  // same object. NULL for a variant that holds values.
  struct ObjVariant *shared;
  // () when the variant has no number
  Value number;
} VariantInfo;

typedef struct ObjStruct {
  Obj obj;
  ObjString *name;
  Table methods;
  Table fields;
  int fieldCount;
  bool fieldPublic[256];
  bool fieldMutable[256];
} ObjStruct;

typedef struct ObjEnum {
  Obj obj;
  ObjString *name;
  Table methods;
  // The variants in the order they are declared
  VariantInfo *variants;
  int variantCount;
  int variantCapacity;
} ObjEnum;

// A variant of an enum. A variant with values is made each time it is built.
typedef struct ObjVariant {
  Obj obj;
  ObjEnum *enum_;
  // Its position in the enum's declaration, and in `enum_->variants`
  uint16_t index;
  uint8_t valueCount;
  // In the order the variant declares them
  Value values[];
} ObjVariant;

typedef struct {
  Obj obj;
  ObjStruct *struct_;
  Value *fields;
} ObjInstance;

typedef struct {
  Obj obj;
  Value receiver;
  ObjClosure *method;
  // A built-in type's method takes the receiver as its first argument, and a
  // struct's method finds it in the callee's stack slot
  bool receiverIsArgument;
} ObjBoundMethod;

ObjList *newList(GC *gc);

/**
 * Allocate an array of `count` items, each set to ()
 */
ObjArray *newArray(GC *gc, int count);

/**
 * Allocate a tuple of `count` items, each set to ()
 */
ObjTuple *newTuple(GC *gc, int count);

/** The most items a tuple can have and still take trait impls. */
#define MAX_TUPLE_IMPL_ITEMS 8

/**
 * The name the methods of tuples with `count` items are grouped under, such as
 * "tuple2", or NULL when that size takes no impls.
 */
const char *tupleOwnerName(int count);

/**
 * Allocate a new struct
 */
ObjStruct *newStruct(GC *gc, ObjString *name);

bool structFieldSlot(ObjStruct *struct_, ObjString *name, int *slot);

/**
 * The name of the field occupying `slot`, or NULL if there is no such field.
 */
ObjString *structFieldName(ObjStruct *struct_, int slot);

/**
 * Allocate a new enum with no variants
 */
ObjEnum *newEnum(GC *gc, ObjString *name);

/**
 * The name and the methods of a struct or an enum, the objects an `impl`
 * block can add methods to. `declaration` must be one of the two.
 */
ObjString *declarationName(const Obj *declaration);
Table *declarationMethods(Obj *declaration);

/**
 * Allocate a new closure
 */
ObjClosure *newClosure(GC *gc, ObjFunction *function);

typedef Value (*NativeFn)(struct VM *vm, int argCount, Value *args);

typedef struct {
  Obj obj;
  NativeFn function;
} ObjNative;

/**
 * Allocate a new function
 */
ObjFunction *newFunction(GC *gc);

/**
 * Allocate a new struct instance
 */
ObjInstance *newInstance(GC *gc, ObjStruct *struct_);
ObjNative *newNative(GC *gc, NativeFn function);
// Declares the next variant of an enum. One that holds no values gets its
// shared object. The enum has to be reachable by the garbage collector.
void enumAddVariant(GC *gc, ObjEnum *enum_, ObjString *name, int valueCount);
// A variant of the enum, with its values set to ()
ObjVariant *newVariant(GC *gc, ObjEnum *enum_, int index, int valueCount);
ObjString *variantName(const ObjVariant *variant);
// () when the variant has no number
Value variantNumber(const ObjVariant *variant);
ObjString *takeString(GC *gc, char *chars, int length);
ObjString *copyString(GC *gc, const char *chars, int length);

/**
 * Allocate a new closure upvalue
 */
ObjUpvalue *newUpvalue(GC *gc, Value *slot);
ObjBoundMethod *newBoundMethod(GC *gc, Value receiver, ObjClosure *method);

void objectToString(Value value, char *buffer, size_t size);
void objectTypeToString(ObjType type, char *buffer, size_t size);
void printObject(Value value);
void printObjectToErr(Value value);
void writeValueToListObj(GC *gc, ObjList *list, Value value);

static inline bool isObjType(Value value, ObjType type) {
  return IS_OBJ(value) && AS_OBJ(value)->type == type;
}

#endif
