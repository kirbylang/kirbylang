#include <assert.h>
#include <signal.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <sys/wait.h>
#include <unistd.h>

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

static void test_structs_with_the_same_fields_are_different_types(void) {
  UninternedTypeMember fields[] = {
      {tokenFromCString("x"), typeF64()},
      {tokenFromCString("y"), typeF64()},
  };

  Type *point = typeStruct(tokenFromCString("Point"), fields, 2);
  Type *vector = typeStruct(tokenFromCString("Vector"), fields, 2);

  assert(typesEqual(point, point));
  assert(!typesEqual(point, vector));
}

static void test_structs_with_the_same_name_are_different_types(void) {
  Type *mapPoint = typeStruct(tokenFromCString("Point"), NULL, 0);
  Type *scorePoint = typeStruct(tokenFromCString("Point"), NULL, 0);

  assert(!typesEqual(mapPoint, scorePoint));
  assert(!typeAccepts(mapPoint, scorePoint));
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
  typeDeclaredAddStaticMethod(accountStruct, tokenFromCString("new"),
                              newAccount,
                              /*isPublic=*/true);
  typeDeclaredAddInstanceMethod(accountStruct, tokenFromCString("deposit"),
                                deposit, /*isPublic=*/true);

  // Instance methods and static methods live in separate lookups --
  // a static method isn't found via the instance lookup and vice versa.
  assert(typeDeclaredInstanceMethodLookup(
             accountStruct, tokenFromCString("deposit")) == deposit);
  assert(typeDeclaredInstanceMethodLookup(accountStruct,
                                          tokenFromCString("new")) == NULL);
  assert(typeDeclaredStaticMethodLookup(accountStruct,
                                        tokenFromCString("new")) == newAccount);
  assert(typeDeclaredStaticMethodLookup(accountStruct,
                                        tokenFromCString("deposit")) == NULL);

  // Fields stay in their own lookup, unaffected by methods existing now.
  assert(typeStructFieldLookup(accountStruct, tokenFromCString("balance")) ==
         typeF64());
  assert(typeStructFieldLookup(accountStruct, tokenFromCString("deposit")) ==
         NULL);

  // Non-struct types and NULL still return NULL, not crash, for both new
  // lookups too.
  assert(typeDeclaredInstanceMethodLookup(typeF64(), tokenFromCString("x")) ==
         NULL);
  assert(typeDeclaredStaticMethodLookup(NULL, tokenFromCString("x")) == NULL);
}

static void test_incremental_struct_construction(void) {
  // The self-referential case: struct Node { var next: Node; } --
  // register the placeholder first, then set fields onto the *same*
  // pointer, so the field's own type (Node) is the real, complete one.
  Type *node = typeStruct(tokenFromCString("Node"), NULL, 0);
  UninternedTypeMember fields[] = {{tokenFromCString("next"), node}};
  typeStructSetFields(node, fields, 1);

  assert(typeStructData(node)->fieldCount == 1);
  assert(typeStructFieldLookup(node, tokenFromCString("next")) == node);
}

static void test_incremental_struct_methods_across_multiple_calls(void) {
  // Simulates multiple impl blocks contributing methods to the same
  // struct one at a time, in any order.
  Type *counter = typeStruct(tokenFromCString("Counter"), NULL, 0);

  Type *newType = typeFunction(NULL, 0, counter);
  typeDeclaredAddStaticMethod(counter, tokenFromCString("new"), newType,
                              /*isPublic=*/true);

  Type *getType = typeFunction(NULL, 0, typeF64());
  typeDeclaredAddInstanceMethod(counter, tokenFromCString("get"), getType,
                                /*isPublic=*/true);

  Type *incParams[] = {typeF64()};
  Type *incType = typeFunction(incParams, 1, typeUnit());
  typeDeclaredAddInstanceMethod(counter, tokenFromCString("increment"), incType,
                                /*isPublic=*/false);

  assert(typeDeclaredStaticMethodLookup(counter, tokenFromCString("new")) ==
         newType);
  assert(typeDeclaredInstanceMethodLookup(counter, tokenFromCString("get")) ==
         getType);
  assert(typeDeclaredInstanceMethodLookup(
             counter, tokenFromCString("increment")) == incType);
  // Adding instance methods didn't disturb the static one, or vice versa.
  assert(typeDeclaredStaticMethodLookup(counter, tokenFromCString("get")) ==
         NULL);
  assert(typeDeclaredInstanceMethodLookup(counter, tokenFromCString("new")) ==
         NULL);
  // Visibility travels with the right method, not just whichever was
  // added most recently.
  assert(typeDeclaredStaticMethodIsPublic(counter, tokenFromCString("new")));
  assert(typeDeclaredInstanceMethodIsPublic(counter, tokenFromCString("get")));
  assert(!typeDeclaredInstanceMethodIsPublic(counter,
                                             tokenFromCString("increment")));
}

