#ifndef kirby_types_h
#define kirby_types_h

#include <stdbool.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>

#include "number_kind.h"
#include "stringset.h"
#include "token.h"

typedef enum {
  TYPE_UNIT,
  TYPE_NEVER, // The type of an expression that never finishes
  // Stands for text that did not parse. It fits every other type and no
  // program can write it
  TYPE_UNKNOWN,
  TYPE_BOOL,
  TYPE_STRING,
  TYPE_NUMBER,
  TYPE_STRUCT,
  TYPE_ENUM,
  TYPE_FN,
  TYPE_LIST,
  TYPE_ARRAY,
  TYPE_TUPLE,
  TYPE_TRAIT,
  TYPE_SELF,          // `Self`
  TYPE_GENERIC_PARAM, // A placeholder such as the `T` in `fun ([T]) => T`
} TypeKind;

typedef struct Type Type;

// A name kept once for the whole session, so two are equal when `chars` is the
// same pointer. The text never moves.
typedef struct {
  const char *chars;
  int length;
} InternedName;

typedef struct {
  Token name;
  Type *type;
} UninternedTypeMember;

typedef struct {
  InternedName name;
  Type *type;
  // The trait a struct got the method from. Unset for every other member.
  InternedName trait;
  // The position of the member's declaration in a TypeInfo's `defs`, or -1.
  // See typeStructSetFieldDef.
  int def;
  // Set for fields. Methods keep this in the arrays beside them.
  bool isPublic;
  // For a method, the module of the `impl` that has it, or NULL when it is not
  // known. A field belongs to the module of its struct.
  const struct Module *module;
} TypeMember;

// A whole number of any kind, as its sign and size
typedef struct {
  bool isNegative;
  uint64_t magnitude;
} EnumNumber;

// The values one enum variant holds
typedef struct {
  int count;
  // The value names of `Name { a: T }`. NULL for `Name(T)`.
  InternedName *names;
  Type **types;
  // The position of each named value's declaration in a TypeInfo's `defs`, in
  // the order of `names`. NULL when nothing was recorded.
  int *defs;
} VariantValues;

// What the type checker has found out about whether an enum with values gets a
// generated `equals`
typedef enum {
  ENUM_EQ_UNKNOWN,
  // Being worked out. Counts as comparable until a value rules it out.
  ENUM_EQ_ASSUMED,
  ENUM_EQ_YES,
  ENUM_EQ_NO,
} EnumEq;

// The methods a struct or an enum got from its `impl` blocks, and the traits
// those blocks implement
typedef struct {
  TypeMember *staticMethods;
  int staticMethodCount;
  bool *staticMethodIsPublic;
  TypeMember *instanceMethods;
  int instanceMethodCount;
  bool *instanceMethodIsPublic;
  TypeMember *traitInstanceMethods;
  int traitInstanceMethodCount;
  TypeMember *traitStaticMethods;
  int traitStaticMethodCount;
  InternedName *implementedTraits;
  int implementedTraitCount;
  // For each of `implementedTraits`, the arguments its impl gave the trait,
  // as `i64` in `impl Source[i64] for Counter`. The array is NULL when no
  // impl has any, and so is the entry for an impl without any.
  Type ***implementedTraitArgs;
  // For each of `implementedTraits`, the type parameters of the generic
  // impl that wrote it, with the bounds it put on them, as `T: Display` in
  // `impl[T: Display] Display for Box[T]`. NULL when no impl is generic,
  // and the entry is NULL for one that isn't.
  Type ***implementedTraitParams;
} TypeMethods;

// The type parameters a struct or an enum declares, and the type arguments of
// an instance of one. Read it with typeGenerics.
typedef struct {
  // How many type parameters `struct Box[T]` declares. 0 if none.
  int genericParamCount;
  // The declaration's parameter types, in order, which hold the bounds of
  // `struct Box[T: Display]`. NULL until they are set.
  Type **genericParams;
  // For an instance such as `Box[f64]`: the declaration it comes from and
  // the type arguments. An instance holds no members of its own. Looking
  // one up finds it on the declaration and substitutes the arguments.

  // The generic struct this is an instance of: `Box` for `Box[f64]`.
  // NULL if this type is a type constructor, or a struct that isn't generic
  Type *typeConstructor;
  Type **typeArgs;
  int typeArgCount;
} TypeGenerics;

