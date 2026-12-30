#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "decl.h"
#include "strbuf.h"
#include "types.h"

#define SLAB_SIZE 8192

typedef struct Slab {
  struct Slab *next;
  size_t capacity;
  uint8_t data[];
} Slab;

static Slab *arenaHead = NULL;
static size_t arenaOffset = 0;

// Every interned name, in a hash table where an unused slot has no `chars`. The
// text is in the arena
static InternedName *names = NULL;
static int nameCount = 0;
static int nameCapacity = 0;

static Slab *allocSlab(size_t capacity) {
  Slab *slab = (Slab *)malloc(sizeof(Slab) + capacity);
  if (slab == NULL) {
    fprintf(stderr, "Out of memory allocating type arena slab.\n");
    exit(EXIT_CODE_OS_ERR);
  }
  slab->next = arenaHead;
  slab->capacity = capacity;
  arenaHead = slab;
  arenaOffset = 0;

  return slab;
}

void *typesAllocRaw(size_t size) {
  // Align to 8 bytes.
  size = (size + 7) & ~(size_t)7;

  if (arenaHead == NULL || arenaOffset + size > arenaHead->capacity) {
    size_t capacity = size > SLAB_SIZE ? size : SLAB_SIZE;
    allocSlab(capacity);
  }

  void *ptr = &arenaHead->data[arenaOffset];
  arenaOffset += size;

  return ptr;
}

static Type *unitSingleton = NULL;
static Type *neverSingleton = NULL;
static Type *unknownSingleton = NULL;
static Type *boolSingleton = NULL;
static Type *stringSingleton = NULL;
static Type *numberSingletons[NUMBER_KIND_COUNT + 1];
static Type *selfPlaceholderSingleton = NULL;
static Type *anyIntegerSingleton = NULL;

void typesFreeAll(void) {
  Slab *s = arenaHead;
  while (s != NULL) {
    Slab *next = s->next;
    free(s);
    s = next;
  }
  arenaHead = NULL;
  arenaOffset = 0;

  unitSingleton = NULL;
  neverSingleton = NULL;
  unknownSingleton = NULL;
  boolSingleton = NULL;
  stringSingleton = NULL;
  memset(numberSingletons, 0, sizeof(numberSingletons));
  selfPlaceholderSingleton = NULL;
  anyIntegerSingleton = NULL;

  free(names);
  names = NULL;
  nameCount = 0;
  nameCapacity = 0;
}

// The slot that holds the name, or the unused one it belongs in
static InternedName *nameSlot(InternedName *slots, int capacity,
                              const char *chars, int length) {
  uint32_t index = hashBytes(chars, length) % (uint32_t)capacity;

  while (slots[index].chars != NULL &&
         (slots[index].length != length ||
          memcmp(slots[index].chars, chars, (size_t)length) != 0))
    index = (index + 1) % (uint32_t)capacity;

  return &slots[index];
}

