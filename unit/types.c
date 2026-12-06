#include <assert.h>
#include <string.h>

#include "../src/token.h"
#include "../src/types.h"

static void test_primitives_are_singletons(void) {
  assert(typeUnit() == typeUnit());
  assert(typeBool() == typeBool());
  assert(typeString() == typeString());
  assert(typeF64() == typeF64());

  assert(typeUnit() != typeBool());
  assert(typeBool() != typeString());
  assert(typeString() != typeF64());
}

static void test_number_types_are_per_kind_singletons(void) {
  assert(typeNumber(NUMBER_KIND_U8) == typeU8());
  assert(typeNumber(NUMBER_KIND_F64) == typeF64());
  assert(typeNumber(NUMBER_KIND_U8) != typeNumber(NUMBER_KIND_F64));
  assert(!typesEqual(typeU8(), typeF64()));
}

static void test_type_is_number(void) {
  assert(typeIsNumber(typeU8()));
  assert(typeIsNumber(typeF64()));
  assert(!typeIsNumber(typeBool()));
}

static void test_numbers_type_to_string(void) {
  assert(strcmp(typeToString(typeU8()), "u8") == 0);
  assert(strcmp(typeToString(typeF64()), "f64") == 0);
}

static void test_primitive_equality(void) {
  assert(typesEqual(typeUnit(), typeUnit()));
  assert(typesEqual(typeBool(), typeBool()));
  assert(typesEqual(typeString(), typeString()));
  assert(typesEqual(typeF64(), typeF64()));

  assert(!typesEqual(typeBool(), typeF64()));
  assert(!typesEqual(typeString(), typeUnit()));

  assert(!typesEqual(NULL, typeBool()));
  assert(!typesEqual(typeBool(), NULL));
}

static void test_struct_equality_is_nominal(void) {
  Token pointName = tokenFromCString("Point");
  Token otherPointName =
      tokenFromCString("Point"); // same text, different Token
  Token vectorName = tokenFromCString("Vector");

  UninternedTypeMember pointFields[] = {
      {tokenFromCString("x"), typeF64()},
      {tokenFromCString("y"), typeF64()},
  };

  UninternedTypeMember vectorLikeFields[] = {
      {tokenFromCString("magnitude"), typeF64()},
  };

  Type *point = typeStruct(pointName, pointFields, 2);
  Type *pointAgain = typeStruct(otherPointName, vectorLikeFields, 1);
  Type *vector = typeStruct(vectorName, pointFields, 2);

  assert(typesEqual(point, pointAgain)); // same name -> equal, fields ignored
  assert(!typesEqual(point, vector));    // different name -> not equal
}

static void test_function_equality_is_structural(void) {
  Type *f64ToF64Params[] = {typeF64()};
  Type *f64ToF64 = typeFunction(f64ToF64Params, 1, typeF64());

  Type *f64ToF64AgainParams[] = {typeF64()};
  Type *f64ToF64Again = typeFunction(f64ToF64AgainParams, 1, typeF64());

  Type *f64ToStringParams[] = {typeF64()};
  Type *f64ToString = typeFunction(f64ToStringParams, 1, typeString());

  Type *twoParamsParams[] = {typeF64(), typeF64()};
  Type *twoParams = typeFunction(twoParamsParams, 2, typeF64());

  Type *zeroParams = typeFunction(NULL, 0, typeUnit());
  Type *zeroParamsAgain = typeFunction(NULL, 0, typeUnit());

  assert(typesEqual(f64ToF64, f64ToF64Again));     // same shape, diff pointers
  assert(!typesEqual(f64ToF64, f64ToString));      // different return
  assert(!typesEqual(f64ToF64, twoParams));        // different arity
  assert(typesEqual(zeroParams, zeroParamsAgain)); // both zero-arity
}

