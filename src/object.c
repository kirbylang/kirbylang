#include <stdio.h>
#include <string.h>

#include "common.h"
#include "gc.h"
#include "hashtable.h"
#include "object.h"
#include "value.h"
#include "vm.h"

#define ALLOCATE_OBJ(gc, type, objectType)                                     \
  (type *)allocateObject(gc, sizeof(type), objectType)

static Obj *allocateObject(GC *gc, size_t size, ObjType type) {
  Obj *object = (Obj *)reallocate(gc, NULL, 0, size);
  object->type = type;
  object->isMarked = false;

  object->next = gc->objects;
  gc->objects = object;

#ifdef DEBUG_LOG_GC
  printf("%p allocate %zu for %d\n", (void *)object, size, type);
#endif

  return object;
}

ObjBoundMethod *newBoundMethod(GC *gc, Value receiver, ObjClosure *method) {
  ObjBoundMethod *bound = ALLOCATE_OBJ(gc, ObjBoundMethod, OBJ_BOUND_METHOD);
  bound->receiver = receiver;
  bound->method = method;
  bound->receiverIsArgument = false;
  return bound;
}

ObjStruct *newStruct(GC *gc, ObjString *name) {
  ObjStruct *struct_ = ALLOCATE_OBJ(gc, ObjStruct, OBJ_STRUCT);
  struct_->name = name;
  initTable(&struct_->methods);
  initTable(&struct_->fields);
  struct_->fieldCount = 0;

  for (int i = 0; i < 256; i++) {
    struct_->fieldPublic[i] = false;
  }

  return struct_;
}

ObjEnum *newEnum(GC *gc, ObjString *name) {
  ObjEnum *enum_ = ALLOCATE_OBJ(gc, ObjEnum, OBJ_ENUM);
  enum_->name = name;
  initTable(&enum_->methods);
  enum_->variants = NULL;
  enum_->variantCount = 0;
  enum_->variantCapacity = 0;

  return enum_;
}

ObjString *declarationName(const Obj *declaration) {
  if (declaration->type == OBJ_ENUM)
    return ((const ObjEnum *)declaration)->name;

  return ((const ObjStruct *)declaration)->name;
}

Table *declarationMethods(Obj *declaration) {
  if (declaration->type == OBJ_ENUM)
    return &((ObjEnum *)declaration)->methods;

  return &((ObjStruct *)declaration)->methods;
}

bool structFieldSlot(ObjStruct *struct_, ObjString *name, int *slot) {
  Value value;
  if (!tableGet(&struct_->fields, name, &value))
    return false;
  *slot = (int)AS_NUMBER_F64(value);
  return true;
}

ObjString *structFieldName(ObjStruct *struct_, int slot) {
  for (int i = 0; i < struct_->fields.capacity; i++) {
    Entry *entry = &struct_->fields.entries[i];

    if (entry->key != NULL && (int)AS_NUMBER_F64(entry->value) == slot)
      return entry->key;
  }

  return NULL;
}

ObjClosure *newClosure(GC *gc, ObjFunction *function) {
  ObjUpvalue **upvalues = ALLOCATE(gc, ObjUpvalue *, function->upvalueCount);
  for (int i = 0; i < function->upvalueCount; i++) {
    upvalues[i] = NULL;
  }

  ObjClosure *closure = ALLOCATE_OBJ(gc, ObjClosure, OBJ_CLOSURE);
  closure->function = function;
  closure->upvalues = upvalues;
  closure->upvalueCount = function->upvalueCount;
  closure->owner = NULL;
  return closure;
}

ObjFunction *newFunction(GC *gc) {
  ObjFunction *function = ALLOCATE_OBJ(gc, ObjFunction, OBJ_FUNCTION);
  function->arity = 0;
  function->upvalueCount = 0;
  function->name = NULL;
  function->sourcePath = NULL;
  function->locals = NULL;
  function->localCount = 0;
  function->upvalueNames = NULL;
  function->isStatic = false;
  function->isPublic = false;
  initChunk(&function->chunk);
  return function;
}

ObjInstance *newInstance(GC *gc, ObjStruct *struct_) {
  ObjInstance *instance = ALLOCATE_OBJ(gc, ObjInstance, OBJ_INSTANCE);
  instance->struct_ = struct_;
  instance->fields = NULL;

  pushOnStack(OBJ_VAL(instance));

  if (struct_->fieldCount > 0) {
    instance->fields = ALLOCATE(gc, Value, struct_->fieldCount);

    for (int i = 0; i < struct_->fieldCount; i++) {
      instance->fields[i] = UNIT_VAL;
    }
  }

  popFromStack();

  return instance;
}