// What a struct type records. Read it with typeStructData.
typedef struct {
  InternedName name;
  // The module that declares it, or NULL when it is not known
  const struct Module *module;
  // The position of the struct's declaration in a TypeInfo's `defs`, or -1.
  // See typeStructSetDef.
  int def;
  TypeMember *fields;
  int fieldCount;
  TypeMethods methods;
  // The type parameters this struct declares and, for an instance, the type
  // arguments it was given. Read it with typeGenerics.
  TypeGenerics generics;
  // True if any field/method failed to resolve for any reason
  // (missing annotation, unknown type, etc)
  bool hasUnresolvedMembers;
} StructData;

// What an enum type records. Read it with typeEnumData.
typedef struct {
  InternedName name;
  // The module that declares it, or NULL when it is not known
  const struct Module *module;
  // See typeStructSetDef.
  int def;
  TypeMethods methods;
  // Type parameters and type arguments. Read it with typeGenerics.
  TypeGenerics generics;
  // The variants in the order they are declared
  InternedName *variants;
  // The position of each variant's declaration in a TypeInfo's `defs`, or -1.
  // The same length as `variants`.
  int *variantDefs;
  int variantCount;
  // True if the variants have numbers, which can be cast to
  bool hasNumbers;
  // The variants' numbers in order. NULL if one of them is invalid
  EnumNumber *numbers;
  // The values each variant holds, in the order of `variants`. NULL until
  // set, and when no variant holds values.
  VariantValues *variantValues;
  // The checker's answer about whether the enum gets an `equals`
  EnumEq eq;
  // True if any method failed to resolve for any reason
  bool hasUnresolvedMembers;
} EnumData;

struct Type {
  TypeKind kind;
  union {
    // Read through typeStructData and typeEnumData, which check the kind
    StructData structPayload;
    EnumData enumPayload;
    // Structural Equality
    struct {
      Type **paramTypes;
      int paramCount;
      Type *returnType;
      bool isNative; // Declared with `native`
    } function;
    struct {
      NumberKind kind;
    } number;
    struct {
      Type *elementType;
    } list;
    struct {
      Type *elementType;
      int length; // 0 when `lengthParam` stands for it
      // The `const N` parameter that stands for the length, as in `[T; N]`.
      // NULL for a length that is a number.
      Type *lengthParam;
    } array;
    struct {
      Type **itemTypes;
      int count;
    } tuple;
    struct {
      int index; // Its position among the parameters in scope
      InternedName name;
      // A declared parameter as seen inside its own declaration: one unknown
      // type that is never filled in and is only equal to itself.
      bool isOpaque;
      bool isLength; // Declared as `const N`, so it stands for an array length
      // The traits a type has to implement to fill this parameter, as in
      // `T: Display + Eq`. Only the names are kept, because a trait is found
      // through the type environment.
      InternedName *boundTraits;
      int boundCount;
      // The arguments each bound gives its trait, as `T` in `S: Source[T]`:
      // one array for each of `boundTraits`, with its length in
      // `boundArgCounts`. Both are NULL when no bound has arguments.
      Type ***boundArgs;
      int *boundArgCounts;
    } genericParam;
    struct {
      InternedName name;
      TypeMember *staticMethods;
      int staticMethodCount;
      TypeMember *instanceMethods;
      int instanceMethodCount;
      bool hasSupertrait;
      InternedName supertraitName;
      bool hasUnresolvedMembers;
      bool isBuiltin;
      // How many type parameters `trait Source[T]` declares. 0 if none. The
      // method types use them as generic parameters numbered from 0.
      int genericParamCount;
      // See typeStructSetDef.
      int def;
    } trait_;
  } as;
};