static void growNames(void) {
  int capacity = nameCapacity == 0 ? 256 : nameCapacity * 2;
  InternedName *grown =
      (InternedName *)calloc((size_t)capacity, sizeof(InternedName));

  if (grown == NULL) {
    fprintf(stderr, "Out of memory interning a name.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; i < nameCapacity; i++) {
    if (names[i].chars != NULL)
      *nameSlot(grown, capacity, names[i].chars, names[i].length) = names[i];
  }

  free(names);
  names = grown;
  nameCapacity = capacity;
}

InternedName internTokenName(Token token) {
  token = declFullName(token);

  if (token.start == NULL || token.length <= 0)
    return (InternedName){.chars = "", .length = 0};

  if ((nameCount + 1) * 4 > nameCapacity * 3)
    growNames();

  InternedName *slot = nameSlot(names, nameCapacity, token.start, token.length);

  if (slot->chars == NULL) {
    char *copy = (char *)typesAllocRaw((size_t)token.length);
    memcpy(copy, token.start, (size_t)token.length);
    *slot = (InternedName){.chars = copy, .length = token.length};
    nameCount++;
  }

  return *slot;
}

const char *internedNameChars(InternedName name) { return name.chars; }

Token internedNameToToken(InternedName name) {
  Token token = {0};
  token.type = TOKEN_IDENTIFIER;
  token.start = internedNameChars(name);
  token.length = name.length;
  token.line = NO_LINE;
  token.column = NO_COLUMN;
  return token;
}

bool internedNamesEqual(InternedName a, InternedName b) {
  return a.length == b.length && (a.length == 0 || a.chars == b.chars);
}

bool internedNameEqualsToken(InternedName name, Token token) {
  token = declFullName(token);

  if (name.length != token.length)
    return false;
  return memcmp(internedNameChars(name), token.start, (size_t)token.length) ==
         0;
}

static Type *allocType(TypeKind kind) {
  Type *type = (Type *)typesAllocRaw(sizeof(Type));
  memset(type, 0, sizeof(Type));
  type->kind = kind;
  return type;
}

Type *typeUnit(void) {
  if (unitSingleton == NULL)
    unitSingleton = allocType(TYPE_UNIT);
  return unitSingleton;
}

Type *typeNever(void) {
  if (neverSingleton == NULL)
    neverSingleton = allocType(TYPE_NEVER);
  return neverSingleton;
}

Type *typeUnknown(void) {
  if (unknownSingleton == NULL)
    unknownSingleton = allocType(TYPE_UNKNOWN);
  return unknownSingleton;
}

Type *typeBool(void) {
  if (boolSingleton == NULL)
    boolSingleton = allocType(TYPE_BOOL);
  return boolSingleton;
}

Type *typeString(void) {
  if (stringSingleton == NULL)
    stringSingleton = allocType(TYPE_STRING);
  return stringSingleton;
}

Type *typeNumber(NumberKind kind) {
  if (numberSingletons[kind] == NULL) {
    numberSingletons[kind] = allocType(TYPE_NUMBER);
    numberSingletons[kind]->as.number.kind = kind;
  }
  return numberSingletons[kind];
}

Type *typeAnyNumber(void) { return typeNumber(NUMBER_KIND_COUNT); }

Type *typeAnyInteger(void) {
  if (anyIntegerSingleton == NULL) {
    anyIntegerSingleton = allocType(TYPE_NUMBER);
    anyIntegerSingleton->as.number.kind = NUMBER_KIND_COUNT;
  }
  return anyIntegerSingleton;
}

Type *typeF64(void) { return typeNumber(NUMBER_KIND_F64); }

Type *typeU8(void) { return typeNumber(NUMBER_KIND_U8); }

bool typeIsNumber(const Type *type) { return type->kind == TYPE_NUMBER; }

static bool lengthsEqual(const Type *a, const Type *b) {
  if (a->as.array.lengthParam == NULL || b->as.array.lengthParam == NULL)
    return a->as.array.lengthParam == b->as.array.lengthParam &&
           a->as.array.length == b->as.array.length;

  return typesEqual(a->as.array.lengthParam, b->as.array.lengthParam);
}

// Whether two structs or enums, or instances of them, come from one
// declaration. Two declarations can have the same name.
static bool sameDeclaration(const Type *a, const Type *b) {
  const Type *aBase = typeGenerics(a)->typeConstructor;
  const Type *bBase = typeGenerics(b)->typeConstructor;

  return (aBase != NULL ? aBase : a) == (bBase != NULL ? bBase : b);
}

// A length that callers still have to fill accepts any length
static bool lengthAccepts(const Type *expected, const Type *actual) {
  const Type *param = expected->as.array.lengthParam;

  if (param != NULL && !param->as.genericParam.isOpaque)
    return true;

  return lengthsEqual(expected, actual);
}

// A `never` item is refused where the expected item is another type, because
// a second name for the same list or struct could add a value of that type.
// A type parameter still accepts it.
static bool itemTypeAccepts(const Type *expected, const Type *actual) {
  if (expected != NULL && actual != NULL && actual->kind == TYPE_NEVER &&
      expected->kind != TYPE_NEVER && expected->kind != TYPE_GENERIC_PARAM)
    return false;

  return typeAccepts(expected, actual);
}

bool typeAccepts(const Type *expected, const Type *actual) {
  // The same type always fits, which the types that match any number need: they
  // are not a number themselves
  if (expected == NULL || actual == NULL || expected == actual)
    return true;

  if (expected->kind == TYPE_UNKNOWN || actual->kind == TYPE_UNKNOWN)
    return true;

  // Nothing is produced, so it fits wherever a type is expected
  if (actual->kind == TYPE_NEVER)
    return true;

  if (expected == typeAnyNumber())
    return typeIsNumber(actual);

  if (expected == typeAnyInteger())
    return typeIsNumber(actual) &&
           actual->as.number.kind != NUMBER_KIND_COUNT &&
           !numberKindInfo(actual->as.number.kind)->isFloat;

  if (expected->kind == TYPE_LIST && actual->kind == TYPE_LIST)
    return itemTypeAccepts(expected->as.list.elementType,
                           actual->as.list.elementType);

  if (expected->kind == TYPE_ARRAY && actual->kind == TYPE_ARRAY)
    return lengthAccepts(expected, actual) &&
           itemTypeAccepts(expected->as.array.elementType,
                           actual->as.array.elementType);

  if (expected->kind == TYPE_TUPLE && actual->kind == TYPE_TUPLE) {
    if (expected->as.tuple.count != actual->as.tuple.count)
      return false;

    for (int i = 0; i < expected->as.tuple.count; i++) {
      if (!typeAccepts(expected->as.tuple.itemTypes[i],
                       actual->as.tuple.itemTypes[i]))
        return false;
    }

    return true;
  }

  if (expected->kind == TYPE_FN && actual->kind == TYPE_FN) {
    if (expected->as.function.paramCount != actual->as.function.paramCount)
      return false;

    for (int i = 0; i < expected->as.function.paramCount; i++) {
      if (!typeAccepts(expected->as.function.paramTypes[i],
                       actual->as.function.paramTypes[i]))
        return false;
    }

    return typeAccepts(expected->as.function.returnType,
                       actual->as.function.returnType);
  }

  if ((expected->kind == TYPE_STRUCT || expected->kind == TYPE_ENUM) &&
      actual->kind == expected->kind &&
      typeGenerics(expected)->typeArgCount > 0) {
    if (!sameDeclaration(expected, actual) ||
        typeGenerics(expected)->typeArgCount !=
            typeGenerics(actual)->typeArgCount)
      return false;

    for (int i = 0; i < typeGenerics(expected)->typeArgCount; i++) {
      if (!itemTypeAccepts(typeGenerics(expected)->typeArgs[i],
                           typeGenerics(actual)->typeArgs[i]))
        return false;
    }
    return true;
  }

  return typesEqual(expected, actual);
}

// A method fits the trait method it implements when the parameters are the
// same and the return type is the same or `never`. A method that never
// returns can't give a caller a value of the wrong type.
bool typeMethodFitsTrait(const Type *required, const Type *method) {
  if (typesEqual(required, method))
    return true;

  if (required == NULL || method == NULL || required->kind != TYPE_FN ||
      method->kind != TYPE_FN ||
      required->as.function.paramCount != method->as.function.paramCount ||
      method->as.function.returnType == NULL ||
      method->as.function.returnType->kind != TYPE_NEVER)
    return false;

  for (int i = 0; i < required->as.function.paramCount; i++) {
    if (!typesEqual(required->as.function.paramTypes[i],
                    method->as.function.paramTypes[i]))
      return false;
  }

  return true;
}

// typeContainsNever, typeFindGenericParam, typeGenericParamCount,
// typeBindGenericParams, typeIsFullyKnown, typeHasOpaqueGenericParam and
// substituteGenericParams walk a struct's type arguments and let any other kind
// of declared type fall to the default. That holds while an enum takes no type
// arguments. An enum with type parameters needs a TYPE_ENUM case in each.
bool typeContainsNever(const Type *type) {
  if (type == NULL)
    return false;

  switch (type->kind) {
  case TYPE_NEVER:
    return true;
  case TYPE_LIST:
    return typeContainsNever(type->as.list.elementType);
  case TYPE_ARRAY:
    return typeContainsNever(type->as.array.elementType);
  case TYPE_TUPLE:
    for (int i = 0; i < type->as.tuple.count; i++) {
      if (typeContainsNever(type->as.tuple.itemTypes[i]))
        return true;
    }
    return false;
  case TYPE_ENUM:
  case TYPE_STRUCT:
    for (int i = 0; i < typeGenerics(type)->typeArgCount; i++) {
      if (typeContainsNever(typeGenerics(type)->typeArgs[i]))
        return true;
    }
    return false;
  case TYPE_FN:
    for (int i = 0; i < type->as.function.paramCount; i++) {
      if (typeContainsNever(type->as.function.paramTypes[i]))
        return true;
    }
    return typeContainsNever(type->as.function.returnType);
  default:
    return false;
  }
}

// The type of a value that is one of two branches, or NULL when neither type
// fits the other. Of two functions with the same parameters, the one that
// returns never fits the other.
Type *typeJoin(Type *a, Type *b) {
  if (typesEqual(a, b))
    return a;

  if (a != NULL && a->kind == TYPE_UNKNOWN)
    return b;

  if (b != NULL && b->kind == TYPE_UNKNOWN)
    return a;

  if (typeMethodFitsTrait(a, b))
    return a;

  if (typeMethodFitsTrait(b, a))
    return b;

  return NULL;
}

Type *typeSelfPlaceholder(void) {
  if (selfPlaceholderSingleton == NULL)
    selfPlaceholderSingleton = allocType(TYPE_SELF);
  return selfPlaceholderSingleton;
}

// Copies `pending` into a durable TypeMember array, interning each name.
static TypeMember *internMembers(UninternedTypeMember *pending, int count) {
  if (count == 0)
    return NULL;

  TypeMember *members =
      (TypeMember *)typesAllocRaw((size_t)count * sizeof(TypeMember));

  for (int i = 0; i < count; i++) {
    members[i].name = internTokenName(pending[i].name);
    members[i].type = pending[i].type;
    members[i].def = -1;
    members[i].isPublic = false;
  }

  return members;
}

static void appendMember(TypeMember **array, int *count, Token name,
                         Type *memberType) {
  int newCount = *count + 1;
  TypeMember *newArray =
      (TypeMember *)typesAllocRaw(newCount * sizeof(TypeMember));
  if (*count > 0)
    memcpy(newArray, *array, (size_t)(*count) * sizeof(TypeMember));
  newArray[newCount - 1] = (TypeMember){
      .name = internTokenName(name), .type = memberType, .def = -1};
  *array = newArray;
  *count = newCount;
}

static void appendMemberWithVisibility(TypeMember **array, bool **isPublicArray,
                                       int *count, Token name, Type *memberType,
                                       bool isPublic) {
  int newCount = *count + 1;

  TypeMember *newMembers =
      (TypeMember *)typesAllocRaw((size_t)newCount * sizeof(TypeMember));
  if (*count > 0)
    memcpy(newMembers, *array, (size_t)(*count) * sizeof(TypeMember));
  newMembers[newCount - 1].name = internTokenName(name);
  newMembers[newCount - 1].type = memberType;
  newMembers[newCount - 1].def = -1;

  bool *newIsPublic = (bool *)typesAllocRaw((size_t)newCount * sizeof(bool));
  if (*count > 0)
    memcpy(newIsPublic, *isPublicArray, (size_t)(*count) * sizeof(bool));
  newIsPublic[newCount - 1] = isPublic;

  *array = newMembers;
  *isPublicArray = newIsPublic;
  *count = newCount;
}

Type *typeStruct(Token name, UninternedTypeMember *fields, int fieldCount) {
  Type *type = allocType(TYPE_STRUCT);
  typeStructData(type)->name = internTokenName(name);
  typeStructData(type)->module = name.decl != NULL ? name.decl->module : NULL;
  typeStructData(type)->def = -1;
  typeStructData(type)->fields = internMembers(fields, fieldCount);
  typeStructData(type)->fieldCount = fieldCount;

  return type;
}

Type *typeEnum(Token name, const Token *variants, int count) {
  Type *type = allocType(TYPE_ENUM);
  typeEnumData(type)->name = internTokenName(name);
  typeEnumData(type)->module = name.decl != NULL ? name.decl->module : NULL;
  typeEnumData(type)->variants =
      (InternedName *)typesAllocRaw((size_t)count * sizeof(InternedName));
  typeEnumData(type)->variantDefs =
      (int *)typesAllocRaw((size_t)count * sizeof(int));
  typeEnumData(type)->variantCount = count;
  typeEnumData(type)->def = -1;

  for (int i = 0; i < count; i++) {
    typeEnumData(type)->variants[i] = internTokenName(variants[i]);
    typeEnumData(type)->variantDefs[i] = -1;
  }

  return type;
}

bool typeIsEnum(const Type *type) {
  return type != NULL && type->kind == TYPE_ENUM;
}

bool typeIsDeclared(const Type *type) {
  return type != NULL && (type->kind == TYPE_STRUCT || type->kind == TYPE_ENUM);
}

InternedName typeDeclaredName(const Type *type) {
  assert(typeIsDeclared(type));
  return type->kind == TYPE_ENUM ? typeEnumData(type)->name
                                 : typeStructData(type)->name;
}

int typeEnumVariantIndex(const Type *type, Token name) {
  if (!typeIsEnum(type))
    return -1;

  for (int i = 0; i < typeEnumData(type)->variantCount; i++) {
    if (internedNameEqualsToken(typeEnumData(type)->variants[i], name))
      return i;
  }

  return -1;
}

bool typeEnumHasVariant(const Type *type, Token name) {
  return typeEnumVariantIndex(type, name) >= 0;
}

void typeEnumSetDef(Type *type, int def) { typeEnumData(type)->def = def; }

int typeEnumDef(Type *type) {
  if (type == NULL || type->kind != TYPE_ENUM)
    return -1;

  return typeEnumData(type)->def;
}

void typeEnumSetVariantDef(Type *type, int index, int def) {
  assert(index >= 0 && index < typeEnumData(type)->variantCount);
  typeEnumData(type)->variantDefs[index] = def;
}

int typeEnumVariantDef(Type *type, int index) {
  if (index < 0 || !typeIsEnum(type))
    return -1;

  return typeEnumData(type)->variantDefs[index];
}

int typeDeclaredDef(Type *type) {
  return typeEnumDef(type) >= 0 ? typeEnumDef(type) : typeStructDef(type);
}

void typeEnumSetVariantValues(Type *type, VariantValues *values) {
  typeEnumData(type)->variantValues = values;
}

bool typeEnumHasValues(const Type *type) {
  return typeIsEnum(type) && typeEnumData(type)->variantValues != NULL;
}

// The values of a variant as `type` sees them. For an instance such as
// `Option[f64]`, its type arguments stand in for the declaration's parameters.
static const VariantValues *
instantiateVariantValues(const Type *type, const VariantValues *values) {
  const TypeGenerics *generics = typeGenerics(type);

  if (generics->typeConstructor == NULL)
    return values;

  VariantValues *instance =
      (VariantValues *)typesAllocRaw(sizeof(VariantValues));
  instance->count = values->count;
  instance->names = values->names;
  instance->defs = values->defs;
  instance->types =
      (Type **)typesAllocRaw((size_t)values->count * sizeof(Type *));

  for (int i = 0; i < values->count; i++) {
    instance->types[i] = typeSubstituteGenericParams(
        values->types[i], generics->typeArgs, generics->typeArgCount);
  }

  return instance;
}

const VariantValues *typeEnumVariantValuesAt(const Type *type, int variant) {
  return instantiateVariantValues(type,
                                  &typeEnumData(type)->variantValues[variant]);
}

const VariantValues *typeEnumVariantValues(const Type *type, Token name) {
  if (!typeEnumHasValues(type))
    return NULL;

  for (int i = 0; i < typeEnumData(type)->variantCount; i++) {
    if (internedNameEqualsToken(typeEnumData(type)->variants[i], name)) {
      if (typeEnumData(type)->variantValues[i].count == 0)
        return NULL;

      return typeEnumVariantValuesAt(type, i);
    }
  }

  return NULL;
}

Type *typeFunction(Type **paramTypes, int paramCount, Type *returnType) {
  Type *type = allocType(TYPE_FN);
  type->as.function.paramTypes = paramTypes;
  type->as.function.paramCount = paramCount;
  type->as.function.returnType = returnType;
  return type;
}

Type *typeList(Type *elementType) {
  Type *type = allocType(TYPE_LIST);
  type->as.list.elementType = elementType;
  return type;
}

Type *typeArray(Type *elementType, int length) {
  Type *type = allocType(TYPE_ARRAY);
  type->as.array.elementType = elementType;
  type->as.array.length = length;
  return type;
}

Type *typeArrayOfParam(Type *elementType, Type *lengthParam) {
  Type *type = typeArray(elementType, 0);
  type->as.array.lengthParam = lengthParam;
  return type;
}

// `array` with another item type, and the same length
static Type *arrayWithElement(Type *array, Type *elementType) {
  Type *type = typeArray(elementType, array->as.array.length);
  type->as.array.lengthParam = array->as.array.lengthParam;
  return type;
}

Type *typeTuple(Type **itemTypes, int count) {
  Type *type = allocType(TYPE_TUPLE);
  type->as.tuple.itemTypes = itemTypes;
  type->as.tuple.count = count;
  return type;
}

Type *typeTrait(Token name, UninternedTypeMember *staticMethods,
                int staticMethodCount, UninternedTypeMember *instanceMethods,
                int instanceMethodCount) {
  Type *type = allocType(TYPE_TRAIT);
  type->as.trait_.name = internTokenName(name);
  type->as.trait_.staticMethods =
      internMembers(staticMethods, staticMethodCount);
  type->as.trait_.staticMethodCount = staticMethodCount;
  type->as.trait_.instanceMethods =
      internMembers(instanceMethods, instanceMethodCount);
  type->as.trait_.instanceMethodCount = instanceMethodCount;
  type->as.trait_.def = -1;
  return type;
}

static int memberDefLookup(TypeMember *members, int count, Token name);

void typeTraitSetDef(Type *type, int def) { type->as.trait_.def = def; }

int typeTraitDef(Type *type) {
  return type != NULL && type->kind == TYPE_TRAIT ? type->as.trait_.def : -1;
}

void typeTraitSetMethodDefs(Type *type, const int *staticDefs, int staticCount,
                            const int *instanceDefs, int instanceCount) {
  assert(staticCount == type->as.trait_.staticMethodCount);
  assert(instanceCount == type->as.trait_.instanceMethodCount);

  for (int i = 0; i < staticCount; i++)
    type->as.trait_.staticMethods[i].def = staticDefs[i];

  for (int i = 0; i < instanceCount; i++)
    type->as.trait_.instanceMethods[i].def = instanceDefs[i];
}

int typeTraitInstanceMethodDef(Type *type, Token methodName) {
  if (type == NULL || type->kind != TYPE_TRAIT)
    return -1;

  return memberDefLookup(type->as.trait_.instanceMethods,
                         type->as.trait_.instanceMethodCount, methodName);
}

int typeTraitStaticMethodDef(Type *type, Token methodName) {
  if (type == NULL || type->kind != TYPE_TRAIT)
    return -1;

  return memberDefLookup(type->as.trait_.staticMethods,
                         type->as.trait_.staticMethodCount, methodName);
}

void typeTraitSetGenericParamCount(Type *type, int count) {
  type->as.trait_.genericParamCount = count;
}

int typeTraitGenericParamCount(const Type *type) {
  return type->kind == TYPE_TRAIT ? type->as.trait_.genericParamCount : 0;
}

void typeStructSetFields(Type *type, UninternedTypeMember *fields,
                         int fieldCount) {
  typeStructData(type)->fields = internMembers(fields, fieldCount);
  typeStructData(type)->fieldCount = fieldCount;
}

// The methods and trait impls of a struct or an enum, or NULL for any other
// type. A generic struct's instance has none of its own, so it gives its
// declaration's.
static TypeMethods *typeMethodsOf(Type *type) {
  if (type == NULL)
    return NULL;

  if (type->kind == TYPE_ENUM)
    return &typeEnumData(type)->methods;

  if (type->kind == TYPE_STRUCT)
    return &typeStructData(typeStructDeclaration(type))->methods;

  return NULL;
}

TypeMember *typeDeclaredAddStaticMethod(Type *type, Token name,
                                        Type *methodType, bool isPublic) {
  TypeMethods *methods = typeMethodsOf(type);
  appendMemberWithVisibility(
      &methods->staticMethods, &methods->staticMethodIsPublic,
      &methods->staticMethodCount, name, methodType, isPublic);
  return &methods->staticMethods[methods->staticMethodCount - 1];
}

TypeMember *typeDeclaredAddInstanceMethod(Type *type, Token name,
                                          Type *methodType, bool isPublic) {
  TypeMethods *methods = typeMethodsOf(type);
  appendMemberWithVisibility(
      &methods->instanceMethods, &methods->instanceMethodIsPublic,
      &methods->instanceMethodCount, name, methodType, isPublic);
  return &methods->instanceMethods[methods->instanceMethodCount - 1];
}

TypeMember *typeDeclaredAddTraitMethod(Type *type, InternedName trait,
                                       Token name, Type *methodType,
                                       bool hasSelf) {
  TypeMethods *methods = typeMethodsOf(type);
  TypeMember **members =
      hasSelf ? &methods->traitInstanceMethods : &methods->traitStaticMethods;
  int *count = hasSelf ? &methods->traitInstanceMethodCount
                       : &methods->traitStaticMethodCount;

  appendMember(members, count, name, methodType);
  (*members)[*count - 1].trait = trait;
  return &(*members)[*count - 1];
}

void typeDeclaredMarkTraitImplemented(Type *type, InternedName traitName) {
  typeDeclaredMarkTraitImplementedWithArgs(type, traitName, NULL);
}

void typeDeclaredMarkTraitImplementedWithArgs(Type *type,
                                              InternedName traitName,
                                              Type **args) {
  typeDeclaredMarkTraitImplementedGeneric(type, traitName, args, NULL);
}

void typeDeclaredMarkTraitImplementedGeneric(Type *type, InternedName traitName,
                                             Type **args, Type **params) {
  TypeMethods *methods = typeMethodsOf(type);
  int oldCount = methods->implementedTraitCount;
  int newCount = oldCount + 1;
  InternedName *newList =
      (InternedName *)typesAllocRaw(newCount * sizeof(InternedName));

  if (oldCount > 0) {
    memcpy(newList, methods->implementedTraits,
           (size_t)oldCount * sizeof(InternedName));
  }

  if (args != NULL || methods->implementedTraitArgs != NULL) {
    Type ***newArgs = (Type ***)typesAllocRaw(newCount * sizeof(Type **));
    memset(newArgs, 0, (size_t)newCount * sizeof(Type **));

    if (methods->implementedTraitArgs != NULL) {
      memcpy(newArgs, methods->implementedTraitArgs,
             (size_t)oldCount * sizeof(Type **));
    }

    newArgs[newCount - 1] = args;
    methods->implementedTraitArgs = newArgs;
  }

  if (params != NULL || methods->implementedTraitParams != NULL) {
    Type ***newParams = (Type ***)typesAllocRaw(newCount * sizeof(Type **));
    memset(newParams, 0, (size_t)newCount * sizeof(Type **));

    if (methods->implementedTraitParams != NULL) {
      memcpy(newParams, methods->implementedTraitParams,
             (size_t)oldCount * sizeof(Type **));
    }

    newParams[newCount - 1] = params;
    methods->implementedTraitParams = newParams;
  }

  newList[newCount - 1] = traitName;
  methods->implementedTraits = newList;
  methods->implementedTraitCount = newCount;
}

// The entry of `table` for `traitName`, where `table` runs parallel to the
// implemented traits
static Type **implEntry(const TypeMethods *methods, Type ***table,
                        InternedName traitName) {
  if (table == NULL)
    return NULL;

  for (int i = 0; i < methods->implementedTraitCount; i++) {
    if (internedNamesEqual(methods->implementedTraits[i], traitName))
      return table[i];
  }

  return NULL;
}

Type **typeDeclaredTraitImplParams(Type *type, InternedName traitName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return NULL;

  return implEntry(methods, methods->implementedTraitParams, traitName);
}

int typeDeclaredTraitImplCount(Type *type, InternedName traitName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return 0;

  int count = 0;

  for (int i = 0; i < methods->implementedTraitCount; i++) {
    if (internedNamesEqual(methods->implementedTraits[i], traitName))
      count++;
  }

  return count;
}

Type **typeDeclaredTraitImplArgsAt(Type *type, InternedName traitName,
                                   int index, int argCount) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return NULL;

  Type **args = NULL;
  int seen = 0;

  for (int i = 0; i < methods->implementedTraitCount; i++) {
    if (!internedNamesEqual(methods->implementedTraits[i], traitName))
      continue;

    if (seen++ == index) {
      args = methods->implementedTraitArgs == NULL
                 ? NULL
                 : methods->implementedTraitArgs[i];
      break;
    }
  }

  if (args == NULL || type->kind != TYPE_STRUCT ||
      typeGenerics(type)->typeConstructor == NULL)
    return args;

  // `impl[T] Source[T] for Box[T]` seen from `Box[i64]` gives `Source[i64]`
  int count = typeGenerics(type)->typeArgCount;
  Type **result = (Type **)typesAllocRaw((size_t)argCount * sizeof(Type *));

  for (int i = 0; i < argCount; i++) {
    result[i] = typeSubstituteGenericParams(
        args[i], typeGenerics(type)->typeArgs, count);
  }

  return result;
}

