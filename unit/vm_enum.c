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

// An enum's private methods belong to that enum alone
static void test_private_methods_belong_to_one_type(void) {
  initVM(0, NULL);

  ObjString *nameA = copyString(vm.gc, "A", 1);
  pushOnStack(OBJ_VAL(nameA));
  ObjEnum *a = newEnum(vm.gc, nameA);
  pushOnStack(OBJ_VAL(a));

  ObjString *nameB = copyString(vm.gc, "A", 1);
  pushOnStack(OBJ_VAL(nameB));
  ObjStruct *b = newStruct(vm.gc, nameB);
  pushOnStack(OBJ_VAL(b));

  // At the top level no type is the owner
  assert(canAccess((Obj *)a, true));
  assert(!canAccess((Obj *)a, false));
  assert(!canAccess((Obj *)b, false));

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

int main(void) {
  test_enum_takes_methods();
  test_struct_takes_methods();
  test_only_structs_and_enums_take_methods();
  test_private_methods_belong_to_one_type();
  test_collection_keeps_variants();

  printf("vm_enum: ok\n");
  return 0;
}