// The data of a struct or an enum type. A different kind of type has other data
// in the same memory, so these stop the program, in every build, when the type
// is not of the kind asked for.
static inline void typeRequireKind(const Type *type, TypeKind kind,
                                   const char *name) {
  if (type->kind == kind)
    return;

  fprintf(stderr, "Internal error: read %s data of a type of kind %d.\n", name,
          (int)type->kind);
  abort();
}

static inline StructData *typeStructDataMutable(Type *type) {
  typeRequireKind(type, TYPE_STRUCT, "struct");
  return &type->as.structPayload;
}

static inline const StructData *typeStructDataConst(const Type *type) {
  typeRequireKind(type, TYPE_STRUCT, "struct");
  return &type->as.structPayload;
}

// An instance such as `Option[f64]` has no variants or methods of its own, so
// this gives its declaration's data. Its type arguments are in typeGenerics.
static inline EnumData *typeEnumDataMutable(Type *type) {
  typeRequireKind(type, TYPE_ENUM, "enum");
  if (type->as.enumPayload.generics.typeConstructor != NULL)
    type = type->as.enumPayload.generics.typeConstructor;
  return &type->as.enumPayload;
}

static inline const EnumData *typeEnumDataConst(const Type *type) {
  typeRequireKind(type, TYPE_ENUM, "enum");
  if (type->as.enumPayload.generics.typeConstructor != NULL)
    type = type->as.enumPayload.generics.typeConstructor;
  return &type->as.enumPayload;
}

#define typeStructData(type)                                                   \
  _Generic((type),                                                             \
      const Type *: typeStructDataConst,                                       \
      Type *: typeStructDataMutable)(type)
#define typeEnumData(type)                                                     \
  _Generic((type),                                                             \
      const Type *: typeEnumDataConst,                                         \
      Type *: typeEnumDataMutable)(type)

// The generic part of a struct or an enum type. Stops the program, in every
// build, for a type of any other kind.
static inline TypeGenerics *typeGenericsMutable(Type *type) {
  if (type->kind == TYPE_ENUM)
    return &type->as.enumPayload.generics;
  typeRequireKind(type, TYPE_STRUCT, "struct");
  return &type->as.structPayload.generics;
}

static inline const TypeGenerics *typeGenericsConst(const Type *type) {
  if (type->kind == TYPE_ENUM)
    return &type->as.enumPayload.generics;
  typeRequireKind(type, TYPE_STRUCT, "struct");
  return &type->as.structPayload.generics;
}

#define typeGenerics(type)                                                     \
  _Generic((type),                                                             \
      const Type *: typeGenericsConst,                                         \
      Type *: typeGenericsMutable)(type)

void *typesAllocRaw(size_t size);
void typesFreeAll(void);

// The full name of what `token` refers to, or its text
InternedName internTokenName(Token token);

// Not a C string
const char *internedNameChars(InternedName name);

// The identifier token for an interned name. Its text lives in the type arena.
Token internedNameToToken(InternedName name);

bool internedNamesEqual(InternedName a, InternedName b);

// Whether `name` is what internTokenName() gives for `token`
bool internedNameEqualsToken(InternedName name, Token token);

// Returns pointer to the `unit` type
Type *typeUnit(void);
Type *typeNever(void);
Type *typeUnknown(void);
// How typeToString() writes the unknown type
#define UNKNOWN_TYPE_NAME "{unknown}"

// Returns pointer to the `bool` type
Type *typeBool(void);

// Returns pointer to the `string` type
Type *typeString(void);

// Returns pointer to the type of numbers of this kind
Type *typeNumber(NumberKind kind);

Type *typeF64(void);
Type *typeU8(void);

bool typeIsNumber(const Type *type);

// Matches a number of any kind. Only usable as a native parameter type.
Type *typeAnyNumber(void);

// Matches an integer of any kind. Only usable as a native parameter type.
Type *typeAnyInteger(void);