Type **typeDeclaredTraitImplArgs(Type *type, InternedName traitName,
                                 int argCount) {
  return typeDeclaredTraitImplArgsAt(type, traitName, 0, argCount);
}

bool typeDeclaredImplementsTrait(Type *type, InternedName traitName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return false;

  for (int i = 0; i < methods->implementedTraitCount; i++) {
    if (internedNamesEqual(methods->implementedTraits[i], traitName))
      return true;
  }
  return false;
}

void typeTraitSetMethods(Type *type, UninternedTypeMember *staticMethods,
                         int staticMethodCount,
                         UninternedTypeMember *instanceMethods,
                         int instanceMethodCount) {
  type->as.trait_.staticMethods =
      internMembers(staticMethods, staticMethodCount);
  type->as.trait_.staticMethodCount = staticMethodCount;
  type->as.trait_.instanceMethods =
      internMembers(instanceMethods, instanceMethodCount);
  type->as.trait_.instanceMethodCount = instanceMethodCount;
}

void typeTraitSetSupertrait(Type *type, InternedName supertraitName) {
  type->as.trait_.hasSupertrait = true;
  type->as.trait_.supertraitName = supertraitName;
}

void typeTraitMarkUnresolvedMembers(Type *type) {
  type->as.trait_.hasUnresolvedMembers = true;
}