static void test_struct_field_lookup(void) {
  UninternedTypeMember fields[] = {
      {tokenFromCString("x"), typeF64()},
      {tokenFromCString("label"), typeString()},
  };
  Type *point = typeStruct(tokenFromCString("Point"), fields, 2);

  assert(typeStructFieldLookup(point, tokenFromCString("x")) == typeF64());
  assert(typeStructFieldLookup(point, tokenFromCString("label")) ==
         typeString());
  assert(typeStructFieldLookup(point, tokenFromCString("missing")) == NULL);

  assert(typeStructFieldLookup(typeF64(), tokenFromCString("x")) == NULL);
  assert(typeStructFieldLookup(NULL, tokenFromCString("x")) == NULL);
}

static void test_type_to_string(void) {
  assert(strcmp(typeToString(typeUnit()), "unit") == 0);
  assert(strcmp(typeToString(typeBool()), "bool") == 0);
  assert(strcmp(typeToString(typeString()), "string") == 0);
  assert(strcmp(typeToString(typeF64()), "f64") == 0);

  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  assert(strcmp(typeToString(point), "Point") == 0);

  Type *addParams[] = {typeF64(), typeF64()};
  Type *add = typeFunction(addParams, 2, typeF64());
  assert(strcmp(typeToString(add), "fun (f64, f64) => f64") == 0);

  // Nested function type
  Type *callbackParams[] = {typeF64()};
  Type *callback = typeFunction(callbackParams, 1, typeF64());
  Type *higherOrderParams[] = {callback, typeF64()};
  Type *higherOrder = typeFunction(higherOrderParams, 2, typeF64());
  assert(strcmp(typeToString(higherOrder),
                "fun (fun (f64) => f64, f64) => f64") == 0);
}

static void test_list_equality_is_structural(void) {
  Type *f64Array = typeList(typeF64());
  Type *f64ArrayAgain = typeList(typeF64());
  Type *stringArray = typeList(typeString());

  assert(typesEqual(f64Array, f64ArrayAgain)); // same element type
  assert(!typesEqual(f64Array, stringArray));  // different element type
  assert(!typesEqual(f64Array, typeF64()));    // not even the same kind

  // Multidimensional: array-of-array-of-f64 recurses correctly.
  Type *matrix = typeList(typeList(typeF64()));
  Type *matrixAgain = typeList(typeList(typeF64()));
  Type *notAMatrix = typeList(typeList(typeString()));
  assert(typesEqual(matrix, matrixAgain));
  assert(!typesEqual(matrix, notAMatrix));

  // The empty-array case: no element to infer from yet.
  Type *emptyArray = typeList(NULL);
  Type *emptyArrayAgain = typeList(NULL);
  assert(typesEqual(emptyArray, emptyArrayAgain));
  assert(!typesEqual(emptyArray, f64Array));
}

static void test_list_to_string(void) {
  assert(strcmp(typeToString(typeList(typeF64())), "[f64]") == 0);
  assert(strcmp(typeToString(typeList(typeList(typeF64()))), "[[f64]]") == 0);
  assert(strcmp(typeToString(typeList(NULL)), "[<unknown>]") == 0);
}

static Type *lengthParam(const char *name, int index, bool isOpaque) {
  Type *param = typeGenericParam(tokenFromCString(name), index, isOpaque);
  param->as.genericParam.isLength = true;
  return param;
}

static void test_fixed_array_equality_needs_same_length(void) {
  Type *three = typeArray(typeF64(), 3);
  Type *threeAgain = typeArray(typeF64(), 3);
  Type *four = typeArray(typeF64(), 4);
  Type *strings = typeArray(typeString(), 3);

  assert(typesEqual(three, threeAgain));
  assert(!typesEqual(three, four));
  assert(!typesEqual(three, strings));
  assert(!typesEqual(three, typeList(typeF64())));
  assert(typeAccepts(three, threeAgain));
  assert(!typeAccepts(three, four));
  assert(!typeAccepts(three, typeList(typeF64())));
  assert(!typeAccepts(typeList(typeF64()), three));
}