// Whether a value of type `actual` can be given where `expected` is wanted.
// An unknown (NULL) type, or an unknown part of one such as the element type
// of `[]`, accepts and is accepted by anything.
bool typeAccepts(const Type *expected, const Type *actual);

// Whether a method with type `method` can implement the trait method with type
// `required`.
bool typeMethodFitsTrait(const Type *required, const Type *method);

// Whether `never` appears anywhere in the type, such as `[never]`.
bool typeContainsNever(const Type *type);

// The type of a value that is one of two branches, or NULL when neither fits
// the other.
Type *typeJoin(Type *a, Type *b);

// Returns pointer to the `Self` placeholder type
Type *typeSelfPlaceholder(void);

// Allocates a new struct type
// Returns pointer to the new type in the types arena
Type *typeStruct(Token name, UninternedTypeMember *fields, int fieldCount);

// `variants` has `count` names, all different
Type *typeEnum(Token name, const Token *variants, int count);
bool typeIsEnum(const Type *type);
// A struct or an enum: the types a program declares, which take `impl` blocks
bool typeIsDeclared(const Type *type);
// The name of a struct or an enum
InternedName typeDeclaredName(const Type *type);
bool typeEnumHasVariant(const Type *type, Token name);
// The position of a variant in the enum's declaration, or -1
int typeEnumVariantIndex(const Type *type, Token name);
// Sets the values each variant holds, one entry per variant
void typeEnumSetVariantValues(Type *type, VariantValues *values);
// As typeStructSetDef and typeStructDef
void typeEnumSetDef(Type *type, int def);
int typeEnumDef(Type *type);
void typeEnumSetVariantDef(Type *type, int index, int def);
// -1 when `index` is -1, as typeEnumVariantIndex gives for an unknown variant
int typeEnumVariantDef(Type *type, int index);
// typeStructDef or typeEnumDef, by the kind of `type`. -1 for any other type.
int typeDeclaredDef(Type *type);
// True if any variant of the enum holds values
bool typeEnumHasValues(const Type *type);
// The values the variant called `name` holds. NULL for a variant with none.
const VariantValues *typeEnumVariantValues(const Type *type, Token name);
// The values the variant at position `variant` holds, with the type arguments
// of an instance filled in. Holds no values for a variant that has none.
const VariantValues *typeEnumVariantValuesAt(const Type *type, int variant);

// Allocates a new function type
// Returns pointer to the new type in the types arena
Type *typeFunction(Type **paramTypes, int paramCount, Type *returnType);

// Allocates a new list type, such as `[i64]`
// Returns pointer to the new type in the types arena
Type *typeList(Type *elementType);

// Allocates a new fixed size array type, such as `[i64; 3]`
// Returns pointer to the new type in the types arena
Type *typeArray(Type *elementType, int length);

// An array whose length is a `const` parameter, such as `[T; N]`
Type *typeArrayOfParam(Type *elementType, Type *lengthParam);

// Allocates a new tuple type, such as `(i64, string)`. `itemTypes` has `count`
// entries and must outlive the type.
Type *typeTuple(Type **itemTypes, int count);

// Allocates a new trait type.
// Returns pointer to the new type in the types arena
Type *typeTrait(Token name, UninternedTypeMember *staticMethods,
                int staticMethodCount, UninternedTypeMember *instanceMethods,
                int instanceMethodCount);

void typeStructSetFields(Type *type, UninternedTypeMember *fields,
                         int fieldCount);
// These return the new entry, so the caller can set its `def` to the method's
// position in a TypeInfo's `defs`. It is -1 until then.
TypeMember *typeDeclaredAddStaticMethod(Type *type, Token name,
                                        Type *methodType, bool isPublic);
TypeMember *typeDeclaredAddInstanceMethod(Type *type, Token name,
                                          Type *methodType, bool isPublic);
// `hasSelf` picks which of traitInstanceMethods/traitStaticMethods the
// method is stored in -- see the field's doc comment above.
TypeMember *typeDeclaredAddTraitMethod(Type *type, InternedName trait,
                                       Token name, Type *methodType,
                                       bool hasSelf);