bool typeTraitHasUnresolvedMembers(Type *type) {
  return type != NULL && type->kind == TYPE_TRAIT &&
         type->as.trait_.hasUnresolvedMembers;
}

void typeMarkTraitAsBuiltin(Type *type) { type->as.trait_.isBuiltin = true; }

bool typeTraitIsBuiltin(Type *type) {
  return type != NULL && type->kind == TYPE_TRAIT && type->as.trait_.isBuiltin;
}

Type *typeSubstituteSelf(Type *type, Type *concrete) {
  if (type == NULL)
    return NULL;

  switch (type->kind) {
  case TYPE_SELF:
    return concrete;

  case TYPE_FN: {
    Type **paramTypes = type->as.function.paramCount > 0
                            ? (Type **)typesAllocRaw(
                                  type->as.function.paramCount * sizeof(Type *))
                            : NULL;
    bool changed = false;
    for (int i = 0; i < type->as.function.paramCount; i++) {
      paramTypes[i] =
          typeSubstituteSelf(type->as.function.paramTypes[i], concrete);
      if (paramTypes[i] != type->as.function.paramTypes[i])
        changed = true;
    }
    Type *returnType =
        typeSubstituteSelf(type->as.function.returnType, concrete);
    if (!changed && returnType == type->as.function.returnType)
      return type;
    return typeFunction(paramTypes, type->as.function.paramCount, returnType);
  }

  case TYPE_LIST: {
    Type *elementType = typeSubstituteSelf(type->as.list.elementType, concrete);
    if (elementType == type->as.list.elementType)
      return type;
    return typeList(elementType);
  }

  case TYPE_ARRAY: {
    Type *elementType =
        typeSubstituteSelf(type->as.array.elementType, concrete);
    if (elementType == type->as.array.elementType)
      return type;
    return arrayWithElement(type, elementType);
  }

  case TYPE_TUPLE: {
    int count = type->as.tuple.count;
    Type **itemTypes = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
    bool changed = false;

    for (int i = 0; i < count; i++) {
      itemTypes[i] = typeSubstituteSelf(type->as.tuple.itemTypes[i], concrete);
      if (itemTypes[i] != type->as.tuple.itemTypes[i])
        changed = true;
    }

    return changed ? typeTuple(itemTypes, count) : type;
  }

  default:
    // Primitives, structs, and traits don't themselves contain Self --
    // only a signature built from them (a TYPE_FN) can.
    return type;
  }
}

Type *typeGenericParam(Token name, int index, bool isOpaque) {
  Type *type = allocType(TYPE_GENERIC_PARAM);
  type->as.genericParam.index = index;
  type->as.genericParam.name = internTokenName(name);
  type->as.genericParam.isOpaque = isOpaque;
  return type;
}

void typeGenericParamAddBound(Type *param, InternedName traitName) {
  typeGenericParamAddBoundWithArgs(param, traitName, NULL, 0);
}