static void test_struct_trait_method_lookup_is_separate_from_instance(void) {
  // Methods from `impl Trait for X` land in a different array than
  // `impl X` methods, so coherence checking can tell which impl block a
  // method came from -- see typeDeclaredAddTraitMethod's doc comment.
  // Also split by hasSelf, same as the struct's own static/instance
  // methods, so a static trait method (e.g. Default.default()) can't be
  // called as if it were an instance method or vice versa.
  Type *accountStruct = typeStruct(tokenFromCString("Account"), NULL, 0);

  Type *toStringType = typeFunction(NULL, 0, typeString());
  typeDeclaredAddTraitMethod(accountStruct, (InternedName){0},
                             tokenFromCString("to_string"), toStringType,
                             /*hasSelf=*/true);

  Type *defaultType = typeFunction(NULL, 0, typeF64());
  typeDeclaredAddTraitMethod(accountStruct, (InternedName){0},
                             tokenFromCString("default"), defaultType,
                             /*hasSelf=*/false);

  assert(typeDeclaredTraitInstanceMethodLookup(
             accountStruct, tokenFromCString("to_string")) == toStringType);
  assert(typeDeclaredTraitStaticMethodLookup(
             accountStruct, tokenFromCString("default")) == defaultType);

  // Not visible via the plain instance-method lookup.
  assert(typeDeclaredInstanceMethodLookup(
             accountStruct, tokenFromCString("to_string")) == NULL);

  // Not visible via the other trait-method category.
  assert(typeDeclaredTraitStaticMethodLookup(
             accountStruct, tokenFromCString("to_string")) == NULL);

  assert(typeDeclaredTraitInstanceMethodLookup(
             accountStruct, tokenFromCString("default")) == NULL);
  assert(typeDeclaredTraitInstanceMethodLookup(
             typeF64(), tokenFromCString("to_string")) == NULL);
  assert(typeDeclaredTraitInstanceMethodLookup(
             NULL, tokenFromCString("to_string")) == NULL);
}

static void test_struct_trait_coherence_bookkeeping(void) {
  Token displayName = tokenFromCString("Display");
  Token eqName = tokenFromCString("Eq");
  InternedName display = internTokenName(displayName);
  InternedName eq = internTokenName(eqName);

  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);

  assert(!typeDeclaredImplementsTrait(point, display));
  assert(!typeDeclaredImplementsTrait(point, eq));

  typeDeclaredMarkTraitImplemented(point, display);

  assert(typeDeclaredImplementsTrait(point, display));
  assert(!typeDeclaredImplementsTrait(point, eq)); // only Display so far

  typeDeclaredMarkTraitImplemented(point, eq);

  assert(typeDeclaredImplementsTrait(point, display));
  assert(typeDeclaredImplementsTrait(point, eq));

  assert(!typeDeclaredImplementsTrait(NULL, display));
  assert(!typeDeclaredImplementsTrait(typeF64(), display));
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

static void test_a_trait_is_equal_only_to_itself(void) {
  Type *display = typeTrait(tokenFromCString("Display"), NULL, 0, NULL, 0);
  Type *eq = typeTrait(tokenFromCString("Eq"), NULL, 0, NULL, 0);

  assert(typesEqual(display, display));
  assert(!typesEqual(display, eq));
  assert(!typesEqual(display, typeF64()));
}