// Records that `type` has an `impl Trait for` block, where `traitName` is
// the trait's interned name. Used for flat coherence checking (has this
// (trait, type) pair already been implemented?) and for checking whether a
// type implements a given trait (e.g. `==` requiring Eq).
void typeDeclaredMarkTraitImplemented(Type *type, InternedName traitName);
// Like typeDeclaredMarkTraitImplemented, and records the arguments the impl
// gave the trait. `args` has one type for each of the trait's parameters, or is
// NULL for a trait without any.
void typeDeclaredMarkTraitImplementedWithArgs(Type *type,
                                              InternedName traitName,
                                              Type **args);
// Like typeDeclaredMarkTraitImplementedWithArgs, for an impl on a generic
// struct. `params` are the impl's own type parameters, one for each of the
// struct's, in order.
void typeDeclaredMarkTraitImplementedGeneric(Type *type, InternedName traitName,
                                             Type **args, Type **params);
// The parameters of the generic impl of `traitName`, or NULL when the impl
// isn't generic
Type **typeDeclaredTraitImplParams(Type *type, InternedName traitName);
bool typeDeclaredImplementsTrait(Type *type, InternedName traitName);
// How many impls of `traitName` the struct has. A trait with type parameters
// can be implemented once for each set of arguments.
int typeDeclaredTraitImplCount(Type *type, InternedName traitName);
// The arguments the impl number `index` (counting from 0) of `traitName` gave
// it, as typeDeclaredTraitImplArgs reads them.
Type **typeDeclaredTraitImplArgsAt(Type *type, InternedName traitName,
                                   int index, int argCount);
// The arguments the first impl of `traitName` gave it, or NULL when it has
// none. For an instance such as `Box[i64]` they have its type arguments put in.
// `argCount` is how many parameters the trait has.
Type **typeDeclaredTraitImplArgs(Type *type, InternedName traitName,
                                 int argCount);

void typeTraitSetMethods(Type *type, UninternedTypeMember *staticMethods,
                         int staticMethodCount,
                         UninternedTypeMember *instanceMethods,
                         int instanceMethodCount);
void typeTraitSetSupertrait(Type *type, InternedName supertraitName);

void typeTraitMarkUnresolvedMembers(Type *type);
bool typeTraitHasUnresolvedMembers(Type *type);

void typeTraitSetGenericParamCount(Type *type, int count);
int typeTraitGenericParamCount(const Type *type);

void typeMarkTraitAsBuiltin(Type *type);
bool typeTraitIsBuiltin(Type *type);

// Replaces every TYPE_SELF found inside `type` with a `concrete` type.
Type *typeSubstituteSelf(Type *type, Type *concrete);

// A generic parameter, such as the `T` in `fun id[T]`. Callers fill it in
// unless `isOpaque`, which is the form it has inside its own declaration.
Type *typeGenericParam(Token name, int index, bool isOpaque);

// Requires any type that fills `param` to implement the trait too. A trait
// already required is ignored.
void typeGenericParamAddBound(Type *param, InternedName traitName);

// Like typeGenericParamAddBound, for a bound with arguments such as
// `Source[i64]`. `args` has `argCount` types. A trait that is already a bound
// is ignored, whatever its arguments.
void typeGenericParamAddBoundWithArgs(Type *param, InternedName traitName,
                                      Type **args, int argCount);

// The arguments of the bound at `index`, or NULL when it has none
Type **typeGenericParamBoundArgs(const Type *param, int index);
int typeGenericParamBoundArgCount(const Type *param, int index);

// The first generic parameter with this index found inside `type`, or NULL.
// Opaque parameters don't count.
Type *typeFindGenericParam(Type *type, int index);

// One more than the largest generic parameter index inside `type`, so 0 when
// it has none. Opaque parameters don't count.
int typeGenericParamCount(Type *type);