static void test_fixed_array_to_string(void) {
  Type *n = lengthParam("N", 0, false);

  assert(strcmp(typeToString(typeArray(typeF64(), 3)), "[f64; 3]") == 0);
  assert(strcmp(typeToString(typeArray(typeArray(typeF64(), 2), 0)),
                "[[f64; 2]; 0]") == 0);
  assert(strcmp(typeToString(typeArrayOfParam(typeF64(), n)), "[f64; N]") == 0);
}

static void test_length_parameters_are_filled_from_arguments(void) {
  Type *t = typeGenericParam(tokenFromCString("T"), 0, false);
  Type *n = typeArrayOfParam(t, lengthParam("N", 1, false));
  Type *m = typeArrayOfParam(t, lengthParam("M", 5, false));

  assert(typeGenericParamCount(n) == 2);
  assert(typeGenericParamCount(m) == 6);

  Type *bindings[6] = {0};

  typeBindGenericParams(n, typeArray(typeF64(), 3), bindings, 6);
  typeBindGenericParams(m, typeArray(typeF64(), 5), bindings, 6);

  assert(typesEqual(typeSubstituteGenericParams(n, bindings, 6),
                    typeArray(typeF64(), 3)));
  assert(typesEqual(typeSubstituteGenericParams(m, bindings, 6),
                    typeArray(typeF64(), 5)));

  // The first argument that fills a length wins
  typeBindGenericParams(n, typeArray(typeF64(), 9), bindings, 6);
  assert(typesEqual(typeSubstituteGenericParams(n, bindings, 6),
                    typeArray(typeF64(), 3)));
}

static void test_an_unfilled_length_accepts_any_length(void) {
  Type *anyLength = typeArrayOfParam(typeF64(), lengthParam("N", 0, false));

  assert(typeAccepts(anyLength, typeArray(typeF64(), 0)));
  assert(typeAccepts(anyLength, typeArray(typeF64(), 7)));
  assert(!typeAccepts(anyLength, typeList(typeF64())));
  assert(!typeAccepts(anyLength, typeArray(typeString(), 7)));
}

static void test_a_fixed_length_parameter_only_matches_itself(void) {
  Type *n = lengthParam("N", 0, true);
  Type *m = lengthParam("M", 1, true);
  Type *ofN = typeArrayOfParam(typeF64(), n);
  Type *ofM = typeArrayOfParam(typeF64(), m);

  assert(typesEqual(ofN, typeArrayOfParam(typeF64(), n)));
  assert(typeAccepts(ofN, typeArrayOfParam(typeF64(), n)));
  assert(!typesEqual(ofN, ofM));
  assert(!typeAccepts(ofN, ofM));
  assert(!typeAccepts(ofN, typeArray(typeF64(), 0)));
  assert(!typeAccepts(typeArray(typeF64(), 0), ofN));
  assert(typeGenericParamCount(ofN) == 0);

  // A callee's length can be filled with the caller's
  Type *callee = typeArrayOfParam(typeF64(), lengthParam("K", 0, false));
  Type *bindings[1] = {0};

  typeBindGenericParams(callee, ofM, bindings, 1);
  assert(typesEqual(typeSubstituteGenericParams(callee, bindings, 1), ofM));
}

static void test_opaque_parameters_are_found_inside_types(void) {
  Type *own = typeGenericParam(tokenFromCString("T"), 0, true);
  Type *callee = typeGenericParam(tokenFromCString("T"), 0, false);

  assert(typeHasOpaqueGenericParam(own));
  assert(!typeHasOpaqueGenericParam(callee));
  assert(!typeHasOpaqueGenericParam(typeNumber(NUMBER_KIND_I64)));
  assert(!typeHasOpaqueGenericParam(NULL));

  assert(typeHasOpaqueGenericParam(typeList(own)));
  assert(!typeHasOpaqueGenericParam(typeList(callee)));
  assert(typeHasOpaqueGenericParam(typeArray(own, 2)));

  Type *ownLength = lengthParam("N", 0, true);

  assert(typeHasOpaqueGenericParam(typeArrayOfParam(typeF64(), ownLength)));
  assert(!typeHasOpaqueGenericParam(
      typeArrayOfParam(typeF64(), lengthParam("N", 0, false))));

  Type *items[2] = {typeString(), typeList(own)};

  assert(typeHasOpaqueGenericParam(typeTuple(items, 2)));
}