void typeGenericParamAddBoundWithArgs(Type *param, InternedName traitName,
                                      Type **args, int argCount) {
  int count = param->as.genericParam.boundCount;

  for (int i = 0; i < count; i++) {
    if (internedNamesEqual(param->as.genericParam.boundTraits[i], traitName))
      return;
  }

  InternedName *traits =
      (InternedName *)typesAllocRaw((size_t)(count + 1) * sizeof(InternedName));

  for (int i = 0; i < count; i++)
    traits[i] = param->as.genericParam.boundTraits[i];

  traits[count] = traitName;

  // The argument arrays exist once any bound has arguments
  if (argCount > 0 || param->as.genericParam.boundArgs != NULL) {
    Type ***allArgs =
        (Type ***)typesAllocRaw((size_t)(count + 1) * sizeof(Type **));
    int *counts = (int *)typesAllocRaw((size_t)(count + 1) * sizeof(int));

    for (int i = 0; i < count; i++) {
      allArgs[i] = param->as.genericParam.boundArgs == NULL
                       ? NULL
                       : param->as.genericParam.boundArgs[i];
      counts[i] = param->as.genericParam.boundArgCounts == NULL
                      ? 0
                      : param->as.genericParam.boundArgCounts[i];
    }

    allArgs[count] = argCount > 0 ? args : NULL;
    counts[count] = argCount;
    param->as.genericParam.boundArgs = allArgs;
    param->as.genericParam.boundArgCounts = counts;
  }

  param->as.genericParam.boundTraits = traits;
  param->as.genericParam.boundCount = count + 1;
}

Type **typeGenericParamBoundArgs(const Type *param, int index) {
  if (param->as.genericParam.boundArgs == NULL)
    return NULL;

  return param->as.genericParam.boundArgs[index];
}

int typeGenericParamBoundArgCount(const Type *param, int index) {
  if (param->as.genericParam.boundArgCounts == NULL)
    return 0;

  return param->as.genericParam.boundArgCounts[index];
}

Type *typeFindGenericParam(Type *type, int index) {
  if (type == NULL)
    return NULL;

  switch (type->kind) {
  case TYPE_GENERIC_PARAM:
    return !type->as.genericParam.isOpaque &&
                   type->as.genericParam.index == index
               ? type
               : NULL;

  case TYPE_LIST:
    return typeFindGenericParam(type->as.list.elementType, index);

  case TYPE_ENUM:
  case TYPE_STRUCT:
    for (int i = 0; i < typeGenerics(type)->typeArgCount; i++) {
      Type *found =
          typeFindGenericParam(typeGenerics(type)->typeArgs[i], index);
      if (found != NULL)
        return found;
    }
    return NULL;

  case TYPE_TUPLE:
    for (int i = 0; i < type->as.tuple.count; i++) {
      Type *found = typeFindGenericParam(type->as.tuple.itemTypes[i], index);
      if (found != NULL)
        return found;
    }
    return NULL;

  case TYPE_ARRAY: {
    Type *found = typeFindGenericParam(type->as.array.elementType, index);
    return found != NULL
               ? found
               : typeFindGenericParam(type->as.array.lengthParam, index);
  }

  case TYPE_FN: {
    for (int i = 0; i < type->as.function.paramCount; i++) {
      Type *found =
          typeFindGenericParam(type->as.function.paramTypes[i], index);
      if (found != NULL)
        return found;
    }
    return typeFindGenericParam(type->as.function.returnType, index);
  }

  default:
    return NULL;
  }
}

int typeGenericParamCount(Type *type) {
  if (type == NULL)
    return 0;

  switch (type->kind) {
  case TYPE_GENERIC_PARAM:
    return type->as.genericParam.isOpaque ? 0 : type->as.genericParam.index + 1;

  case TYPE_LIST:
    return typeGenericParamCount(type->as.list.elementType);

  case TYPE_ENUM:
  case TYPE_STRUCT: {
    int count = 0;

    for (int i = 0; i < typeGenerics(type)->typeArgCount; i++) {
      int argCount = typeGenericParamCount(typeGenerics(type)->typeArgs[i]);
      if (argCount > count)
        count = argCount;
    }

    return count;
  }

  case TYPE_TUPLE: {
    int count = 0;

    for (int i = 0; i < type->as.tuple.count; i++) {
      int itemCount = typeGenericParamCount(type->as.tuple.itemTypes[i]);
      if (itemCount > count)
        count = itemCount;
    }

    return count;
  }

  case TYPE_ARRAY: {
    int count = typeGenericParamCount(type->as.array.elementType);

    int lengthCount = typeGenericParamCount(type->as.array.lengthParam);
    if (lengthCount > count)
      count = lengthCount;

    return count;
  }

  case TYPE_FN: {
    int count = typeGenericParamCount(type->as.function.returnType);

    for (int i = 0; i < type->as.function.paramCount; i++) {
      int paramCount = typeGenericParamCount(type->as.function.paramTypes[i]);
      if (paramCount > count)
        count = paramCount;
    }

    return count;
  }

  default:
    return 0;
  }
}

// Fills the slot of the length `param` with the length of `actual`
static void bindLength(Type *param, Type *actual, Type **bindings, int count) {
  if (param == NULL || param->as.genericParam.isOpaque)
    return;

  int index = param->as.genericParam.index;
  Type *actualParam = actual->as.array.lengthParam;

  // A length that nothing filled yet says nothing
  if (index >= count || bindings[index] != NULL ||
      (actualParam != NULL && !actualParam->as.genericParam.isOpaque))
    return;

  bindings[index] = arrayWithElement(actual, NULL);
}

void typeBindGenericParams(Type *pattern, Type *actual, Type **bindings,
                           int count) {
  if (pattern == NULL || actual == NULL)
    return;

  switch (pattern->kind) {
  case TYPE_GENERIC_PARAM: {
    int index = pattern->as.genericParam.index;

    if (pattern->as.genericParam.isOpaque)
      return;

    if (index < count && bindings[index] == NULL)
      bindings[index] = actual;
    return;
  }

  case TYPE_LIST:
    if (actual->kind == TYPE_LIST)
      typeBindGenericParams(pattern->as.list.elementType,
                            actual->as.list.elementType, bindings, count);
    return;

  case TYPE_ENUM:
  case TYPE_STRUCT:
    if (actual->kind != pattern->kind || !sameDeclaration(pattern, actual) ||
        typeGenerics(pattern)->typeArgCount !=
            typeGenerics(actual)->typeArgCount)
      return;

    for (int i = 0; i < typeGenerics(pattern)->typeArgCount; i++) {
      typeBindGenericParams(typeGenerics(pattern)->typeArgs[i],
                            typeGenerics(actual)->typeArgs[i], bindings, count);
    }
    return;

  case TYPE_ARRAY:
    if (actual->kind != TYPE_ARRAY)
      return;

    typeBindGenericParams(pattern->as.array.elementType,
                          actual->as.array.elementType, bindings, count);

    bindLength(pattern->as.array.lengthParam, actual, bindings, count);
    return;

  case TYPE_TUPLE:
    if (actual->kind != TYPE_TUPLE ||
        actual->as.tuple.count != pattern->as.tuple.count)
      return;

    for (int i = 0; i < pattern->as.tuple.count; i++) {
      typeBindGenericParams(pattern->as.tuple.itemTypes[i],
                            actual->as.tuple.itemTypes[i], bindings, count);
    }
    return;

  case TYPE_FN:
    if (actual->kind != TYPE_FN ||
        actual->as.function.paramCount != pattern->as.function.paramCount)
      return;

    for (int i = 0; i < pattern->as.function.paramCount; i++) {
      typeBindGenericParams(pattern->as.function.paramTypes[i],
                            actual->as.function.paramTypes[i], bindings, count);
    }

    typeBindGenericParams(pattern->as.function.returnType,
                          actual->as.function.returnType, bindings, count);
    return;

  default:
    return;
  }
}

bool typeIsFullyKnown(const Type *type) {
  if (type == NULL)
    return false;

  switch (type->kind) {
  case TYPE_LIST:
    return typeIsFullyKnown(type->as.list.elementType);
  case TYPE_ARRAY:
    return typeIsFullyKnown(type->as.array.elementType);
  case TYPE_TUPLE:
    for (int i = 0; i < type->as.tuple.count; i++) {
      if (!typeIsFullyKnown(type->as.tuple.itemTypes[i]))
        return false;
    }
    return true;
  case TYPE_ENUM:
  case TYPE_STRUCT:
    for (int i = 0; i < typeGenerics(type)->typeArgCount; i++) {
      if (!typeIsFullyKnown(typeGenerics(type)->typeArgs[i]))
        return false;
    }
    return true;
  case TYPE_FN:
    for (int i = 0; i < type->as.function.paramCount; i++) {
      if (!typeIsFullyKnown(type->as.function.paramTypes[i]))
        return false;
    }
    return typeIsFullyKnown(type->as.function.returnType);
  default:
    return true;
  }
}