static void test_traits_with_the_same_name_are_different_types(void) {
  Type *display = typeTrait(tokenFromCString("Display"), NULL, 0, NULL, 0);
  Type *otherDisplay = typeTrait(tokenFromCString("Display"), NULL, 0, NULL, 0);

  assert(!typesEqual(display, otherDisplay));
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

static void test_text_of_an_interned_name_stays_in_place(void) {
  InternedName point = internTokenName(tokenFromCString("Point"));
  const char *before = internedNameChars(point);

  for (int i = 0; i < 2000; i++) {
    char text[32];
    snprintf(text, sizeof text, "field_%d", i);
    internTokenName(tokenFromCString(text));
  }

  InternedName again = internTokenName(tokenFromCString("Point"));

  assert(internedNamesEqual(point, again));
  assert(internedNameChars(again) == before);
  assert(memcmp(before, "Point", 5) == 0);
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

static Type *makeColor(void) {
  Token variants[] = {tokenFromCString("Red"), tokenFromCString("Green")};
  return typeEnum(tokenFromCString("Color"), variants, 2);
}

static void test_enum_is_its_own_kind(void) {
  Type *color = makeColor();
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);

  assert(color->kind == TYPE_ENUM);
  assert(point->kind == TYPE_STRUCT);

  assert(typeIsEnum(color));
  assert(!typeIsEnum(point));
  assert(!typeIsEnum(typeF64()));
  assert(!typeIsEnum(NULL));

  assert(typeIsDeclared(color));
  assert(typeIsDeclared(point));
  assert(!typeIsDeclared(typeF64()));
  assert(!typeIsDeclared(NULL));

  InternedName name = typeDeclaredName(color);
  assert(name.length == 5 && memcmp(internedNameChars(name), "Color", 5) == 0);

  assert(typeDeclaration(color) == color);
  assert(typeDeclaration(point) == point);

  // An enum has no fields and no type parameters
  assert(typeStructFieldLookup(color, tokenFromCString("Red")) == NULL);
  assert(!typeStructIsGeneric(color));
  assert(typeDeclaredGenericParamCount(color) == 0);
  assert(typeDeclaredGenericParamCount(NULL) == 0);
}

static void test_enum_variants(void) {
  Type *color = makeColor();

  assert(typeEnumVariantIndex(color, tokenFromCString("Red")) == 0);
  assert(typeEnumVariantIndex(color, tokenFromCString("Green")) == 1);
  assert(typeEnumVariantIndex(color, tokenFromCString("Blue")) == -1);
  assert(typeEnumHasVariant(color, tokenFromCString("Green")));
  assert(!typeEnumHasVariant(color, tokenFromCString("Blue")));

  // A struct has no variants, even one named like a variant
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  assert(typeEnumVariantIndex(point, tokenFromCString("Red")) == -1);
  assert(!typeEnumHasValues(color));
}

static void test_enums_with_the_same_name_are_different_types(void) {
  Type *color = makeColor();
  Type *otherColor = makeColor();

  assert(!typesEqual(color, otherColor));
  assert(!typeAccepts(color, otherColor));
}

static void test_an_enum_is_equal_only_to_itself(void) {
  Type *color = makeColor();
  Token shades[] = {tokenFromCString("Dark")};
  Type *shade = typeEnum(tokenFromCString("Shade"), shades, 1);
  Type *colorStruct = typeStruct(tokenFromCString("Color"), NULL, 0);

  assert(typesEqual(color, color));
  assert(!typesEqual(color, shade));
  assert(!typesEqual(color, colorStruct)); // a struct is not an enum

  assert(strcmp(typeToString(color), "Color") == 0);
  assert(strcmp(typeToString(shade), "Shade") == 0);
}

static void test_enum_method_lookup(void) {
  Type *color = makeColor();
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);

  Type *noParams[] = {NULL};
  Type *first = typeFunction(noParams, 0, typeF64());
  Type *make = typeFunction(noParams, 0, color);

  typeDeclaredAddInstanceMethod(color, tokenFromCString("first"), first,
                                /*isPublic=*/false);
  typeDeclaredAddStaticMethod(color, tokenFromCString("make"), make,
                              /*isPublic=*/true);

  assert(typeDeclaredInstanceMethodLookup(color, tokenFromCString("first")) ==
         first);
  assert(typeDeclaredInstanceMethodLookup(color, tokenFromCString("make")) ==
         NULL);
  assert(typeDeclaredStaticMethodLookup(color, tokenFromCString("make")) ==
         make);
  assert(typeDeclaredStaticMethodLookup(color, tokenFromCString("first")) ==
         NULL);

  assert(!typeDeclaredInstanceMethodIsPublic(color, tokenFromCString("first")));
  assert(typeDeclaredStaticMethodIsPublic(color, tokenFromCString("make")));

  // The methods belong to the enum, not to a struct with the same name
  assert(typeDeclaredInstanceMethodLookup(point, tokenFromCString("first")) ==
         NULL);
}