static void test_struct_method_lookup(void) {
  Type *f64ToF64Params[] = {typeF64()};
  Type *deposit = typeFunction(f64ToF64Params, 1, typeF64());

  Type *accountParams[] = {typeF64()};
  Type *newAccount = typeFunction(
      accountParams, 1, typeStruct(tokenFromCString("Account"), NULL, 0));

  UninternedTypeMember fields[] = {{tokenFromCString("balance"), typeF64()}};

  Type *accountStruct = typeStruct(tokenFromCString("Account"), fields, 1);
  typeStructAddStaticMethod(accountStruct, tokenFromCString("new"), newAccount,
                            /*isPublic=*/true);
  typeStructAddInstanceMethod(accountStruct, tokenFromCString("deposit"),
                              deposit, /*isPublic=*/true);

  // Instance methods and static methods live in separate lookups --
  // a static method isn't found via the instance lookup and vice versa.
  assert(typeStructInstanceMethodLookup(
             accountStruct, tokenFromCString("deposit")) == deposit);
  assert(typeStructInstanceMethodLookup(accountStruct,
                                        tokenFromCString("new")) == NULL);
  assert(typeStructStaticMethodLookup(accountStruct, tokenFromCString("new")) ==
         newAccount);
  assert(typeStructStaticMethodLookup(accountStruct,
                                      tokenFromCString("deposit")) == NULL);

  // Fields stay in their own lookup, unaffected by methods existing now.
  assert(typeStructFieldLookup(accountStruct, tokenFromCString("balance")) ==
         typeF64());
  assert(typeStructFieldLookup(accountStruct, tokenFromCString("deposit")) ==
         NULL);

  // Non-struct types and NULL still return NULL, not crash, for both new
  // lookups too.
  assert(typeStructInstanceMethodLookup(typeF64(), tokenFromCString("x")) ==
         NULL);
  assert(typeStructStaticMethodLookup(NULL, tokenFromCString("x")) == NULL);
}

static void test_incremental_struct_construction(void) {
  // The self-referential case: struct Node { var next: Node; } --
  // register the placeholder first, then set fields onto the *same*
  // pointer, so the field's own type (Node) is the real, complete one.
  Type *node = typeStruct(tokenFromCString("Node"), NULL, 0);
  UninternedTypeMember fields[] = {{tokenFromCString("next"), node}};
  typeStructSetFields(node, fields, 1);

  assert(node->as.struct_.fieldCount == 1);
  assert(typeStructFieldLookup(node, tokenFromCString("next")) == node);
}