bool typeHasOpaqueGenericParam(const Type *type) {
  if (type == NULL)
    return false;

  switch (type->kind) {
  case TYPE_GENERIC_PARAM:
    return type->as.genericParam.isOpaque;
  case TYPE_LIST:
    return typeHasOpaqueGenericParam(type->as.list.elementType);
  case TYPE_ARRAY:
    return typeHasOpaqueGenericParam(type->as.array.elementType) ||
           typeHasOpaqueGenericParam(type->as.array.lengthParam);
  case TYPE_TUPLE:
    for (int i = 0; i < type->as.tuple.count; i++) {
      if (typeHasOpaqueGenericParam(type->as.tuple.itemTypes[i]))
        return true;
    }
    return false;
  case TYPE_ENUM:
  case TYPE_STRUCT:
    for (int i = 0; i < typeGenerics(type)->typeArgCount; i++) {
      if (typeHasOpaqueGenericParam(typeGenerics(type)->typeArgs[i]))
        return true;
    }
    return false;
  case TYPE_FN:
    for (int i = 0; i < type->as.function.paramCount; i++) {
      if (typeHasOpaqueGenericParam(type->as.function.paramTypes[i]))
        return true;
    }
    return typeHasOpaqueGenericParam(type->as.function.returnType);
  default:
    return false;
  }
}

// Replaces each generic parameter with its slot. An empty slot keeps the
// parameter, or makes it unknown when `eraseEmpty`.
static Type *substituteGenericParams(Type *type, Type **bindings, int count,
                                     bool eraseEmpty) {
  if (type == NULL)
    return NULL;

  switch (type->kind) {
  case TYPE_GENERIC_PARAM: {
    int index = type->as.genericParam.index;
    Type *bound = index < count ? bindings[index] : NULL;

    if (type->as.genericParam.isOpaque)
      return type;

    if (bound != NULL)
      return bound;

    return eraseEmpty ? NULL : type;
  }

  case TYPE_LIST: {
    Type *elementType = substituteGenericParams(type->as.list.elementType,
                                                bindings, count, eraseEmpty);

    if (elementType == type->as.list.elementType)
      return type;

    return typeList(elementType);
  }

  case TYPE_ENUM:
  case TYPE_STRUCT: {
    int argCount = typeGenerics(type)->typeArgCount;
    if (argCount == 0)
      return type;

    Type **typeArgs = (Type **)typesAllocRaw((size_t)argCount * sizeof(Type *));
    bool changed = false;

    for (int i = 0; i < argCount; i++) {
      typeArgs[i] = substituteGenericParams(typeGenerics(type)->typeArgs[i],
                                            bindings, count, eraseEmpty);
      if (typeArgs[i] != typeGenerics(type)->typeArgs[i])
        changed = true;
    }

    if (!changed)
      return type;

    return typeDeclaredInstance(typeGenerics(type)->typeConstructor, typeArgs,
                                argCount);
  }

  case TYPE_ARRAY: {
    Type *elementType = substituteGenericParams(type->as.array.elementType,
                                                bindings, count, eraseEmpty);
    Type *param = type->as.array.lengthParam;
    Type *bound = NULL;

    if (param != NULL && !param->as.genericParam.isOpaque &&
        param->as.genericParam.index < count)
      bound = bindings[param->as.genericParam.index];

    if (bound == NULL) {
      return elementType == type->as.array.elementType
                 ? type
                 : arrayWithElement(type, elementType);
    }

    // The slot holds the length, or the parameter that stands for it
    if (bound->kind == TYPE_GENERIC_PARAM)
      return typeArrayOfParam(elementType, bound);

    return arrayWithElement(bound, elementType);
  }

  case TYPE_TUPLE: {
    int itemCount = type->as.tuple.count;
    Type **itemTypes =
        (Type **)typesAllocRaw((size_t)itemCount * sizeof(Type *));
    bool changed = false;

    for (int i = 0; i < itemCount; i++) {
      itemTypes[i] = substituteGenericParams(type->as.tuple.itemTypes[i],
                                             bindings, count, eraseEmpty);
      if (itemTypes[i] != type->as.tuple.itemTypes[i])
        changed = true;
    }

    return changed ? typeTuple(itemTypes, itemCount) : type;
  }

  case TYPE_FN: {
    int paramCount = type->as.function.paramCount;
    Type **paramTypes =
        paramCount > 0
            ? (Type **)typesAllocRaw((size_t)paramCount * sizeof(Type *))
            : NULL;
    bool changed = false;

    for (int i = 0; i < paramCount; i++) {
      paramTypes[i] = substituteGenericParams(type->as.function.paramTypes[i],
                                              bindings, count, eraseEmpty);
      if (paramTypes[i] != type->as.function.paramTypes[i])
        changed = true;
    }

    Type *returnType = substituteGenericParams(type->as.function.returnType,
                                               bindings, count, eraseEmpty);

    if (!changed && returnType == type->as.function.returnType)
      return type;

    return typeFunction(paramTypes, paramCount, returnType);
  }

  default:
    return type;
  }
}

Type *typeSubstituteGenericParams(Type *type, Type **bindings, int count) {
  return substituteGenericParams(type, bindings, count, false);
}

Type *typeEraseGenericParams(Type *type) {
  return substituteGenericParams(type, NULL, 0, true);
}

void typeDeclaredSetGenericParamCount(Type *type, int count) {
  typeGenerics(type)->genericParamCount = count;
}

int typeDeclaredGenericParamCount(const Type *type) {
  return type != NULL && typeIsDeclared(type)
             ? typeGenerics(type)->genericParamCount
             : 0;
}

bool typeDeclaredIsGeneric(Type *type) {
  return type != NULL && typeIsDeclared(type) &&
         typeGenerics(type)->genericParamCount > 0;
}

bool typeStructIsGeneric(Type *type) {
  return type != NULL && type->kind == TYPE_STRUCT &&
         typeGenerics(type)->genericParamCount > 0;
}

void typeDeclaredSetGenericParams(Type *type, Type **params) {
  typeGenerics(type)->genericParams = params;
}

Type *typeStructInstance(Type *base, Type **typeArgs, int typeArgCount) {
  Type *type = allocType(TYPE_STRUCT);
  typeStructData(type)->name = typeStructData(base)->name;
  typeGenerics(type)->typeConstructor = base;
  typeGenerics(type)->typeArgCount = typeArgCount;

  if (typeArgCount > 0) {
    typeGenerics(type)->typeArgs =
        (Type **)typesAllocRaw((size_t)typeArgCount * sizeof(Type *));
    memcpy(typeGenerics(type)->typeArgs, typeArgs,
           (size_t)typeArgCount * sizeof(Type *));
  }

  return type;
}

Type *typeEnumInstance(Type *base, Type **typeArgs, int typeArgCount) {
  Type *type = allocType(TYPE_ENUM);
  typeGenerics(type)->typeConstructor = base;
  typeGenerics(type)->typeArgCount = typeArgCount;

  if (typeArgCount > 0) {
    typeGenerics(type)->typeArgs =
        (Type **)typesAllocRaw((size_t)typeArgCount * sizeof(Type *));
    memcpy(typeGenerics(type)->typeArgs, typeArgs,
           (size_t)typeArgCount * sizeof(Type *));
  }

  return type;
}

Type *typeDeclaredInstance(Type *base, Type **typeArgs, int typeArgCount) {
  return base->kind == TYPE_ENUM
             ? typeEnumInstance(base, typeArgs, typeArgCount)
             : typeStructInstance(base, typeArgs, typeArgCount);
}

Type *typeStructDeclaration(Type *type) {
  assert(type->kind == TYPE_STRUCT);
  return typeGenerics(type)->typeConstructor != NULL
             ? typeGenerics(type)->typeConstructor
             : type;
}

Type *typeDeclaration(Type *type) {
  assert(typeIsDeclared(type));
  Type *constructor = typeGenerics(type)->typeConstructor;
  return constructor != NULL ? constructor : type;
}