static void test_enum_trait_bookkeeping(void) {
  InternedName display = internTokenName(tokenFromCString("Display"));
  InternedName source = internTokenName(tokenFromCString("Source"));
  Type *color = makeColor();

  assert(!typeDeclaredImplementsTrait(color, display));
  assert(typeDeclaredTraitImplCount(color, display) == 0);

  typeDeclaredMarkTraitImplemented(color, display);

  assert(typeDeclaredImplementsTrait(color, display));
  assert(!typeDeclaredImplementsTrait(color, source));
  assert(typeDeclaredTraitImplCount(color, display) == 1);

  // An enum can implement a trait once for each set of arguments
  Type *asI64[] = {typeNumber(NUMBER_KIND_I64)};
  Type *asString[] = {typeString()};
  typeDeclaredMarkTraitImplementedWithArgs(color, source, asI64);
  typeDeclaredMarkTraitImplementedWithArgs(color, source, asString);

  assert(typeDeclaredTraitImplCount(color, source) == 2);
  assert(typeDeclaredTraitImplArgsAt(color, source, 0, 1)[0] ==
         typeNumber(NUMBER_KIND_I64));
  assert(typeDeclaredTraitImplArgsAt(color, source, 1, 1)[0] == typeString());
  assert(typeDeclaredTraitImplArgs(color, display, 0) == NULL);

  Type *noParams[] = {NULL};
  Type *next = typeFunction(noParams, 0, typeNumber(NUMBER_KIND_I64));
  typeDeclaredAddTraitMethod(color, source, tokenFromCString("next"), next,
                             /*hasSelf=*/true);

  assert(typeDeclaredTraitInstanceMethodLookup(
             color, tokenFromCString("next")) == next);
  assert(typeDeclaredTraitStaticMethodLookup(color, tokenFromCString("next")) ==
         NULL);
  assert(typeDeclaredTraitMethodOf(color, source, tokenFromCString("next"),
                                   /*hasSelf=*/true) == next);
  assert(typeDeclaredTraitMethodOf(color, display, tokenFromCString("next"),
                                   /*hasSelf=*/true) == NULL);

  InternedName first, second;
  assert(typeDeclaredTraitInstanceMethodTraits(color, tokenFromCString("next"),
                                               &first, &second) == 1);
}

static void test_enum_unresolved_members_flag(void) {
  Type *color = makeColor();
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);

  assert(!typeDeclaredHasUnresolvedMembers(color));
  typeDeclaredMarkUnresolvedMembers(color);
  assert(typeDeclaredHasUnresolvedMembers(color));

  // Marking the enum leaves a struct alone
  assert(!typeDeclaredHasUnresolvedMembers(point));
  typeDeclaredMarkUnresolvedMembers(point);
  assert(typeDeclaredHasUnresolvedMembers(point));

  assert(!typeDeclaredHasUnresolvedMembers(NULL));
  assert(!typeDeclaredHasUnresolvedMembers(typeF64()));
}