static void test_incremental_struct_methods_across_multiple_calls(void) {
  // Simulates multiple impl blocks contributing methods to the same
  // struct one at a time, in any order.
  Type *counter = typeStruct(tokenFromCString("Counter"), NULL, 0);

  Type *newType = typeFunction(NULL, 0, counter);
  typeStructAddStaticMethod(counter, tokenFromCString("new"), newType,
                            /*isPublic=*/true);

  Type *getType = typeFunction(NULL, 0, typeF64());
  typeStructAddInstanceMethod(counter, tokenFromCString("get"), getType,
                              /*isPublic=*/true);

  Type *incParams[] = {typeF64()};
  Type *incType = typeFunction(incParams, 1, typeUnit());
  typeStructAddInstanceMethod(counter, tokenFromCString("increment"), incType,
                              /*isPublic=*/false);

  assert(typeStructStaticMethodLookup(counter, tokenFromCString("new")) ==
         newType);
  assert(typeStructInstanceMethodLookup(counter, tokenFromCString("get")) ==
         getType);
  assert(typeStructInstanceMethodLookup(
             counter, tokenFromCString("increment")) == incType);
  // Adding instance methods didn't disturb the static one, or vice versa.
  assert(typeStructStaticMethodLookup(counter, tokenFromCString("get")) ==
         NULL);
  assert(typeStructInstanceMethodLookup(counter, tokenFromCString("new")) ==
         NULL);
  // Visibility travels with the right method, not just whichever was
  // added most recently.
  assert(typeStructStaticMethodIsPublic(counter, tokenFromCString("new")));
  assert(typeStructInstanceMethodIsPublic(counter, tokenFromCString("get")));
  assert(!typeStructInstanceMethodIsPublic(counter,
                                           tokenFromCString("increment")));
}

static void test_struct_trait_method_lookup_is_separate_from_instance(void) {
  // Methods from `impl Trait for X` land in a different array than
  // `impl X` methods, so coherence checking can tell which impl block a
  // method came from -- see typeStructAddTraitMethod's doc comment.
  // Also split by hasSelf, same as the struct's own static/instance
  // methods, so a static trait method (e.g. Default.default()) can't be
  // called as if it were an instance method or vice versa.
  Type *accountStruct = typeStruct(tokenFromCString("Account"), NULL, 0);

  Type *toStringType = typeFunction(NULL, 0, typeString());
  typeStructAddTraitMethod(accountStruct, (InternedName){0},
                           tokenFromCString("to_string"), toStringType,
                           /*hasSelf=*/true);

  Type *defaultType = typeFunction(NULL, 0, typeF64());
  typeStructAddTraitMethod(accountStruct, (InternedName){0},
                           tokenFromCString("default"), defaultType,
                           /*hasSelf=*/false);

  assert(typeStructTraitInstanceMethodLookup(
             accountStruct, tokenFromCString("to_string")) == toStringType);
  assert(typeStructTraitStaticMethodLookup(
             accountStruct, tokenFromCString("default")) == defaultType);

  // Not visible via the plain instance-method lookup.
  assert(typeStructInstanceMethodLookup(accountStruct,
                                        tokenFromCString("to_string")) == NULL);

  // Not visible via the other trait-method category.
  assert(typeStructTraitStaticMethodLookup(
             accountStruct, tokenFromCString("to_string")) == NULL);

  assert(typeStructTraitInstanceMethodLookup(
             accountStruct, tokenFromCString("default")) == NULL);
  assert(typeStructTraitInstanceMethodLookup(
             typeF64(), tokenFromCString("to_string")) == NULL);
  assert(typeStructTraitInstanceMethodLookup(
             NULL, tokenFromCString("to_string")) == NULL);
}

static void test_struct_trait_coherence_bookkeeping(void) {
  Token displayName = tokenFromCString("Display");
  Token eqName = tokenFromCString("Eq");
  InternedName display = internTokenName(displayName);
  InternedName eq = internTokenName(eqName);

  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);

  assert(!typeStructImplementsTrait(point, display));
  assert(!typeStructImplementsTrait(point, eq));

  typeStructMarkTraitImplemented(point, display);

  assert(typeStructImplementsTrait(point, display));
  assert(!typeStructImplementsTrait(point, eq)); // only Display so far

  typeStructMarkTraitImplemented(point, eq);

  assert(typeStructImplementsTrait(point, display));
  assert(typeStructImplementsTrait(point, eq));

  assert(!typeStructImplementsTrait(NULL, display));
  assert(!typeStructImplementsTrait(typeF64(), display));
}