// Fills empty `bindings` slots by lining `pattern` up with `actual`: where
// `pattern` has generic parameter i and slot i is empty, slot i becomes the
// matching part of `actual`. Looks inside lists, arrays, tuples, struct type
// arguments and functions. A length's slot holds an array type with no item
// type.
void typeBindGenericParams(Type *pattern, Type *actual, Type **bindings,
                           int count);

// Replaces each generic parameter inside `type` with its slot in `bindings`.
// Parameters with an empty slot are kept.
Type *typeSubstituteGenericParams(Type *type, Type **bindings, int count);

// True if no part of `type` is unknown (NULL).
bool typeIsFullyKnown(const Type *type);

// True if `type` is, or holds, an opaque generic parameter: a type parameter of
// the function or impl whose body is being checked.
bool typeHasOpaqueGenericParam(const Type *type);

// Replaces each generic parameter left inside `type` with unknown (NULL).
Type *typeEraseGenericParams(Type *type);

// Records how many type parameters a struct declaration has.
void typeDeclaredSetGenericParamCount(Type *type, int count);

// How many type parameters a struct declares. An enum and NULL give 0.
int typeDeclaredGenericParamCount(const Type *type);

// Whether a struct or an enum was declared with type parameters, such as `Box`
// in `struct Box[T]`
bool typeDeclaredIsGeneric(Type *type);
// True for a struct declared with type parameters, such as `Box` in
// `struct Box[T]`, and false for an instance such as `Box[f64]`.
bool typeStructIsGeneric(Type *type);

// Records the parameter types of a generic struct's declaration.
void typeDeclaredSetGenericParams(Type *type, Type **params);

// `Box[f64]`: the declaration `base` with these type arguments.
Type *typeStructInstance(Type *base, Type **typeArgs, int typeArgCount);
// An instance of a generic enum, such as `Option[f64]`. It holds its type
// arguments and nothing else: its variants, numbers and methods are the
// declaration's, which typeEnumData gives for an instance.
Type *typeEnumInstance(Type *base, Type **typeArgs, int typeArgCount);
// typeStructInstance or typeEnumInstance, by the kind of `base`
Type *typeDeclaredInstance(Type *base, Type **typeArgs, int typeArgCount);

// The declaration a struct type comes from: `Box` for `Box[f64]`, and the
// type itself for a declaration or a struct that isn't generic. `type` must be
// a struct. Use typeDeclaration when it may be an enum.
Type *typeStructDeclaration(Type *type);
// The declaration of a struct or an enum: for an instance such as `Box[f64]`
// the generic struct, and for any other struct or enum the type itself. Use
// typeStructDeclaration when `type` is known to be a struct.
Type *typeDeclaration(Type *type);

// Marks a struct as having one or more fields/methods that failed to
// resolve for any reason. See the hasUnresolvedMembers field's doc
// comment above for why this exists.
void typeDeclaredMarkUnresolvedMembers(Type *type);
bool typeDeclaredHasUnresolvedMembers(Type *type);

// Whether two types are the same. Structs, enums and traits are the same when
// they come from one declaration, whatever their names. Other types are
// compared by what they are made of.
bool typesEqual(const Type *a, const Type *b);

// Returns NULL if `type` isn't TYPE_STRUCT or has no field with this name.
Type *typeStructFieldLookup(Type *type, Token fieldName);

// Remembers where a struct is declared: its position in a TypeInfo's `defs`.
// A struct that has not been told has -1. `type` is the declaration, not an
// instance of a generic struct.
void typeStructSetDef(Type *type, int def);
// The position set for the struct `type` is the declaration of, or for an
// instance, the one of its declaration. -1 when `type` is not a struct or none
// was set.
int typeStructDef(Type *type);
// Remembers where the field at position `index` of a struct is declared. The
// struct's fields have to be set first.
void typeStructSetFieldDef(Type *type, int index, int def);

void typeStructSetFieldPublic(Type *type, int index, bool isPublic);