// True if `check` stops the program with an abort
static bool stopsTheProgram(void (*check)(void)) {
  fflush(stdout);
  fflush(stderr);
  pid_t child = fork();
  assert(child >= 0);

  if (child == 0) {
    freopen("/dev/null", "w", stderr);
    check();
    _exit(0);
  }

  int status = 0;
  waitpid(child, &status, 0);
  return WIFSIGNALED(status) && WTERMSIG(status) == SIGABRT;
}

static void readEnumDataOfStruct(void) {
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  (void)typeEnumData(point)->variantCount;
}

static void readStructDataOfEnum(void) {
  (void)typeStructData(makeColor())->fieldCount;
}

static void readStructDataOfNumber(void) {
  (void)typeStructData(typeF64())->fieldCount;
}

static void readGenericsOfNumber(void) {
  (void)typeGenerics(typeF64())->genericParamCount;
}

static void test_struct_and_enum_hold_their_own_generic_part(void) {
  Type *color = makeColor();
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  const Type *constColor = color;

  assert(typeGenerics(color)->genericParamCount == 0);
  assert(typeGenerics(color)->typeArgCount == 0);
  assert(typeGenerics(color)->typeConstructor == NULL);

  typeGenerics(color)->genericParamCount = 2;
  assert(typeGenerics(constColor)->genericParamCount == 2);
  assert(typeGenerics(point)->genericParamCount == 0);

  assert(stopsTheProgram(readGenericsOfNumber));
}

static void test_type_data_is_read_through_the_kind(void) {
  Type *color = makeColor();
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  const Type *constColor = color;
  const Type *constPoint = point;

  assert(typeEnumData(color)->variantCount == 2);
  assert(typeEnumData(constColor)->variantCount == 2);
  assert(typeStructData(point)->fieldCount == 0);
  assert(typeStructData(constPoint)->fieldCount == 0);

  typeGenerics(point)->genericParamCount = 3;
  assert(typeDeclaredGenericParamCount(point) == 3);

  assert(stopsTheProgram(readEnumDataOfStruct));
  assert(stopsTheProgram(readStructDataOfEnum));
  assert(stopsTheProgram(readStructDataOfNumber));
}

// `enum Option[T]` with a variant that holds a `T`
static Type *makeOption(void) {
  Token variants[] = {tokenFromCString("None"), tokenFromCString("Some")};
  Type *option = typeEnum(tokenFromCString("Option"), variants, 2);
  typeDeclaredSetGenericParamCount(option, 1);
  return option;
}

static Type *optionOf(Type *option, Type *arg) {
  return typeEnumInstance(option, &arg, 1);
}

static void test_enum_instances_are_walked_like_struct_instances(void) {
  Type *option = makeOption();
  Type *param = typeGenericParam(tokenFromCString("T"), 0, false);
  Type *opaque = typeGenericParam(tokenFromCString("T"), 0, true);
  Type *second = typeGenericParam(tokenFromCString("U"), 2, false);
  Type *f64 = typeF64();

  assert(typeContainsNever(optionOf(option, typeNever())));
  assert(!typeContainsNever(optionOf(option, f64)));
  assert(typeContainsNever(optionOf(option, optionOf(option, typeNever()))));

  assert(typeFindGenericParam(optionOf(option, param), 0) == param);
  assert(typeFindGenericParam(optionOf(option, param), 1) == NULL);
  assert(typeFindGenericParam(optionOf(option, optionOf(option, param)), 0) ==
         param);

  assert(typeGenericParamCount(optionOf(option, f64)) == 0);
  assert(typeGenericParamCount(optionOf(option, param)) == 1);
  assert(typeGenericParamCount(optionOf(option, second)) == 3);

  assert(typeIsFullyKnown(optionOf(option, f64)));
  assert(!typeIsFullyKnown(optionOf(option, NULL)));
  assert(!typeIsFullyKnown(optionOf(option, optionOf(option, NULL))));

  assert(!typeHasOpaqueGenericParam(optionOf(option, param)));
  assert(typeHasOpaqueGenericParam(optionOf(option, opaque)));
  assert(typeHasOpaqueGenericParam(optionOf(option, optionOf(option, opaque))));

  Type *bindings[1] = {NULL};
  typeBindGenericParams(optionOf(option, param), optionOf(option, f64),
                        bindings, 1);
  assert(bindings[0] == f64);

  Type *other =
      typeEnum(tokenFromCString("Maybe"), (Token[]){tokenFromCString("A")}, 1);
  typeDeclaredSetGenericParamCount(other, 1);
  Type *unfilled[1] = {NULL};
  typeBindGenericParams(optionOf(option, param), optionOf(other, f64), unfilled,
                        1);
  assert(unfilled[0] == NULL);

  Type *filled[1] = {typeString()};
  Type *replaced =
      typeSubstituteGenericParams(optionOf(option, param), filled, 1);
  assert(typesEqual(replaced, optionOf(option, typeString())));
  assert(typeGenerics(replaced)->typeConstructor == option);
  assert(typeIsEnum(replaced));
}