static void test_trait_construction_and_method_lookup(void) {
  UninternedTypeMember instanceMethods[] = {
      {tokenFromCString("to_string"), typeFunction(NULL, 0, typeString())},
  };
  UninternedTypeMember staticMethods[] = {
      {tokenFromCString("default"),
       typeFunction(NULL, 0, typeSelfPlaceholder())},
  };
  Type *display = typeTrait(tokenFromCString("Display"), staticMethods, 1,
                            instanceMethods, 1);

  assert(display->kind == TYPE_TRAIT);
  assert(strcmp(typeToString(display), "Display") == 0);

  Type *found =
      typeTraitInstanceMethodLookup(display, tokenFromCString("to_string"));
  assert(found != NULL);
  assert(typesEqual(found, typeFunction(NULL, 0, typeString())));
  assert(typeTraitInstanceMethodLookup(display, tokenFromCString("missing")) ==
         NULL);
  // Static and instance methods live in separate lookups, same as structs.
  assert(typeTraitInstanceMethodLookup(display, tokenFromCString("default")) ==
         NULL);
  assert(typeTraitStaticMethodLookup(display, tokenFromCString("default")) !=
         NULL);
  assert(typeTraitStaticMethodLookup(display, tokenFromCString("to_string")) ==
         NULL);

  assert(typeTraitInstanceMethodCount(display) == 1);
  TypeMember first = typeTraitInstanceMethodAt(display, 0);
  assert(internedNameEqualsToken(first.name, tokenFromCString("to_string")));
  assert(typeTraitStaticMethodCount(display) == 1);

  // Non-trait types and NULL are safe no-ops, same as the struct lookups.
  assert(typeTraitInstanceMethodLookup(typeF64(),
                                       tokenFromCString("to_string")) == NULL);
  assert(typeTraitInstanceMethodLookup(NULL, tokenFromCString("to_string")) ==
         NULL);
}

static void test_trait_equality_is_nominal(void) {
  Type *displayA = typeTrait(tokenFromCString("Display"), NULL, 0, NULL, 0);
  Type *displayB = typeTrait(tokenFromCString("Display"), NULL, 0, NULL, 0);
  Type *eq = typeTrait(tokenFromCString("Eq"), NULL, 0, NULL, 0);

  assert(typesEqual(displayA, displayB)); // same name -> equal
  assert(!typesEqual(displayA, eq));
  assert(!typesEqual(displayA, typeF64())); // different kind entirely
}

static void test_trait_supertrait_and_unresolved_flag(void) {
  Type *eq = typeTrait(tokenFromCString("Eq"), NULL, 0, NULL, 0);
  Type *ord = typeTrait(tokenFromCString("Ord"), NULL, 0, NULL, 0);

  assert(!ord->as.trait_.hasSupertrait);

  typeTraitSetSupertrait(ord, eq->as.trait_.name);

  assert(ord->as.trait_.hasSupertrait);
  assert(internedNamesEqual(ord->as.trait_.supertraitName, eq->as.trait_.name));

  assert(!typeTraitHasUnresolvedMembers(ord));
  typeTraitMarkUnresolvedMembers(ord);
  assert(typeTraitHasUnresolvedMembers(ord));

  assert(!typeTraitHasUnresolvedMembers(NULL));
  assert(!typeTraitHasUnresolvedMembers(typeF64()));
}

static void test_self_placeholder_is_singleton_and_always_equal(void) {
  assert(typeSelfPlaceholder() == typeSelfPlaceholder());
  assert(typeSelfPlaceholder()->kind == TYPE_SELF);
  assert(strcmp(typeToString(typeSelfPlaceholder()), "Self") == 0);
  // Self is a placeholder, not a concrete type -- typesEqual treats every
  // occurrence of it as interchangeable, same as the other primitives.
  assert(typesEqual(typeSelfPlaceholder(), typeSelfPlaceholder()));
}