ObjVariant *newVariant(GC *gc, ObjEnum *enum_, int index, int valueCount) {
  ObjVariant *variant = (ObjVariant *)allocateObject(
      gc, sizeof(ObjVariant) + (size_t)valueCount * sizeof(Value), OBJ_VARIANT);
  variant->enum_ = enum_;
  variant->index = (uint16_t)index;
  variant->valueCount = (uint8_t)valueCount;

  for (int i = 0; i < valueCount; i++)
    variant->values[i] = UNIT_VAL;

  return variant;
}

void enumAddVariant(GC *gc, ObjEnum *enum_, ObjString *name, int valueCount) {
  if (enum_->variantCount == enum_->variantCapacity) {
    int oldCapacity = enum_->variantCapacity;
    enum_->variantCapacity = GROW_CAPACITY(oldCapacity);
    enum_->variants = GROW_ARRAY(gc, VariantInfo, enum_->variants, oldCapacity,
                                 enum_->variantCapacity);
  }

  int index = enum_->variantCount;
  ObjVariant *shared = valueCount == 0 ? newVariant(gc, enum_, index, 0) : NULL;

  // Nothing allocates between making the object and keeping it
  enum_->variants[index] = (VariantInfo){.name = name,
                                         .valueCount = valueCount,
                                         .shared = shared,
                                         .number = UNIT_VAL};
  enum_->variantCount++;
}

ObjString *variantName(const ObjVariant *variant) {
  return variant->enum_->variants[variant->index].name;
}

Value variantNumber(const ObjVariant *variant) {
  return variant->enum_->variants[variant->index].number;
}

ObjNative *newNative(GC *gc, NativeFn function) {
  ObjNative *native = ALLOCATE_OBJ(gc, ObjNative, OBJ_NATIVE);
  native->function = function;
  return native;
}

ObjList *newList(GC *gc) {
  ObjList *list = ALLOCATE_OBJ(gc, ObjList, OBJ_LIST);
  list->count = 0;
  list->capacity = 0;
  list->values = NULL;

  return list;
}

ObjArray *newArray(GC *gc, int count) {
  // The values are allocated first: the new object is not reachable until the
  // caller holds it, so a collection while allocating must not run after it
  // exists.
  Value *values = NULL;

  if (count > 0) {
    values = GROW_ARRAY(gc, Value, NULL, 0, count);
    for (int i = 0; i < count; i++)
      values[i] = UNIT_VAL;
  }

  ObjArray *array = ALLOCATE_OBJ(gc, ObjArray, OBJ_ARRAY);
  array->count = count;
  array->values = values;

  return array;
}

const char *tupleOwnerName(int count) {
  static const char *names[MAX_TUPLE_IMPL_ITEMS + 1] = {
      NULL,     "tuple1", "tuple2", "tuple3", "tuple4",
      "tuple5", "tuple6", "tuple7", "tuple8"};

  return count >= 1 && count <= MAX_TUPLE_IMPL_ITEMS ? names[count] : NULL;
}

ObjTuple *newTuple(GC *gc, int count) {
  // Allocated before the tuple, which nothing can reach until it is returned
  Value *items = GROW_ARRAY(gc, Value, NULL, 0, count);

  for (int i = 0; i < count; i++)
    items[i] = UNIT_VAL;

  ObjTuple *tuple = ALLOCATE_OBJ(gc, ObjTuple, OBJ_TUPLE);
  tuple->count = count;
  tuple->items = items;

  return tuple;
}

void writeValueToListObj(GC *gc, ObjList *list, Value value) {
  if (list->capacity < list->count + 1) {
    int oldCapacity = list->capacity;
    list->capacity = GROW_CAPACITY(oldCapacity);

    list->values =
        GROW_ARRAY(gc, Value, list->values, oldCapacity, list->capacity);
  }

  list->values[list->count++] = value;
}

static ObjString *allocateString(GC *gc, char *chars, int length,
                                 uint32_t hash) {
  ObjString *string = ALLOCATE_OBJ(gc, ObjString, OBJ_STRING);
  string->length = length;
  string->chars = chars;
  string->hash = hash;

  pushOnStack(OBJ_VAL(string));
  tableSet(gc, &gc->strings, string, UNIT_VAL);
  popFromStack();

  return string;
}

ObjString *takeString(GC *gc, char *chars, int length) {
  uint32_t hash = hashBytes(chars, length);

  ObjString *interned = tableFindString(&gc->strings, chars, length, hash);
  if (interned != NULL) {
    FREE_ARRAY(gc, char, chars, length + 1);
    return interned;
  }

  return allocateString(gc, chars, length, hash);
}

