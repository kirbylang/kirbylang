#include <assert.h>
#include <stdbool.h>
#include <stdio.h>

// Importing *.c file to access the static helpers
#include "../src/vm.c"

// Stack at OP_METHOD: the type, then the closure that becomes its method. The
// name sits below both so that it stays reachable while the table grows.
static void pushMethodOperands(Value declaration, ObjString *name,
                               bool isStatic) {
  pushOnStack(OBJ_VAL(name));
  pushOnStack(declaration);

  ObjFunction *function = newFunction(vm.gc);
  function->isStatic = isStatic;
  pushOnStack(OBJ_VAL(function));

  ObjClosure *closure = newClosure(vm.gc, function);
  popFromStack();
  pushOnStack(OBJ_VAL(closure));
}

static void test_enum_takes_methods(void) {
  initVM(0, NULL);

  ObjString *enumName = copyString(vm.gc, "Mode", 4);
  pushOnStack(OBJ_VAL(enumName));
  ObjEnum *enum_ = newEnum(vm.gc, enumName);
  pushOnStack(OBJ_VAL(enum_));

  ObjString *methodName = copyString(vm.gc, "make", 4);
  pushMethodOperands(OBJ_VAL(enum_), methodName, true);

  Value closure = peekStack(0);
  assert(defineMethod(methodName, NULL));

  Value found;
  assert(tableGet(&enum_->methods, methodName, &found));
  assert(AS_OBJ(found) == AS_OBJ(closure));
  assert(AS_CLOSURE(found)->owner == (Obj *)enum_);

  assert(declarationName((Obj *)enum_) == enumName);
  assert(declarationMethods((Obj *)enum_) == &enum_->methods);

  freeVM();
}

static void test_struct_takes_methods(void) {
  initVM(0, NULL);

  ObjString *structName = copyString(vm.gc, "Box", 3);
  pushOnStack(OBJ_VAL(structName));
  ObjStruct *struct_ = newStruct(vm.gc, structName);
  pushOnStack(OBJ_VAL(struct_));

  ObjString *methodName = copyString(vm.gc, "open", 4);
  pushMethodOperands(OBJ_VAL(struct_), methodName, false);

  assert(defineMethod(methodName, NULL));

  Value found;
  assert(tableGet(&struct_->methods, methodName, &found));
  assert(AS_CLOSURE(found)->owner == (Obj *)struct_);

  assert(declarationName((Obj *)struct_) == structName);
  assert(declarationMethods((Obj *)struct_) == &struct_->methods);

  freeVM();
}

static void test_only_structs_and_enums_take_methods(void) {
  initVM(0, NULL);

  ObjString *methodName = copyString(vm.gc, "nope", 4);
  pushMethodOperands(NUMBER_F64_VAL(1), methodName, false);

  assert(!defineMethod(methodName, NULL));

  freeVM();
}

// Code inside an enum's method sees that enum's private members, and not those
// of a struct with the same name
static void test_private_methods_belong_to_one_type(void) {
  initVM(0, NULL);

  ObjString *name = copyString(vm.gc, "A", 1);
  pushOnStack(OBJ_VAL(name));
  ObjEnum *enum_ = newEnum(vm.gc, name);
  pushOnStack(OBJ_VAL(enum_));
  ObjStruct *struct_ = newStruct(vm.gc, name);
  pushOnStack(OBJ_VAL(struct_));

  // At the top level no type is the owner
  assert(canAccess((Obj *)enum_, true));
  assert(!canAccess((Obj *)enum_, false));
  assert(!canAccess((Obj *)struct_, false));

  ObjFunction *function = newFunction(vm.gc);
  pushOnStack(OBJ_VAL(function));
  ObjClosure *closure = newClosure(vm.gc, function);
  popFromStack();
  pushOnStack(OBJ_VAL(closure));

  closure->owner = (Obj *)enum_;
  vm.frames[vm.frameCount++].closure = closure;

  assert(canAccess((Obj *)enum_, false));
  assert(!canAccess((Obj *)struct_, false));

  closure->owner = (Obj *)struct_;

  assert(canAccess((Obj *)struct_, false));
  assert(!canAccess((Obj *)enum_, false));

  vm.frameCount--;
  freeVM();
}

// Variants, their names and their numbers are kept alive by their enum
static void test_collection_keeps_variants(void) {
  initVM(0, NULL);

  ObjString *enumName = copyString(vm.gc, "Mode", 4);
  pushOnStack(OBJ_VAL(enumName));
  ObjEnum *enum_ = newEnum(vm.gc, enumName);
  pushOnStack(OBJ_VAL(enum_));

  ObjString *fast = copyString(vm.gc, "Fast", 4);
  pushOnStack(OBJ_VAL(fast));
  enumAddVariant(vm.gc, enum_, fast, 0);
  popFromStack();

  ObjString *shape = copyString(vm.gc, "Circle", 6);
  pushOnStack(OBJ_VAL(shape));
  enumAddVariant(vm.gc, enum_, shape, 1);
  popFromStack();

  collectGarbage(vm.gc);
  collectGarbage(vm.gc);

  assert(enum_->variantCount == 2);
  assert(enum_->variants[0].shared != NULL);
  assert(enum_->variants[0].shared->enum_ == enum_);
  assert(enum_->variants[1].shared == NULL);
  assert(variantName(enum_->variants[0].shared)->length == 4);
  assert(enum_->variants[1].name->length == 6);

  ObjVariant *built = newVariant(vm.gc, enum_, 1, 1);
  assert(built->enum_ == enum_);
  assert(variantName(built) == enum_->variants[1].name);

  freeVM();
}