static void test_substitute_self_replaces_placeholder(void) {
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);

  // Bare Self.
  assert(typeSubstituteSelf(typeSelfPlaceholder(), point) == point);

  // Self doesn't appear -- the exact same pointer comes back, unchanged.
  assert(typeSubstituteSelf(typeF64(), point) == typeF64());
  assert(typeSubstituteSelf(point, point) == point);

  // Self as a parameter: fun (Self) => bool
  Type *selfParams[] = {typeSelfPlaceholder()};
  Type *equalsSig = typeFunction(selfParams, 1, typeBool());
  Type *substituted = typeSubstituteSelf(equalsSig, point);
  assert(substituted != equalsSig); // rebuilt, since it did contain Self
  assert(substituted->kind == TYPE_FN);
  assert(substituted->as.function.paramTypes[0] == point);
  assert(substituted->as.function.returnType == typeBool());

  // Self as a return type: fun () => Self
  Type *defaultSig = typeFunction(NULL, 0, typeSelfPlaceholder());
  Type *substitutedDefault = typeSubstituteSelf(defaultSig, point);
  assert(substitutedDefault->as.function.returnType == point);

  // Self nested inside an array element type: [Self]
  Type *selfArray = typeList(typeSelfPlaceholder());
  Type *substitutedArray = typeSubstituteSelf(selfArray, point);
  assert(substitutedArray->as.list.elementType == point);

  // A signature with no Self anywhere comes back as the identical pointer,
  // not a needless rebuild.
  Type *plainParams[] = {typeF64()};
  Type *plainSig = typeFunction(plainParams, 1, typeBool());
  assert(typeSubstituteSelf(plainSig, point) == plainSig);
}

static void test_interned_name_round_trips_through_a_token(void) {
  Token point = tokenFromCString("Point");
  InternedName name = internTokenName(point);
  Token back = internedNameToToken(name);

  assert(back.type == TOKEN_IDENTIFIER);
  assert(tokensEqual(&point, &back));
}

static void test_never_fits_every_type_and_nothing_fits_never(void) {
  assert(typeNever() == typeNever());
  assert(typesEqual(typeNever(), typeNever()));
  assert(!typesEqual(typeNever(), typeUnit()));
  assert(strcmp(typeToString(typeNever()), "never") == 0);
  assert(typeAccepts(typeF64(), typeNever()));
  assert(typeAccepts(typeString(), typeNever()));
  assert(typeAccepts(typeList(typeF64()), typeNever()));
  assert(typeAccepts(typeNever(), typeNever()));
  assert(!typeAccepts(typeNever(), typeUnit()));
  assert(!typeAccepts(typeNever(), typeF64()));
}

int main(void) {
  test_primitives_are_singletons();
  test_never_fits_every_type_and_nothing_fits_never();
  test_number_types_are_per_kind_singletons();
  test_type_is_number();
  test_numbers_type_to_string();
  test_primitive_equality();
  test_struct_equality_is_nominal();
  test_function_equality_is_structural();
  test_struct_field_lookup();
  test_struct_method_lookup();
  test_incremental_struct_construction();
  test_incremental_struct_methods_across_multiple_calls();
  test_fixed_array_equality_needs_same_length();
  test_fixed_array_to_string();
  test_length_parameters_are_filled_from_arguments();
  test_an_unfilled_length_accepts_any_length();
  test_a_fixed_length_parameter_only_matches_itself();
  test_opaque_parameters_are_found_inside_types();
  test_type_to_string();
  test_list_equality_is_structural();
  test_list_to_string();
  test_struct_trait_method_lookup_is_separate_from_instance();
  test_struct_trait_coherence_bookkeeping();
  test_trait_construction_and_method_lookup();
  test_trait_equality_is_nominal();
  test_trait_supertrait_and_unresolved_flag();
  test_self_placeholder_is_singleton_and_always_equal();
  test_substitute_self_replaces_placeholder();

  typesFreeAll();

  test_interned_name_round_trips_through_a_token();
  return 0;
}