static void test_enum_instances_compare_by_arguments(void) {
  Type *option = makeOption();
  Type *f64 = typeF64();

  assert(typesEqual(optionOf(option, f64), optionOf(option, f64)));
  assert(!typesEqual(optionOf(option, f64), optionOf(option, typeString())));
  assert(typeAccepts(optionOf(option, f64), optionOf(option, f64)));
  assert(!typeAccepts(optionOf(option, f64), optionOf(option, typeString())));
  assert(strcmp(typeToString(optionOf(option, f64)), "Option[f64]") == 0);
  assert(strcmp(typeToString(optionOf(option, optionOf(option, f64))),
                "Option[Option[f64]]") == 0);
}

static void test_instances_of_enums_with_the_same_name_are_different(void) {
  Type *option = optionOf(makeOption(), typeF64());
  Type *otherOption = optionOf(makeOption(), typeF64());

  assert(!typesEqual(option, otherOption));
  assert(!typeAccepts(option, otherOption));
}

static void test_type_parameters_are_not_bound_from_another_enum(void) {
  Type *option = makeOption();
  Type *pattern =
      optionOf(option, typeGenericParam(tokenFromCString("T"), 0, false));
  Type *bindings[1] = {NULL};

  typeBindGenericParams(pattern, optionOf(makeOption(), typeF64()), bindings,
                        1);
  assert(bindings[0] == NULL);

  typeBindGenericParams(pattern, optionOf(option, typeF64()), bindings, 1);
  assert(bindings[0] == typeF64());
}

static void test_enum_instance_gives_the_declarations_data(void) {
  Type *option = makeOption();
  Type *instance = optionOf(option, typeF64());

  assert(typeEnumData(instance)->variantCount == 2);
  assert(typeDeclaration(instance) == option);
  assert(typeDeclaredIsGeneric(option));
  assert(!typeDeclaredIsGeneric(instance));
  assert(
      internedNamesEqual(typeDeclaredName(instance), typeDeclaredName(option)));
}

static VariantValues *gOptionValues;

static Type *makeOptionHoldingT(Type **param) {
  Type *option = makeOption();
  *param = typeGenericParam(tokenFromCString("T"), 0, false);
  gOptionValues = (VariantValues *)calloc(2, sizeof(VariantValues));
  gOptionValues[1].count = 1;
  gOptionValues[1].types = (Type **)calloc(1, sizeof(Type *));
  gOptionValues[1].types[0] = *param;
  typeEnumSetVariantValues(option, gOptionValues);
  return option;
}

static void freeOptionValues(void) {
  free(gOptionValues[1].types);
  free(gOptionValues);
}

static void test_option_of_f64_holds_an_f64_in_some(void) {
  Type *param;
  Type *option = makeOptionHoldingT(&param);
  Type *optionOfF64 = optionOf(option, typeF64());

  const VariantValues *some =
      typeEnumVariantValues(optionOfF64, tokenFromCString("Some"));

  assert(some->count == 1);
  assert(some->types[0] == typeF64());
  freeOptionValues();
}

static void test_option_declaration_still_holds_its_type_parameter(void) {
  Type *param;
  Type *option = makeOptionHoldingT(&param);
  optionOf(option, typeF64());

  const VariantValues *some =
      typeEnumVariantValues(option, tokenFromCString("Some"));

  assert(some->types[0] == param);
  freeOptionValues();
}