// True for a field declared `pub`, and for a name that is not a field
bool typeStructFieldIsPublic(Type *type, Token fieldName);
// The position set for the field with this name, found as
// typeStructFieldLookup() does, or -1 when there is no such field or no
// position was set.
int typeStructFieldDef(Type *type, Token fieldName);
Type *typeDeclaredInstanceMethodLookup(Type *type, Token methodName);
Type *typeDeclaredStaticMethodLookup(Type *type, Token methodName);
Type *typeDeclaredTraitInstanceMethodLookup(Type *type, Token methodName);
Type *typeDeclaredTraitStaticMethodLookup(Type *type, Token methodName);
// The position set for the method the matching lookup above finds, or -1 when
// there is no such method or no position was set.
int typeDeclaredInstanceMethodDef(Type *type, Token methodName);
int typeDeclaredStaticMethodDef(Type *type, Token methodName);
int typeDeclaredTraitInstanceMethodDef(Type *type, Token methodName);
int typeDeclaredTraitStaticMethodDef(Type *type, Token methodName);
// As typeDeclaredTraitMethodOf() finds it.
// The module whose code can use the private field or method `name` of a struct
// or an enum, or NULL when it is not known
const struct Module *typeDeclaredMemberModule(Type *type, Token name,
                                              bool isStatic);

// The module that declares a struct or an enum, or NULL when it is not known
const struct Module *typeDeclaredModule(Type *type);

int typeDeclaredTraitMethodDefOf(Type *type, InternedName trait,
                                 Token methodName, bool hasSelf);
// The instance method of this name that `trait` gave the struct, or NULL
Type *typeDeclaredTraitMethodOf(Type *type, InternedName trait,
                                Token methodName, bool hasSelf);
// How many traits gave the struct an instance method of this name. Writes the
// first two to `first` and `second`.
// The instance methods named `methodName` that traits gave the struct, with
// the run-time name of the impl each came from. At most `max` are written to
// `keys` and `methods`, and the number found is returned.
int typeDeclaredTraitInstanceMethodCandidates(Type *type, Token methodName,
                                              InternedName *keys,
                                              Type **methods, int max);
int typeDeclaredTraitInstanceMethodTraits(Type *type, Token methodName,
                                          InternedName *first,
                                          InternedName *second);

bool typeDeclaredInstanceMethodIsPublic(Type *type, Token methodName);
bool typeDeclaredStaticMethodIsPublic(Type *type, Token methodName);

// Returns NULL if `type` isn't TYPE_TRAIT or has no required method with
// this name in the given category.
Type *typeTraitInstanceMethodLookup(Type *type, Token methodName);
Type *typeTraitStaticMethodLookup(Type *type, Token methodName);

// As typeStructSetDef and typeStructDef
void typeTraitSetDef(Type *type, int def);
int typeTraitDef(Type *type);
// Sets the `def` of the trait's methods, in the order they were given to
// typeTraitSetMethods. Call it after that.
void typeTraitSetMethodDefs(Type *type, const int *staticDefs, int staticCount,
                            const int *instanceDefs, int instanceCount);
// The `def` of the method a lookup above finds, or -1
int typeTraitInstanceMethodDef(Type *type, Token methodName);
int typeTraitStaticMethodDef(Type *type, Token methodName);

int typeTraitInstanceMethodCount(Type *type);
TypeMember typeTraitInstanceMethodAt(Type *type, int index);
int typeTraitStaticMethodCount(Type *type);
TypeMember typeTraitStaticMethodAt(Type *type, int index);

// A short, human-readable name for error messages, e.g. "f64", "bool",
// "Point", "fun (f64) => f64".
const char *typeToString(Type *type);

// Like typeToString, but writes an array length or a type parameter that no
// value has filled in as `_`, such as `[i64; _]` or `fun (_) => _`. A type
// parameter the user wrote inside its own declaration keeps its name.
const char *typeToStringUnbound(Type *type);

// Like typeToStringUnbound, but only an array length is written as `_`
const char *typeToStringUnboundLengths(Type *type);

#endif