ObjString *copyString(GC *gc, const char *chars, int length) {
  uint32_t hash = hashBytes(chars, length);

  ObjString *interned = tableFindString(&gc->strings, chars, length, hash);
  if (interned != NULL) {
    TRACELN("object.copyString() found interned string");
    return interned;
  } else {
    TRACELN("object.copyString() not interned string");
  }

  char *heapChars = ALLOCATE(gc, char, length + 1);
  memcpy(heapChars, chars, length);
  heapChars[length] = '\0';
  return allocateString(gc, heapChars, length, hash);
}

ObjUpvalue *newUpvalue(GC *gc, Value *slot) {
  ObjUpvalue *upvalue = ALLOCATE_OBJ(gc, ObjUpvalue, OBJ_UPVALUE);
  upvalue->closed = UNIT_VAL;
  upvalue->location = slot;
  upvalue->next = NULL;
  return upvalue;
}

static void printFunction(ObjFunction *function) {
  if (function->name == NULL) {
    printf("<script>");
    return;
  }

  printf("<fn %s>", function->name->chars);
}

static void printFunctionToErr(ObjFunction *function) {
  if (function->name == NULL) {
    fprintf(stderr, "<script>");
    return;
  }

  fprintf(stderr, "<fn %s>", function->name->chars);
}

static void printTuple(const ObjTuple *tuple) {
  printf("(");

  for (int i = 0; i < tuple->count; i++) {
    if (i > 0)
      printf(", ");

    printValue(tuple->items[i]);
  }

  if (tuple->count == 1)
    printf(",");

  printf(")");
}

void objectToString(Value value, char *buffer, size_t size) {
  switch (OBJ_TYPE(value)) {
  case OBJ_STRING:
    snprintf(buffer, size, "%s", AS_CSTRING(value));
    break;
  case OBJ_FUNCTION: {
    ObjFunction *function = AS_FUNCTION(value);

    if (function->name == NULL) {
      printf("<script>");
      return;
    }

    snprintf(buffer, size, "<fn %s>", function->name->chars);
    break;
  }
  case OBJ_CLOSURE: {
    ObjClosure *closure = AS_CLOSURE(value);

    if (closure->function->name == NULL) {
      printf("<script>");
      return;
    }

    snprintf(buffer, size, "<fn %s>", closure->function->name->chars);
    break;
  }
  case OBJ_NATIVE: {
    snprintf(buffer, size, "<fn native>");
    break;
  }
  case OBJ_UPVALUE: {
    snprintf(buffer, size, "upvalue");
    break;
  }
  case OBJ_STRUCT: {
    snprintf(buffer, size, "%s", AS_STRUCT(value)->name->chars);
    break;
  }
  case OBJ_ENUM: {
    snprintf(buffer, size, "%s", AS_ENUM(value)->name->chars);
    break;
  }
  case OBJ_INSTANCE: {
    snprintf(buffer, size, "%s instance",
             AS_INSTANCE(value)->struct_->name->chars);
    break;
  }
  case OBJ_VARIANT: {
    snprintf(buffer, size, "%s::%s", AS_VARIANT(value)->enum_->name->chars,
             variantName(AS_VARIANT(value))->chars);
    break;
  }
  case OBJ_BOUND_METHOD: {
    snprintf(buffer, size, "<fn method %s>",
             AS_BOUND_METHOD(value)->method->function->name->chars);
    break;
  }
  case OBJ_LIST: {
    ObjList *list = AS_LIST(value);

    printf("[");

    for (int i = 0; i < list->count; i++) {
      printValue(list->values[i]);

      if (i < list->count - 1) {
        printf(", ");
      }
    }

    printf("]");
    break;
  }
  case OBJ_ARRAY: {
    ObjArray *array = AS_ARRAY(value);

    printf("[");

    for (int i = 0; i < array->count; i++) {
      printValue(array->values[i]);

      if (i < array->count - 1) {
        printf(", ");
      }
    }

    printf("]");
    break;
  }
  case OBJ_TUPLE:
    printTuple(AS_TUPLE(value));
    break;
  }
}