static void test_option_of_f64_has_no_value_in_none(void) {
  Type *param;
  Type *option = makeOptionHoldingT(&param);
  Type *optionOfF64 = optionOf(option, typeF64());

  const VariantValues *none =
      typeEnumVariantValues(optionOfF64, tokenFromCString("None"));

  assert(none == NULL);
  freeOptionValues();
}

static void test_option_of_f64_reports_that_it_has_values(void) {
  Type *param;
  Type *option = makeOptionHoldingT(&param);
  Type *optionOfF64 = optionOf(option, typeF64());

  assert(typeEnumHasValues(optionOfF64));
  freeOptionValues();
}

static void test_option_of_option_holds_the_inner_option_in_some(void) {
  Type *param;
  Type *option = makeOptionHoldingT(&param);
  Type *optionOfOptionOfBool = optionOf(option, optionOf(option, typeBool()));

  const VariantValues *some =
      typeEnumVariantValues(optionOfOptionOfBool, tokenFromCString("Some"));

  assert(typesEqual(some->types[0], optionOf(option, typeBool())));
  freeOptionValues();
}

static void test_option_of_f64_values_found_by_position(void) {
  Type *param;
  Type *option = makeOptionHoldingT(&param);
  Type *optionOfF64 = optionOf(option, typeF64());

  const VariantValues *some = typeEnumVariantValuesAt(optionOfF64, 1);

  assert(some->count == 1);
  assert(some->types[0] == typeF64());
  freeOptionValues();
}

static void test_option_of_f64_has_zero_values_in_none_by_position(void) {
  Type *param;
  Type *option = makeOptionHoldingT(&param);
  Type *optionOfF64 = optionOf(option, typeF64());

  const VariantValues *none = typeEnumVariantValuesAt(optionOfF64, 0);

  assert(none->count == 0);
  freeOptionValues();
}

static void test_generic_enum_declares_its_type_parameter_count(void) {
  Type *option = makeOption();
  typeDeclaredSetGenericParamCount(option, 1);

  assert(typeDeclaredGenericParamCount(option) == 1);
}

int main(void) {
  test_primitives_are_singletons();
  test_never_fits_every_type_and_nothing_fits_never();
  test_number_types_are_per_kind_singletons();
  test_type_is_number();
  test_numbers_type_to_string();
  test_primitive_equality();
  test_structs_with_the_same_fields_are_different_types();
  test_structs_with_the_same_name_are_different_types();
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
  test_a_trait_is_equal_only_to_itself();
  test_traits_with_the_same_name_are_different_types();
  test_trait_supertrait_and_unresolved_flag();
  test_self_placeholder_is_singleton_and_always_equal();
  test_substitute_self_replaces_placeholder();
  test_enum_is_its_own_kind();
  test_enum_variants();
  test_enums_with_the_same_name_are_different_types();
  test_an_enum_is_equal_only_to_itself();
  test_enum_method_lookup();
  test_enum_trait_bookkeeping();
  test_enum_unresolved_members_flag();
  test_type_data_is_read_through_the_kind();
  test_struct_and_enum_hold_their_own_generic_part();
  test_enum_instances_are_walked_like_struct_instances();
  test_enum_instances_compare_by_arguments();
  test_instances_of_enums_with_the_same_name_are_different();
  test_type_parameters_are_not_bound_from_another_enum();
  test_enum_instance_gives_the_declarations_data();
  test_option_of_f64_holds_an_f64_in_some();
  test_option_declaration_still_holds_its_type_parameter();
  test_option_of_f64_has_no_value_in_none();
  test_option_of_f64_reports_that_it_has_values();
  test_option_of_option_holds_the_inner_option_in_some();
  test_option_of_f64_values_found_by_position();
  test_option_of_f64_has_zero_values_in_none_by_position();
  test_generic_enum_declares_its_type_parameter_count();

  typesFreeAll();

  test_interned_name_round_trips_through_a_token();
  test_text_of_an_interned_name_stays_in_place();
  return 0;
}