// A member found on a declaration, as seen from `type`: for an instance such
// as `Box[f64]`, its type arguments stand in for the declaration's parameters.
static Type *instantiateMember(Type *type, Type *member) {
  if (member == NULL ||
      (type->kind != TYPE_STRUCT && type->kind != TYPE_ENUM) ||
      typeGenerics(type)->typeConstructor == NULL)
    return member;

  return typeSubstituteGenericParams(member, typeGenerics(type)->typeArgs,
                                     typeGenerics(type)->typeArgCount);
}

void typeDeclaredMarkUnresolvedMembers(Type *type) {
  if (type->kind == TYPE_ENUM)
    typeEnumData(type)->hasUnresolvedMembers = true;
  else
    typeStructData(type)->hasUnresolvedMembers = true;
}

bool typeDeclaredHasUnresolvedMembers(Type *type) {
  if (type == NULL)
    return false;

  if (type->kind == TYPE_ENUM)
    return typeEnumData(type)->hasUnresolvedMembers;

  return type->kind == TYPE_STRUCT &&
         typeStructData(typeStructDeclaration(type))->hasUnresolvedMembers;
}

bool typesEqual(const Type *a, const Type *b) {
  if (a == b)
    return true;
  if (a == NULL || b == NULL)
    return false;
  if (a->kind != b->kind)
    return false;

  switch (a->kind) {
  case TYPE_UNIT:
  case TYPE_NEVER:
  case TYPE_UNKNOWN:
  case TYPE_BOOL:
  case TYPE_STRING:
  case TYPE_SELF:
    return true;

  case TYPE_NUMBER:
    return a->as.number.kind == b->as.number.kind;

  case TYPE_STRUCT:
  case TYPE_ENUM:
    if (!sameDeclaration(a, b) ||
        typeGenerics(a)->typeArgCount != typeGenerics(b)->typeArgCount)
      return false;

    for (int i = 0; i < typeGenerics(a)->typeArgCount; i++) {
      if (!typesEqual(typeGenerics(a)->typeArgs[i],
                      typeGenerics(b)->typeArgs[i]))
        return false;
    }
    return true;

  case TYPE_TRAIT:
    // Each trait has one Type, which the check at the top already compared
    return false;

  case TYPE_FN:
    // Structural Equality
    if (a->as.function.paramCount != b->as.function.paramCount)
      return false;
    for (int i = 0; i < a->as.function.paramCount; i++) {
      if (!typesEqual(a->as.function.paramTypes[i],
                      b->as.function.paramTypes[i]))
        return false;
    }
    return typesEqual(a->as.function.returnType, b->as.function.returnType);

  case TYPE_LIST:
    return typesEqual(a->as.list.elementType, b->as.list.elementType);

  case TYPE_ARRAY:
    return lengthsEqual(a, b) &&
           typesEqual(a->as.array.elementType, b->as.array.elementType);

  case TYPE_TUPLE:
    if (a->as.tuple.count != b->as.tuple.count)
      return false;
    for (int i = 0; i < a->as.tuple.count; i++) {
      if (!typesEqual(a->as.tuple.itemTypes[i], b->as.tuple.itemTypes[i]))
        return false;
    }
    return true;

  case TYPE_GENERIC_PARAM:
    // Opaque parameters are equal only to themselves, which the check at the
    // top already caught
    if (a->as.genericParam.isOpaque || b->as.genericParam.isOpaque)
      return false;
    return a->as.genericParam.index == b->as.genericParam.index;
  }

  return false; // unreachable
}

static Type *memberLookup(TypeMember *members, int count, Token name) {
  for (int i = 0; i < count; i++) {
    if (internedNameEqualsToken(members[i].name, name))
      return members[i].type;
  }
  return NULL;
}

Type *typeStructFieldLookup(Type *type, Token fieldName) {
  if (type == NULL || type->kind != TYPE_STRUCT)
    return NULL;
  Type *declaration = typeStructDeclaration(type);
  return instantiateMember(
      type, memberLookup(typeStructData(declaration)->fields,
                         typeStructData(declaration)->fieldCount, fieldName));
}

void typeStructSetDef(Type *type, int def) { typeStructData(type)->def = def; }

int typeStructDef(Type *type) {
  if (type == NULL || type->kind != TYPE_STRUCT)
    return -1;

  return typeStructData(typeStructDeclaration(type))->def;
}

void typeStructSetFieldDef(Type *type, int index, int def) {
  assert(index >= 0 && index < typeStructData(type)->fieldCount);
  typeStructData(type)->fields[index].def = def;
}

void typeStructSetFieldPublic(Type *type, int index, bool isPublic) {
  assert(index >= 0 && index < typeStructData(type)->fieldCount);
  typeStructData(type)->fields[index].isPublic = isPublic;
}

bool typeStructFieldIsPublic(Type *type, Token fieldName) {
  if (type == NULL || type->kind != TYPE_STRUCT)
    return true;

  StructData *declaration = typeStructData(typeStructDeclaration(type));

  for (int i = 0; i < declaration->fieldCount; i++) {
    if (internedNameEqualsToken(declaration->fields[i].name, fieldName))
      return declaration->fields[i].isPublic;
  }

  return true;
}

int typeStructFieldDef(Type *type, Token fieldName) {
  if (type == NULL || type->kind != TYPE_STRUCT)
    return -1;

  StructData *declaration = typeStructData(typeStructDeclaration(type));

  for (int i = 0; i < declaration->fieldCount; i++) {
    if (internedNameEqualsToken(declaration->fields[i].name, fieldName))
      return declaration->fields[i].def;
  }

  return -1;
}

Type *typeDeclaredInstanceMethodLookup(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return NULL;

  return instantiateMember(type, memberLookup(methods->instanceMethods,
                                              methods->instanceMethodCount,
                                              methodName));
}

Type *typeDeclaredStaticMethodLookup(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return NULL;

  return instantiateMember(type, memberLookup(methods->staticMethods,
                                              methods->staticMethodCount,
                                              methodName));
}

static int memberDefLookup(TypeMember *members, int count, Token name) {
  for (int i = 0; i < count; i++) {
    if (internedNameEqualsToken(members[i].name, name))
      return members[i].def;
  }
  return -1;
}

int typeDeclaredInstanceMethodDef(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);
  return methods == NULL
             ? -1
             : memberDefLookup(methods->instanceMethods,
                               methods->instanceMethodCount, methodName);
}

int typeDeclaredTraitMethodDefOf(Type *type, InternedName trait,
                                 Token methodName, bool hasSelf) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return -1;

  TypeMember *members =
      hasSelf ? methods->traitInstanceMethods : methods->traitStaticMethods;
  int count = hasSelf ? methods->traitInstanceMethodCount
                      : methods->traitStaticMethodCount;

  for (int i = 0; i < count; i++) {
    if (internedNamesEqual(members[i].trait, trait) &&
        internedNameEqualsToken(members[i].name, methodName))
      return members[i].def;
  }

  return -1;
}

int typeDeclaredStaticMethodDef(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);
  return methods == NULL
             ? -1
             : memberDefLookup(methods->staticMethods,
                               methods->staticMethodCount, methodName);
}

int typeDeclaredTraitInstanceMethodDef(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);
  return methods == NULL
             ? -1
             : memberDefLookup(methods->traitInstanceMethods,
                               methods->traitInstanceMethodCount, methodName);
}

int typeDeclaredTraitStaticMethodDef(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);
  return methods == NULL
             ? -1
             : memberDefLookup(methods->traitStaticMethods,
                               methods->traitStaticMethodCount, methodName);
}

static bool memberIsPublicLookup(TypeMember *members, bool *isPublicArray,
                                 int count, Token name) {
  for (int i = 0; i < count; i++) {
    if (internedNameEqualsToken(members[i].name, name))
      return isPublicArray[i];
  }

  return false;
}

const struct Module *typeDeclaredModule(Type *type) {
  Type *declaration = typeDeclaration(type);

  return declaration->kind == TYPE_ENUM ? typeEnumData(declaration)->module
                                        : typeStructData(declaration)->module;
}

static const struct Module *moduleOfMember(const TypeMember *members, int count,
                                           Token name) {
  for (int i = 0; i < count; i++) {
    if (internedNameEqualsToken(members[i].name, name))
      return members[i].module;
  }

  return NULL;
}

const struct Module *typeDeclaredMemberModule(Type *type, Token name,
                                              bool isStatic) {
  Type *declaration = typeDeclaration(type);

  if (!isStatic && typeStructFieldLookup(declaration, name) != NULL)
    return typeDeclaredModule(declaration);

  const TypeMethods *methods = typeMethodsOf(declaration);

  return isStatic ? moduleOfMember(methods->staticMethods,
                                   methods->staticMethodCount, name)
                  : moduleOfMember(methods->instanceMethods,
                                   methods->instanceMethodCount, name);
}