static bool heapHolds(Obj *object) {
  for (Obj *each = vm.gc->objects; each != NULL; each = each->next) {
    if (each == object)
      return true;
  }

  return false;
}

// Declares an enum with the name the standard library gives `Option`
static ObjEnum *declareOption(void) {
  ObjString *name = copyString(vm.gc, "Option", 6);
  pushOnStack(OBJ_VAL(name));
  ObjEnum *enum_ = newEnum(vm.gc, name);
  pushOnStack(OBJ_VAL(enum_));

  ObjString *none = copyString(vm.gc, "None", 4);
  pushOnStack(OBJ_VAL(none));
  enumAddVariant(vm.gc, enum_, none, 0);
  popFromStack();

  ObjString *some = copyString(vm.gc, "Some", 4);
  pushOnStack(OBJ_VAL(some));
  enumAddVariant(vm.gc, enum_, some, 1);
  popFromStack();

  tableSet(vm.gc, &vm.globals, name, OBJ_VAL(enum_));

  popFromStack();
  popFromStack();
  return enum_;
}

static void removeOptionGlobal(void) {
  ObjString *name = copyString(vm.gc, "Option", 6);
  pushOnStack(OBJ_VAL(name));
  assert(tableDelete(&vm.globals, name));
  popFromStack();
}

// A native looks `Option` up in the globals once. After that it keeps the enum,
// even if the global changes.
static void test_stdlib_enum_is_found_once(void) {
  initVM(0, NULL);

  ObjEnum *declared = declareOption();
  assert(stdlibEnum(&vm, STDLIB_ENUM_OPTION) == declared);

  removeOptionGlobal();

  assert(stdlibEnum(&vm, STDLIB_ENUM_OPTION) == declared);

  freeVM();
}

// The kept enum is a root of the collector, so it stays alive when nothing else
// refers to it
static void test_collection_keeps_stdlib_enum(void) {
  initVM(0, NULL);

  ObjEnum *declared = declareOption();
  stdlibEnum(&vm, STDLIB_ENUM_OPTION);

  removeOptionGlobal();

  collectGarbage(vm.gc);
  collectGarbage(vm.gc);

  assert(heapHolds((Obj *)declared));
  assert(declared->variantCount == 2);
  assert(declared->name->length == 6);

  freeVM();
}

// An enum that nothing refers to is freed, so the check above can fail
static void test_collection_frees_an_unkept_enum(void) {
  initVM(0, NULL);

  ObjEnum *declared = declareOption();

  removeOptionGlobal();

  collectGarbage(vm.gc);

  assert(!heapHolds((Obj *)declared));

  freeVM();
}

// Declares an enum with the name the standard library gives `Result`
static ObjEnum *declareResult(void) {
  ObjString *name = copyString(vm.gc, "Result", 6);
  pushOnStack(OBJ_VAL(name));
  ObjEnum *enum_ = newEnum(vm.gc, name);
  pushOnStack(OBJ_VAL(enum_));

  ObjString *err = copyString(vm.gc, "Err", 3);
  pushOnStack(OBJ_VAL(err));
  enumAddVariant(vm.gc, enum_, err, 1);
  popFromStack();

  ObjString *ok = copyString(vm.gc, "Ok", 2);
  pushOnStack(OBJ_VAL(ok));
  enumAddVariant(vm.gc, enum_, ok, 1);
  popFromStack();

  tableSet(vm.gc, &vm.globals, name, OBJ_VAL(enum_));

  popFromStack();
  popFromStack();
  return enum_;
}

// Each standard library enum has its own slot, found by its own name and kept
// as a root of the collector
static void test_result_and_option_are_kept_apart(void) {
  initVM(0, NULL);

  ObjEnum *option = declareOption();
  ObjEnum *result = declareResult();

  assert(stdlibEnum(&vm, STDLIB_ENUM_RESULT) == result);
  assert(stdlibEnum(&vm, STDLIB_ENUM_OPTION) == option);

  removeOptionGlobal();
  ObjString *resultName = copyString(vm.gc, "Result", 6);
  pushOnStack(OBJ_VAL(resultName));
  assert(tableDelete(&vm.globals, resultName));
  popFromStack();

  collectGarbage(vm.gc);
  collectGarbage(vm.gc);

  assert(heapHolds((Obj *)option));
  assert(heapHolds((Obj *)result));
  assert(stdlibEnum(&vm, STDLIB_ENUM_RESULT) == result);
  assert(stdlibEnum(&vm, STDLIB_ENUM_OPTION) == option);

  freeVM();
}

int main(void) {
  test_stdlib_enum_is_found_once();
  test_result_and_option_are_kept_apart();
  test_collection_keeps_stdlib_enum();
  test_collection_frees_an_unkept_enum();
  test_enum_takes_methods();
  test_struct_takes_methods();
  test_only_structs_and_enums_take_methods();
  test_private_methods_belong_to_one_type();
  test_collection_keeps_variants();

  printf("vm_enum: ok\n");
  return 0;
}