void objectTypeToString(ObjType type, char *buffer, size_t size) {
  switch (type) {
  case OBJ_STRING:
    snprintf(buffer, size, "string");
    break;
  case OBJ_FUNCTION: {
    snprintf(buffer, size, "function");
    break;
  }
  case OBJ_CLOSURE: {
    snprintf(buffer, size, "function");
    break;
  }
  case OBJ_NATIVE: {
    snprintf(buffer, size, "function");
    break;
  }
  case OBJ_UPVALUE: {
    snprintf(buffer, size, "upvalue");
    break;
  }
  case OBJ_STRUCT: {
    snprintf(buffer, size, "struct");
    break;
  }
  case OBJ_ENUM: {
    snprintf(buffer, size, "enum");
    break;
  }
  case OBJ_INSTANCE: {
    snprintf(buffer, size, "instance");
    break;
  }
  case OBJ_BOUND_METHOD: {
    snprintf(buffer, size, "function");
    break;
  }
  case OBJ_LIST: {
    snprintf(buffer, size, "list");
    break;
  }
  case OBJ_ARRAY: {
    snprintf(buffer, size, "array");
    break;
  }
  case OBJ_TUPLE: {
    snprintf(buffer, size, "tuple");
    break;
  }
  case OBJ_VARIANT: {
    snprintf(buffer, size, "variant");
    break;
  }
  }
}

void printObject(Value value) {
  switch (OBJ_TYPE(value)) {
  case OBJ_STRUCT:
    printf("%s", AS_STRUCT(value)->name->chars);
    break;
  case OBJ_ENUM:
    printf("%s", AS_ENUM(value)->name->chars);
    break;
  case OBJ_INSTANCE:
    printf("%s instance", AS_INSTANCE(value)->struct_->name->chars);
    break;
  case OBJ_VARIANT:
    printf("%s::%s", AS_VARIANT(value)->enum_->name->chars,
           variantName(AS_VARIANT(value))->chars);
    break;
  case OBJ_BOUND_METHOD:
    printFunction(AS_BOUND_METHOD(value)->method->function);
    break;
  case OBJ_FUNCTION:
    printFunction(AS_FUNCTION(value));
    break;
  case OBJ_NATIVE:
    printf("<native fn>");
    break;
  case OBJ_STRING:
    printf("%s", AS_CSTRING(value));
    break;
  case OBJ_CLOSURE:
    printFunction(AS_CLOSURE(value)->function);
    break;
  case OBJ_UPVALUE:
    printf("upvalue");
    break;
  case OBJ_LIST: {
    ObjList *list = AS_LIST(value);

    printf("[");

    for (int i = 0; i < list->count; i++) {
      printValue(list->values[i]);

      if (i < list->count - 1) {
        printf(", ");
      }
    }

    printf("]");
    break;
  }
  case OBJ_ARRAY: {
    ObjArray *array = AS_ARRAY(value);

    printf("[");

    for (int i = 0; i < array->count; i++) {
      printValue(array->values[i]);

      if (i < array->count - 1) {
        printf(", ");
      }
    }

    printf("]");
    break;
  }
  case OBJ_TUPLE:
    printTuple(AS_TUPLE(value));
    break;
  }
}

void printObjectToErr(Value value) {
  switch (OBJ_TYPE(value)) {
  case OBJ_STRING:
    fprintf(stderr, "%s", AS_CSTRING(value));
    break;
  case OBJ_FUNCTION:
    if (AS_FUNCTION(value)->name == NULL) {
      fprintf(stderr, "<script>");
      return;
    }

    fprintf(stderr, "<fn %s>", AS_FUNCTION(value)->name->chars);
    break;
  case OBJ_CLOSURE: {
    ObjClosure *closure = AS_CLOSURE(value);

    printFunctionToErr(closure->function);
    break;
  }
  case OBJ_NATIVE:
    fprintf(stderr, "<fn native>");
    break;
  case OBJ_UPVALUE:
    fprintf(stderr, "upvalue");
    break;
  case OBJ_STRUCT:
    fprintf(stderr, "%s", AS_STRUCT(value)->name->chars);
    break;
  case OBJ_ENUM:
    fprintf(stderr, "%s", AS_ENUM(value)->name->chars);
    break;
  case OBJ_INSTANCE: {
    char buf[512];
    objectToString(value, buf, 1024);
    fprintf(stderr, "%s instance", AS_INSTANCE(value)->struct_->name->chars);
    break;
  }
  case OBJ_VARIANT:
    fprintf(stderr, "%s::%s", AS_VARIANT(value)->enum_->name->chars,
            variantName(AS_VARIANT(value))->chars);
    break;
  case OBJ_BOUND_METHOD:
    fprintf(stderr, "<fn method %s>",
            AS_BOUND_METHOD(value)->method->function->name->chars);
    break;
  case OBJ_LIST:
    fprintf(stderr, "<list size=%d>", AS_LIST(value)->count);
    break;
  case OBJ_ARRAY:
    fprintf(stderr, "<array size=%d>", AS_ARRAY(value)->count);
    break;
  case OBJ_TUPLE:
    fprintf(stderr, "<tuple size=%d>", AS_TUPLE(value)->count);
    break;
  }
}