bool typeDeclaredInstanceMethodIsPublic(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return false;

  return memberIsPublicLookup(methods->instanceMethods,
                              methods->instanceMethodIsPublic,
                              methods->instanceMethodCount, methodName);
}

bool typeDeclaredStaticMethodIsPublic(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return false;

  return memberIsPublicLookup(methods->staticMethods,
                              methods->staticMethodIsPublic,
                              methods->staticMethodCount, methodName);
}

Type *typeDeclaredTraitInstanceMethodLookup(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return NULL;

  return instantiateMember(type, memberLookup(methods->traitInstanceMethods,
                                              methods->traitInstanceMethodCount,
                                              methodName));
}

Type *typeDeclaredTraitStaticMethodLookup(Type *type, Token methodName) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return NULL;

  return instantiateMember(type, memberLookup(methods->traitStaticMethods,
                                              methods->traitStaticMethodCount,
                                              methodName));
}

Type *typeDeclaredTraitMethodOf(Type *type, InternedName trait,
                                Token methodName, bool hasSelf) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return NULL;

  TypeMember *members =
      hasSelf ? methods->traitInstanceMethods : methods->traitStaticMethods;
  int count = hasSelf ? methods->traitInstanceMethodCount
                      : methods->traitStaticMethodCount;

  for (int i = 0; i < count; i++) {
    if (internedNamesEqual(members[i].trait, trait) &&
        internedNameEqualsToken(members[i].name, methodName))
      return instantiateMember(type, members[i].type);
  }

  return NULL;
}

int typeDeclaredTraitInstanceMethodCandidates(Type *type, Token methodName,
                                              InternedName *keys,
                                              Type **methods, int max) {
  TypeMethods *declared = typeMethodsOf(type);

  if (declared == NULL)
    return 0;

  int found = 0;

  for (int i = 0; i < declared->traitInstanceMethodCount; i++) {
    TypeMember *member = &declared->traitInstanceMethods[i];

    if (!internedNameEqualsToken(member->name, methodName))
      continue;

    if (found < max) {
      keys[found] = member->trait;
      methods[found] = instantiateMember(type, member->type);
    }

    found++;
  }

  return found;
}

int typeDeclaredTraitInstanceMethodTraits(Type *type, Token methodName,
                                          InternedName *first,
                                          InternedName *second) {
  TypeMethods *methods = typeMethodsOf(type);

  if (methods == NULL)
    return 0;

  int found = 0;

  for (int i = 0; i < methods->traitInstanceMethodCount; i++) {
    TypeMember *member = &methods->traitInstanceMethods[i];

    if (!internedNameEqualsToken(member->name, methodName))
      continue;

    if (found == 0)
      *first = member->trait;
    else if (found == 1)
      *second = member->trait;

    found++;
  }

  return found;
}

Type *typeTraitInstanceMethodLookup(Type *type, Token methodName) {
  if (type == NULL || type->kind != TYPE_TRAIT)
    return NULL;

  return memberLookup(type->as.trait_.instanceMethods,
                      type->as.trait_.instanceMethodCount, methodName);
}

Type *typeTraitStaticMethodLookup(Type *type, Token methodName) {
  if (type == NULL || type->kind != TYPE_TRAIT)
    return NULL;
  return memberLookup(type->as.trait_.staticMethods,
                      type->as.trait_.staticMethodCount, methodName);
}

int typeTraitInstanceMethodCount(Type *type) {
  if (type == NULL || type->kind != TYPE_TRAIT)
    return 0;
  return type->as.trait_.instanceMethodCount;
}

TypeMember typeTraitInstanceMethodAt(Type *type, int index) {
  return type->as.trait_.instanceMethods[index];
}

int typeTraitStaticMethodCount(Type *type) {
  if (type == NULL || type->kind != TYPE_TRAIT)
    return 0;
  return type->as.trait_.staticMethodCount;
}

TypeMember typeTraitStaticMethodAt(Type *type, int index) {
  return type->as.trait_.staticMethods[index];
}

// Whether an unbound printer is running, so an array length or type parameter
// that no value has filled in is written as `_`
static bool blankUnboundLengths = false;
static bool blankUnboundParams = false;

static void appendArrayLength(StrBuf *sb, const Type *array) {
  const Type *param = array->as.array.lengthParam;
  char text[256];

  if (param != NULL && blankUnboundLengths &&
      !param->as.genericParam.isOpaque) {
    snprintf(text, sizeof(text), "_");
  } else if (param != NULL) {
    snprintf(text, sizeof(text), "%.*s", param->as.genericParam.name.length,
             internedNameChars(param->as.genericParam.name));
  } else {
    snprintf(text, sizeof(text), "%d", array->as.array.length);
  }

  sb_append(sb, text);
}

static void appendTypeName(StrBuf *sb, Type *type) {
  if (type == NULL) {
    sb_append(sb, "<unknown>");
    return;
  }

  switch (type->kind) {
  case TYPE_UNIT:
    sb_append(sb, "unit");
    break;
  case TYPE_NEVER:
    sb_append(sb, "never");
    break;
  case TYPE_UNKNOWN:
    sb_append(sb, UNKNOWN_TYPE_NAME);
    break;
  case TYPE_BOOL:
    sb_append(sb, "bool");
    break;
  case TYPE_STRING:
    sb_append(sb, "string");
    break;
  case TYPE_NUMBER:
    if (type == anyIntegerSingleton)
      sb_append(sb, "integer");
    else
      sb_append(sb, type->as.number.kind == NUMBER_KIND_COUNT
                        ? "number"
                        : numberKindInfo(type->as.number.kind)->name);
    break;
  case TYPE_ENUM:
  case TYPE_STRUCT:
    sb_appendf(sb, "%.*s", typeDeclaredName(type).length,
               internedNameChars(typeDeclaredName(type)));
    if (typeGenerics(type)->typeArgCount > 0) {
      sb_append(sb, "[");
      for (int i = 0; i < typeGenerics(type)->typeArgCount; i++) {
        if (i > 0)
          sb_append(sb, ", ");
        appendTypeName(sb, typeGenerics(type)->typeArgs[i]);
      }
      sb_append(sb, "]");
    }
    break;
  case TYPE_TRAIT:
    sb_appendf(sb, "%.*s", type->as.trait_.name.length,
               internedNameChars(type->as.trait_.name));
    break;
  case TYPE_SELF:
    sb_append(sb, "Self");
    break;
  case TYPE_FN:
    sb_append(sb, "fun (");
    for (int i = 0; i < type->as.function.paramCount; i++) {
      if (i > 0)
        sb_append(sb, ", ");
      appendTypeName(sb, type->as.function.paramTypes[i]);
    }
    sb_append(sb, ") => ");
    appendTypeName(sb, type->as.function.returnType);
    break;
  case TYPE_LIST:
    sb_append(sb, "[");
    appendTypeName(sb, type->as.list.elementType);
    sb_append(sb, "]");
    break;
  case TYPE_ARRAY:
    sb_append(sb, "[");
    appendTypeName(sb, type->as.array.elementType);
    sb_append(sb, "; ");
    appendArrayLength(sb, type);
    sb_append(sb, "]");
    break;
  case TYPE_TUPLE:
    sb_append(sb, "(");
    for (int i = 0; i < type->as.tuple.count; i++) {
      if (i > 0)
        sb_append(sb, ", ");
      appendTypeName(sb, type->as.tuple.itemTypes[i]);
    }
    if (type->as.tuple.count == 1)
      sb_append(sb, ",");
    sb_append(sb, ")");
    break;
  case TYPE_GENERIC_PARAM:
    if (blankUnboundParams && !type->as.genericParam.isOpaque)
      sb_append(sb, "_");
    else
      sb_appendf(sb, "%.*s", type->as.genericParam.name.length,
                 internedNameChars(type->as.genericParam.name));
    break;
  }
}

const char *typeToStringUnbound(Type *type) {
  blankUnboundLengths = true;
  blankUnboundParams = true;
  const char *result = typeToString(type);
  blankUnboundLengths = false;
  blankUnboundParams = false;
  return result;
}

const char *typeToStringUnboundLengths(Type *type) {
  blankUnboundLengths = true;
  const char *result = typeToString(type);
  blankUnboundLengths = false;
  return result;
}

const char *typeToString(Type *type) {
  StrBuf sb;
  sb_init(&sb);

  appendTypeName(&sb, type);

  char *result = (char *)typesAllocRaw(sb.len + 1);
  memcpy(result, sb.data, sb.len + 1);

  sb_free(&sb);
  return result;
}
