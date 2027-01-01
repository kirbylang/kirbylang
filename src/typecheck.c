#include <assert.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "decl.h"
#include "definite_assignment.h"
#include "error_position.h"
#include "match_check.h"
#include "modules.h"
#include "native_signatures.h"
#include "object.h"
#include "source_error.h"
#include "strbuf.h"
#include "stringset.h"
#include "type_info.h"
#include "typecheck.h"

// Set when a declaration of the program did not parse in full
static bool typchkHasBrokenTraitMethod = false;
static bool typchkHasBrokenTypeDecl = false;
static bool typchkHasParseError = false;
static bool hadError = false;

// While above zero, errors are neither printed nor counted. It lets the checker
// type an expression only to look at its type.
static int typchkMuteDepth = 0;
// Above zero in a value given to an unknown struct or field
static int typchkNoTypeDepth = 0;

// How many errors have been reported, so a caller can tell whether a check
// found any
static int typchkErrorCount = 0;

// What the whole of a value is, when that says why it has its expected type
typedef enum {
  SUBJECT_NONE,
  SUBJECT_ARGUMENT,
  SUBJECT_FIELD,         // of the struct type `owner`
  SUBJECT_LITERAL_FIELD, // of `owner`, a generic struct as declared
  SUBJECT_VARIABLE,
  SUBJECT_VARIANT_VALUE, // `name`, a value a variant holds
  SUBJECT_RETURN,        // of the function `name`
} Subject;

// Why a value is expected to have a type, said after a mismatch. A value with
// no reason has every field empty.
typedef struct {
  // The expected type as declared, which still names the generic parameters
  // filled in by earlier values or by `owner`, or NULL
  Type *declared;
  // What `declared` is expected to be with those filled in, or the type of the
  // subject, or NULL
  Type *expected;
  // The struct, list or array whose member or item is being given a value, or
  // NULL. It fills the first `ownerParamCount` parameters of `declared`.
  Type *owner;
  int ownerParamCount;
  Subject subject;
  // The subject's name, or NULL for an argument of an unnamed callee
  const Token *name;
  int position; // of an argument, counting from 1
} Reason;

static const Reason NO_REASON = {0};

#ifdef KIRBY_TEST
static int explanationCount = 0;

int typchkExplanationCount(void) { return explanationCount; }
#endif

// Types whose declaration did not parse in full, by name
static StringSet typchkBrokenTypeNames;

// Whether `message` says a type is unknown that is declared by source that
// did not parse in full
static bool typchkNamesBrokenType(const char *message) {
  static const char *prefixes[] = {"Unknown type '", "Unknown struct '",
                                   "Unknown enum '", "Unknown trait '"};

  for (int i = 0; i < 4; i++) {
    size_t length = strlen(prefixes[i]);

    if (strncmp(message, prefixes[i], length) == 0) {
      const char *name = message + length;
      const char *end = strchr(name, '\'');

      return end != NULL &&
             stringSetContains(&typchkBrokenTypeNames, name, (int)(end - name));
    }
  }

  return false;
}

// True for a message that names something the source leaves out, so the parse
// error already covers it
static bool typchkNamesMissingText(const char *message) {
  return strstr(message, UNKNOWN_TYPE_NAME) != NULL ||
         typchkNamesBrokenType(message);
}

// True for an error that only asks for a type, in a value that would have got
// one from an unknown struct or field, or from a signature with a
// type error
static bool typchkAsksForMissingType(const char *message) {
  return typchkNoTypeDepth > 0 &&
         (strncmp(message, "Can't tell", 10) == 0 ||
          strncmp(message, "Can't infer", 11) == 0 ||
          strncmp(message, "Integer literal is too large for i64", 36) == 0);
}

void typchkErrorAtToken(Token *token, const char *message) {
  if (typchkMuteDepth > 0)
    return;

  hadError = true;
  typchkErrorCount++;

  // The parse error already reports a name that the source leaves out
  if (token->length == 0 && token->type != TOKEN_EOF)
    return;

  if (!typchkNamesMissingText(message) && !typchkAsksForMissingType(message))
    sourceErrorAtToken(token, message);
}

// Formats a message of any length. It lasts as long as the types do.
static char *typchkFormatArgs(const char *fmt, va_list args) {
  va_list measure;
  va_copy(measure, args);
  int length = vsnprintf(NULL, 0, fmt, measure);
  va_end(measure);

  char *message = (char *)typesAllocRaw((size_t)length + 1);
  vsnprintf(message, (size_t)length + 1, fmt, args);
  return message;
}

void typchkErrorAtTokenFmt(Token *token, const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  char *message = typchkFormatArgs(fmt, args);
  va_end(args);
  typchkErrorAtToken(token, message);
}

static void typchkErrorAtNode(AstNode *node, const char *message) {
  if (typchkMuteDepth > 0)
    return;

  hadError = true;
  typchkErrorCount++;

  // An error about a node that did not parse is about what is missing from it
  if (!node->broken && !typchkNamesMissingText(message) &&
      !typchkAsksForMissingType(message))
    sourceErrorAtSpan(node->span, NULL, 0, message);
}

static void typchkErrorAtNodeFmt(AstNode *node, const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  char *message = typchkFormatArgs(fmt, args);
  va_end(args);
  typchkErrorAtNode(node, message);
}

// A type as named in an "Expected ..." message. A type parameter is called one,
// because it can have the same name as another type.
static const char *typchkMismatchName(Type *type) {
  const char *name = typeToStringUnbound(type);

  if (type == NULL || type->kind != TYPE_GENERIC_PARAM)
    return name;

  const char *prefix = "type parameter ";
  size_t size = strlen(prefix) + strlen(name) + 1;
  char *result = (char *)typesAllocRaw(size);
  snprintf(result, size, "%s%s", prefix, name);
  return result;
}

static const char *typchkFormat(const char *fmt, ...) {
  va_list args;
  va_start(args, fmt);
  char *message = typchkFormatArgs(fmt, args);
  va_end(args);
  return message;
}

// Whether a declared type is a generic parameter that `expected` fills in
static bool typchkIsFilledParameter(const Type *declared,
                                    const Type *expected) {
  return declared != NULL && declared->kind == TYPE_GENERIC_PARAM &&
         !declared->as.genericParam.isOpaque && expected != NULL &&
         !(expected->kind == TYPE_GENERIC_PARAM &&
           !expected->as.genericParam.isOpaque);
}

// Whether the reason is about the whole value, and so covers its parts too
static bool typchkCoversParts(Reason reason) {
  return reason.subject != SUBJECT_NONE ||
         typchkIsFilledParameter(reason.declared, reason.expected);
}

// The struct owner as its declaration writes it, such as `Box[T]`, or NULL
// when it can't be written
static const char *typchkOwnerDeclarationText(Reason reason) {
  Type *declaration = typeDeclaration(reason.owner);

  if (typeGenerics(declaration)->genericParams == NULL)
    return NULL;

  InternedName ownerName = typeDeclaredName(declaration);
  const char *text =
      typchkFormat("%.*s[", ownerName.length, internedNameChars(ownerName));

  for (int i = 0; i < typeGenerics(declaration)->genericParamCount; i++) {
    InternedName name =
        typeGenerics(declaration)->genericParams[i]->as.genericParam.name;

    text = typchkFormat("%s%s%.*s", text, i > 0 ? ", " : "", name.length,
                        internedNameChars(name));
  }

  return typchkFormat("%s]", text);
}

// The name that the struct owner's declaration gives its type parameter
// `index`, or NULL when it has none
static const InternedName *typchkOwnerParamName(Reason reason, int index) {
  Type *declaration = typeDeclaration(reason.owner);

  if (typeGenerics(declaration)->genericParams == NULL ||
      index >= typeGenerics(declaration)->genericParamCount)
    return NULL;

  Type *param = typeGenerics(declaration)->genericParams[index];

  if (param->kind != TYPE_GENERIC_PARAM)
    return NULL;

  return &param->as.genericParam.name;
}

// What to say about the parameter `declared`, filled in as `expected`. NULL
// when there is nothing to add.
static const char *typchkFilledSentence(Reason reason, const Type *declared,
                                        Type *expected) {
  bool byOwner = reason.owner != NULL &&
                 declared->as.genericParam.index < reason.ownerParamCount;

  // Inside its own declaration, the owner's parameter has no type to name
  if (byOwner && expected->kind == TYPE_GENERIC_PARAM)
    return NULL;

  // A list's or an array's declaration is the standard library's, so the
  // program has no such declaration to point at
  if (byOwner && !typeIsDeclared(reason.owner))
    return NULL;

  if (byOwner) {
    const InternedName *name =
        typchkOwnerParamName(reason, declared->as.genericParam.index);

    const char *owner = typchkOwnerDeclarationText(reason);

    if (name == NULL || owner == NULL)
      return NULL;

#ifdef KIRBY_TEST
    explanationCount++;
#endif

    return typchkFormat("'%.*s' is %s in %s.", name->length,
                        internedNameChars(*name), typeToStringUnbound(expected),
                        owner);
  }

#ifdef KIRBY_TEST
  explanationCount++;
#endif

  InternedName name = declared->as.genericParam.name;

  return typchkFormat("'%.*s' was already set to %s.", name.length,
                      internedNameChars(name), typchkMismatchName(expected));
}

// The reason for a value declared as `declared` that is expected to be
// `expected`, where `from` says what filled in the parameters
static Reason typchkReasonFor(Reason from, Type *declared, Type *expected) {
  from.subject = SUBJECT_NONE;
  from.declared = declared;
  from.expected = expected;
  return from;
}

// `from` when it names the whole value, or else the reason found from the
// declared type
static Reason typchkResolveReason(Reason from, Type *declared, Type *expected) {
  if (from.subject != SUBJECT_NONE)
    return from;

  return typchkReasonFor(from, declared, expected);
}

// Whether a struct literal field inside the value has a better explanation
static bool typchkYieldsToField(Reason reason) {
  return reason.subject != SUBJECT_NONE && reason.subject != SUBJECT_FIELD;
}

static const char *typchkSubjectSentence(Reason reason) {
  const Token *name = reason.name;
  const char *type = typchkMismatchName(reason.expected);
#ifdef KIRBY_TEST
  explanationCount++;
#endif

  switch (reason.subject) {
  case SUBJECT_ARGUMENT:
    if (name == NULL)
      return typchkFormat("Argument %d takes %s.", reason.position, type);

    return typchkFormat("Argument %d of '%.*s' takes %s.", reason.position,
                        name->length, name->start, type);
  case SUBJECT_FIELD:
    return typchkFormat("Field '%.*s' of %s is %s.", name->length, name->start,
                        typeToString(reason.owner), type);
  case SUBJECT_LITERAL_FIELD: {
    InternedName owner = typeStructData(reason.owner)->name;

    return typchkFormat("Field '%.*s' of %.*s is %s.", name->length,
                        name->start, owner.length, internedNameChars(owner),
                        type);
  }
  case SUBJECT_VARIABLE:
    return typchkFormat("'%.*s' is %s.", name->length, name->start, type);
  case SUBJECT_VARIANT_VALUE:
    return typchkFormat("Value '%.*s' is %s.", name->length, name->start, type);
  case SUBJECT_RETURN:
    return typchkFormat("'%.*s' returns %s.", name->length, name->start, type);
  case SUBJECT_NONE:
    break;
  }

  return NULL;
}

// The reason for a part of a value, such as a tuple item
static Reason typchkReasonPart(Reason reason, Type *declaredPart,
                               Type *expectedPart) {
  if (typchkCoversParts(reason))
    return reason;

  return typchkReasonFor(reason, declaredPart, expectedPart);
}

// Whether an array's declared length is a parameter that `expected` fills in
static bool typchkIsFilledLength(const Type *declared, const Type *expected) {
  if (declared == NULL || declared->kind != TYPE_ARRAY || expected == NULL ||
      expected->kind != TYPE_ARRAY || expected->as.array.lengthParam != NULL)
    return false;

  Type *param = declared->as.array.lengthParam;

  return param != NULL && !param->as.genericParam.isOpaque;
}

static const char *typchkFilledLengthSentence(const Type *declared,
                                              const Type *expected) {
  InternedName name = declared->as.array.lengthParam->as.genericParam.name;
#ifdef KIRBY_TEST
  explanationCount++;
#endif

  return typchkFormat("'%.*s' was already set to %d.", name.length,
                      internedNameChars(name), expected->as.array.length);
}

// What to say about the first filled parameter where `actual` differs from
// `expected`, or NULL when they only differ elsewhere
static const char *typchkFindFilled(Reason reason, Type *declared,
                                    Type *expected, Type *actual) {
  if (declared == NULL || expected == NULL || actual == NULL)
    return NULL;

  if (declared->kind == TYPE_GENERIC_PARAM) {
    return typchkIsFilledParameter(declared, expected) &&
                   !typeAccepts(expected, actual)
               ? typchkFilledSentence(reason, declared, expected)
               : NULL;
  }

  if (declared->kind != expected->kind || expected->kind != actual->kind)
    return NULL;

  const char *found = NULL;

  switch (declared->kind) {
  case TYPE_LIST:
    return typchkFindFilled(reason, declared->as.list.elementType,
                            expected->as.list.elementType,
                            actual->as.list.elementType);
  case TYPE_ARRAY:
    if (typchkIsFilledLength(declared, expected) &&
        actual->as.array.lengthParam == NULL &&
        actual->as.array.length != expected->as.array.length)
      return typchkFilledLengthSentence(declared, expected);

    return typchkFindFilled(reason, declared->as.array.elementType,
                            expected->as.array.elementType,
                            actual->as.array.elementType);
  case TYPE_TUPLE:
    if (declared->as.tuple.count != expected->as.tuple.count ||
        expected->as.tuple.count != actual->as.tuple.count)
      return NULL;

    for (int i = 0; i < declared->as.tuple.count && found == NULL; i++) {
      found = typchkFindFilled(reason, declared->as.tuple.itemTypes[i],
                               expected->as.tuple.itemTypes[i],
                               actual->as.tuple.itemTypes[i]);
    }

    return found;
  case TYPE_FN: {
    int count = declared->as.function.paramCount;

    if (count != expected->as.function.paramCount ||
        count != actual->as.function.paramCount)
      return NULL;

    for (int i = 0; i < count && found == NULL; i++) {
      found = typchkFindFilled(reason, declared->as.function.paramTypes[i],
                               expected->as.function.paramTypes[i],
                               actual->as.function.paramTypes[i]);
    }

    if (found != NULL)
      return found;

    return typchkFindFilled(reason, declared->as.function.returnType,
                            expected->as.function.returnType,
                            actual->as.function.returnType);
  }
  case TYPE_STRUCT:
  case TYPE_ENUM: {
    int count = typeGenerics(declared)->typeArgCount;

    if (!typeIsDeclared(actual) || !typeIsDeclared(expected) ||
        declared->kind != actual->kind ||
        typeDeclaration(declared) != typeDeclaration(actual) ||
        count != typeGenerics(expected)->typeArgCount ||
        count != typeGenerics(actual)->typeArgCount)
      return NULL;

    for (int i = 0; i < count && found == NULL; i++) {
      found = typchkFindFilled(reason, typeGenerics(declared)->typeArgs[i],
                               typeGenerics(expected)->typeArgs[i],
                               typeGenerics(actual)->typeArgs[i]);
    }

    return found;
  }
  default:
    return NULL;
  }
}

// Reports a value that doesn't match `expected`, followed by why it was
// expected. `actual` is NULL when the value's type wasn't worked out.
static void typchkErrorMismatch(AstNode *node, Reason reason, Type *expected,
                                Type *actual, const char *fmt, ...) {
  // The arguments of a generic type can be missing for the same reason
  if (typchkNoTypeDepth > 0 && actual != NULL && typeIsDeclared(actual) &&
      typeDeclaredIsGeneric(actual) && typeGenerics(actual)->typeArgCount == 0)
    return;

  va_list args;
  va_start(args, fmt);
  const char *message = typchkFormatArgs(fmt, args);
  va_end(args);

  const char *sentence;

  // A type parameter of the function being checked shares its name with the
  // one that the sentence would name, so the sentence is left out
  if (reason.subject == SUBJECT_NONE && (typeHasOpaqueGenericParam(expected) ||
                                         typeHasOpaqueGenericParam(actual)))
    sentence = NULL;
  else if (reason.subject != SUBJECT_NONE)
    sentence = typchkSubjectSentence(reason);
  else if (typchkCoversParts(reason))
    sentence = typchkFilledSentence(reason, reason.declared, reason.expected);
  else
    sentence = typchkFindFilled(reason, reason.declared, expected, actual);

  if (sentence == NULL)
    typchkErrorAtNode(node, message);
  else
    typchkErrorAtNodeFmt(node, "%s %s", message, sentence);
}

bool typchkHadError(void) { return hadError; }
void typchkResetError(void) { hadError = false; }

typedef struct {
  InternedName name;
  Type *type;
  // Position in the info's `defs` of the declaration, or -1 for none
  int def;
} TypeEnvBinding;

static void bindingArrayWrite(TypeEnvBinding **array, int *count, int *capacity,
                              Token name, Type *type) {
  if (*capacity < *count + 1) {
    *capacity = *capacity < 8 ? 8 : *capacity * 2;
    *array =
        (TypeEnvBinding *)realloc(*array, sizeof(TypeEnvBinding) * (*capacity));
    if (*array == NULL) {
      fprintf(stderr, "realloc failed in bindingArrayWrite\n");
      exit(1);
    }
  }
  (*array)[*count].name = internTokenName(name);
  (*array)[*count].type = type;
  (*array)[*count].def = -1;
  (*count)++;
}

// A generic type alias. `target` holds the alias's parameters as unfilled
// generic parameters, and is NULL if it didn't resolve. `params` are those
// parameters, which hold the alias's bounds.
typedef struct {
  InternedName name;
  int paramCount;
  Type **params;
  Type *target;
  // Position in the info's `defs` of the declaration, or -1 for none
  int def;
} GenericAlias;

static Type *bindingArrayLookup(TypeEnvBinding *array, int count, Token name) {
  // Most recently declared binding wins
  for (int i = count - 1; i >= 0; i--) {
    if (internedNameEqualsToken(array[i].name, name))
      return array[i].type;
  }
  return NULL;
}

typedef struct {
  TypeEnvBinding *bindings;
  int count;
  int capacity;
  // Position in the info's `scopes`, or -1 when nothing is recorded
  int infoScope;
} TypeEnvScope;

// A method declared with `impl string { ... }` in the standard library.
// `owner` is the type's name, as the compiler spells it in the method's global
// name.
// A method that came from `impl Trait for string` has `isTrait` set and names
// its trait in `trait`.
typedef struct PrimitiveMethod {
  const char *owner;
  InternedName name;
  Type *type;
  bool isPublic;
  bool hasSelf;
  bool isTrait;
  InternedName trait;
  // Where that trait is declared, or NULL
  const Decl *traitDecl;
  // For a list or array impl: the receiver as the impl wrote it, such as
  // `[T]`, and how many type parameters the impl declared. The method's own
  // type parameters are numbered after them. NULL for other owners.
  Type *receiver;
  int implParamCount;
  // The position of the method's declaration in a TypeInfo's `defs`, or -1.
  int def;
} PrimitiveMethod;

// Records that a primitive type implements a trait
typedef struct {
  const char *owner;
  InternedName trait;
  // The list or array type the impl is written for, with its bounded
  // parameters. NULL for the other primitives.
  Type *receiver;
  // The arguments the impl gave the trait, or NULL when it has none
  Type **traitArgs;
} PrimitiveTraitImpl;

struct TypeEnv {
  DefiniteAssignmentPass *_daa;

  // State

  TypeEnvScope *scopes;
  int scopeCount;
  int scopeCapacity;

  TypeEnvBinding *declared;
  int declaredCount;
  int declaredCapacity;

  TypeEnvBinding *functions;
  int functionCount;
  int functionCapacity;

  TypeEnvBinding *aliases;
  int aliasCount;
  int aliasCapacity;

  TypeEnvBinding *traits;
  int traitCount;
  int traitCapacity;

  // Methods of primitive types. Only the standard library declares them
  PrimitiveMethod *primitiveMethods;
  int primitiveMethodCount;
  int primitiveMethodCapacity;
  PrimitiveTraitImpl *primitiveTraitImpls;
  int primitiveTraitImplCount;
  // Whether any struct has implemented one trait more than once
  bool hasSeveralImpls;
  int primitiveTraitImplCapacity;

  // Generic type aliases such as `type Wrapper[T] = Box[T];`
  GenericAlias *genericAliases;
  int genericAliasCount;
  int genericAliasCapacity;

  // WIP State

  Type *_selfType; // NULL when not currently checking a method body.
  // What `Self` names in an impl's trait arguments, which are resolved before
  // the impl's target type is set. Only used to record the name.
  Type *_traitArgsSelfType;
  // The position in the info's `defs` of the `self` parameter in scope, or -1
  int _selfDef;
  // Why a returned value is expected to have the current return type
  Reason _returnReason;

  // The member of a generic struct, list or array that a callee refers to: its
  // declared type in `declared`, and the value's type in `owner`
  Reason _member;

  // While the globals that hold a lambda are checked, their names
  StringSet *_lambdaGlobals;

  Type *_currentReturnType; // NULL when not checking a function/method body, or
                            // its return type didn't resolve.
  Type *_currentImplTargetType; // NULL when not checking an impl block
  // The module of the declaration being checked, or NULL
  const struct Module *_implModule;
  bool _resolvingNative;        // Allows `number` and `integer`
  bool _isStdlib; // The unit being checked is the standard library
  // Where to record what the check finds, or NULL to record nothing
  TypeInfo *_info;
  // The expression being checked
  InfoRef _infoParent;
  // The byte offset from which the names of the pattern being checked can be
  // used
  int _patternVisibleFrom;
  // The signature the last generic call filled in, or NULL
  Type *_filledCallee;
  // Owner of the primitive impl block being checked, NULL outside one
  const char *_currentPrimitiveOwner;

  // Generic parameters of the declarations being checked, innermost last
  TypeEnvBinding *_genericParams;
  int _genericParamCount;
  int _genericParamCapacity;

  // Inside the impl of a generic struct, `impl Box[T]`: the impl's own
  // parameters, and `Self` as a type, which is `Box[T]`. A method's own
  // generic parameters are numbered after the impl's.
  Type **_implGenericTypes;
  int _implGenericCount;
  Type *_currentImplSelfType;
  // Inside an impl for a list or array, its receiver type, such as `[T]`
  Type *_currentImplReceiver;
  // The type the call being checked is expected to return, passed along to the
  // call check. Read once and cleared.
  Type *_callExpected;
  // The type a variant or a variant literal is checked against, which fills
  // the type arguments of a generic enum. Taken by the check that reads it.
  Type *_variantExpected;
  // The type an if, match or block is expected to produce, passed on to its
  // branches so variants in them can fill their type arguments. Taken by the
  // check that reads it.
  Type *_branchExpected;
  // Set while the value of a variable whose written type already failed is
  // checked, so a type argument it can't tell isn't reported a second time
  bool _annotationFailed;
  // The signature of the function being checked did not parse in full, so its
  // return type can't be what gives a returned value its type
  bool _signatureBroken;
  // An argument of that call which is already typed, and its type, so it isn't
  // checked twice. The argument is read once and cleared.
  AstNode *_checkedArg;
  Type *_checkedArgType;
};

static GenericAlias *genericAliasLookup(TypeEnv *env, Token name) {
  for (int i = env->genericAliasCount - 1; i >= 0; i--) {
    if (internedNameEqualsToken(env->genericAliases[i].name, name))
      return &env->genericAliases[i];
  }

  return NULL;
}

// Type environment that persists across compilation units
static TypeEnv *sessionEnv = NULL;

void typchkSessionBegin(void) {
  if (sessionEnv != NULL)
    return;
  sessionEnv = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(sessionEnv);
}

void typchkSessionEnd(void) {
  if (sessionEnv == NULL)
    return;

  typchkTypeEnvEndScope(sessionEnv);
  typchkTypeEnvDestroy(sessionEnv);

  sessionEnv = NULL;

  typesFreeAll();
  modulesEnd();
}

TypeEnv *typchkSessionEnv(void) { return sessionEnv; }

SessionNames typchkSessionNames(void) {
  if (sessionEnv == NULL)
    return (SessionNames){0};

  return (SessionNames){
      .declared = sessionEnv->declaredCount,
      .functions = sessionEnv->functionCount,
      .aliases = sessionEnv->aliasCount,
      .genericAliases = sessionEnv->genericAliasCount,
      .traits = sessionEnv->traitCount,
      .primitiveMethods = sessionEnv->primitiveMethodCount,
      .primitiveTraitImpls = sessionEnv->primitiveTraitImplCount,
      .variables = sessionEnv->scopes[0].count,
  };
}

void typchkSessionForgetNamesAfter(SessionNames names) {
  if (sessionEnv == NULL)
    return;

  sessionEnv->declaredCount = names.declared;
  sessionEnv->functionCount = names.functions;
  sessionEnv->aliasCount = names.aliases;
  sessionEnv->genericAliasCount = names.genericAliases;
  sessionEnv->traitCount = names.traits;
  sessionEnv->primitiveMethodCount = names.primitiveMethods;
  sessionEnv->primitiveTraitImplCount = names.primitiveTraitImpls;
  sessionEnv->scopes[0].count = names.variables;
}

TypeEnv *typchkTypeEnvCreate(void) {
  TypeEnv *env = (TypeEnv *)malloc(sizeof(TypeEnv));
  memset(env, 0, sizeof(TypeEnv));
  env->_selfDef = -1;
  env->_daa = daaCreate();
  return env;
}

void typchkTypeEnvDestroy(TypeEnv *env) {
  for (int i = 0; i < env->scopeCount; i++) {
    free(env->scopes[i].bindings);
  }
  free(env->scopes);
  free(env->declared);
  free(env->functions);
  free(env->aliases);
  free(env->traits);
  free(env->genericAliases);
  free(env->primitiveMethods);
  free(env->primitiveTraitImpls);
  free(env->_genericParams);
  daaDestroy(env->_daa);
  free(env);
}

void typchkTypeEnvBeginScope(TypeEnv *env) {
  if (env->scopeCapacity < env->scopeCount + 1) {
    env->scopeCapacity = env->scopeCapacity < 8 ? 8 : env->scopeCapacity * 2;
    env->scopes = (TypeEnvScope *)realloc(env->scopes, sizeof(TypeEnvScope) *
                                                           env->scopeCapacity);
    if (env->scopes == NULL) {
      fprintf(stderr, "realloc failed in typchkTypeEnvBeginScope\n");
      exit(1);
    }
  }
  env->scopes[env->scopeCount].bindings = NULL;
  env->scopes[env->scopeCount].count = 0;
  env->scopes[env->scopeCount].capacity = 0;
  env->scopes[env->scopeCount].infoScope = -1;
  env->scopeCount++;
}

// Records that names can be declared for the text at `span`, and returns the
// position in the info's `scopes`, or -1 when `env` records nothing
static int typchkAddInfoScope(TypeEnv *env, Span span) {
  return env->_info != NULL ? typeInfoAddScope(env->_info, span) : -1;
}

// Begins a scope that covers the text at `span`
static void typchkBeginScopeAt(TypeEnv *env, Span span) {
  typchkTypeEnvBeginScope(env);
  env->scopes[env->scopeCount - 1].infoScope = typchkAddInfoScope(env, span);
}

void typchkTypeEnvEndScope(TypeEnv *env) {
  env->scopeCount--;
  free(env->scopes[env->scopeCount].bindings);
  env->scopes[env->scopeCount].bindings = NULL;
  env->scopes[env->scopeCount].count = 0;
  env->scopes[env->scopeCount].capacity = 0;
}

void typchkTypeEnvDeclare(TypeEnv *env, Token name, Type *type) {
  TypeEnvScope *scope = &env->scopes[env->scopeCount - 1];

  bindingArrayWrite(&scope->bindings, &scope->count, &scope->capacity, name,
                    type);
}

static bool typchkIsPlaceholderName(Token name) {
  int length = (int)strlen(UNKNOWN_TYPE_NAME);

  return name.length > length &&
         memcmp(name.start, UNKNOWN_TYPE_NAME, (size_t)length) == 0;
}

// Source that doesn't parse can leave out a declaration's name. Each gets its
// own, which can't be written, so that it is checked like any other
static void typchkNameIfMissing(Token *name) {
  static int count = 0;

  if (name->length > 0)
    return;

  const char *text = typchkFormat(UNKNOWN_TYPE_NAME "%d", ++count);
  name->start = text;
  name->length = (int)strlen(text);
}

// A method left at its name, with no '(', is taken to be an instance method,
// which is the more common kind
static void typchkAssumeInstanceMethod(FunctionNode *method) {
  bool noParams =
      method->arity == 0 ||
      (method->arity == 1 && method->params[0].length == 0 &&
       (method->paramTypes == NULL || method->paramTypes[0] == NULL));
  bool noReturn =
      method->returnType == NULL || method->returnType->kind == NODE_ERROR;

  if (method->broken && !method->hasSelf && noParams && noReturn) {
    method->arity = 0;
    method->hasSelf = true;
  }
}

static void typchkNameNameless(AstNode *node) {
  if (node->broken)
    typchkHasParseError = true;

  if (node->broken && (node->kind == NODE_STRUCT || node->kind == NODE_ENUM))
    typchkHasBrokenTypeDecl = true;

  const Token *typeName = node->kind == NODE_STRUCT  ? &node->as.struct_.name
                          : node->kind == NODE_ENUM  ? &node->as.enum_.name
                          : node->kind == NODE_TRAIT ? &node->as.trait_.name
                          : node->kind == NODE_TYPE_ALIAS
                              ? &node->as.typeAlias.name
                              : NULL;

  if (node->broken && typeName != NULL && typeName->length > 0)
    stringSetAdd(&typchkBrokenTypeNames, typeName->start, typeName->length);

  switch (node->kind) {
  case NODE_FUNCTION:
    typchkNameIfMissing(&node->as.function.name);
    break;
  case NODE_STRUCT:
    typchkNameIfMissing(&node->as.struct_.name);
    break;
  case NODE_ENUM:
    typchkNameIfMissing(&node->as.enum_.name);
    for (int i = 0; i < node->as.enum_.variantCount; i++)
      typchkNameIfMissing(&node->as.enum_.variants[i].name);
    break;
  case NODE_TYPE_ALIAS:
    typchkNameIfMissing(&node->as.typeAlias.name);
    break;
  case NODE_TRAIT:
    typchkNameIfMissing(&node->as.trait_.name);
    for (int i = 0; i < node->as.trait_.methodCount; i++)
      typchkNameIfMissing(&node->as.trait_.methods[i]->name);
    break;
  case NODE_IMPL:
    for (int i = 0; i < node->as.impl.methodCount; i++) {
      typchkNameIfMissing(&node->as.impl.methods[i]->name);
      typchkAssumeInstanceMethod(node->as.impl.methods[i]);
    }
    break;
  default:
    break;
  }
}

// Records a declaration and returns its position, or -1 when `env` records
// nothing
static int typchkAddDef(TypeEnv *env, Token name, Type *type, DefKind kind,
                        Span nameSpan, Span wholeSpan) {
  if (env->_info == NULL || typchkIsPlaceholderName(name))
    return -1;

  InfoDef def = {.nameSpan = nameSpan,
                 .wholeSpan = wholeSpan,
                 .hasPlace = true,
                 .kind = kind,
                 .name = internTokenName(name),
                 .type = type,
                 .parent = env->_infoParent};

  return typeInfoAddDef(env->_info, def);
}

// Records that the declaration `def` can be used in the scope at position
// `scope` from the byte `visibleFrom` on. Does nothing when either is -1, or
// when the source leaves out the name
static void typchkAddScopeName(TypeEnv *env, int scope, int def,
                               int visibleFrom) {
  if (env->_info != NULL && scope >= 0 && def >= 0 &&
      env->_info->defs[def].name.length > 0)
    typeInfoAddScopeName(env->_info, scope, def, visibleFrom);
}

// Records a declaration that every file can use, and returns its position, or
// -1 when `env` records nothing
static int typchkAddTopLevelDef(TypeEnv *env, Token name, Type *type,
                                DefKind kind, Span nameSpan, Span wholeSpan) {
  int def = typchkAddDef(env, name, type, kind, nameSpan, wholeSpan);

  if (def >= 0)
    typchkAddScopeName(env, typeInfoTopLevelScope(env->_info), def, 0);

  return def;
}

// The byte offset from which a function's parameters can be used
static int typchkBodyStart(const FunctionNode *fn) {
  return fn->exprBody != NULL ? fn->exprBody->span.startOffset
                              : fn->body.span.startOffset;
}

// Declares a local name, and records its declaration when `env` records.
// `visibleFrom` is the byte offset from which the name can be used
static void typchkDeclareLocal(TypeEnv *env, Token name, Type *type,
                               DefKind kind, Span nameSpan, Span wholeSpan,
                               int visibleFrom) {
  typchkTypeEnvDeclare(env, name, type);

  TypeEnvScope *scope = &env->scopes[env->scopeCount - 1];

  int def = typchkAddDef(env, name, type, kind, nameSpan, wholeSpan);

  scope->bindings[scope->count - 1].def = def;
  typchkAddScopeName(env, scope->infoScope, def, visibleFrom);
}

// The declaration `name` refers to: its position in the info's `defs`, or -1
// when it has none. The nearest one counts, even when its type is not known
static int typchkTypeEnvLookupDef(TypeEnv *env, Token name) {
  for (int i = env->scopeCount - 1; i >= 0; i--) {
    const TypeEnvScope *scope = &env->scopes[i];

    for (int j = scope->count - 1; j >= 0; j--) {
      if (internedNameEqualsToken(scope->bindings[j].name, name))
        return scope->bindings[j].def;
    }
  }

  return -1;
}

// The declaration of the function `typchkTypeEnvLookupFunction` finds for
// `name`: its position in the info's `defs`, or -1 when it has none
static int typchkTypeEnvLookupFunctionDef(TypeEnv *env, Token name) {
  for (int i = env->functionCount - 1; i >= 0; i--) {
    if (internedNameEqualsToken(env->functions[i].name, name))
      return env->functions[i].def;
  }

  return -1;
}

Type *typchkTypeEnvLookup(TypeEnv *env, Token name) {
  for (int i = env->scopeCount - 1; i >= 0; i--) {
    Type *found =
        bindingArrayLookup(env->scopes[i].bindings, env->scopes[i].count, name);
    if (found != NULL)
      return found;
  }
  return NULL;
}

void typchkTypeEnvRegisterDeclared(TypeEnv *env, Token name, Type *type) {
  bindingArrayWrite(&env->declared, &env->declaredCount, &env->declaredCapacity,
                    name, type);
}

Type *typchkTypeEnvLookupDeclared(TypeEnv *env, Token name) {
  return bindingArrayLookup(env->declared, env->declaredCount, name);
}

Type *typchkTypeEnvLookupStruct(TypeEnv *env, Token name) {
  Type *type = typchkTypeEnvLookupDeclared(env, name);
  return type != NULL && type->kind == TYPE_STRUCT ? type : NULL;
}

// The declaration of the type alias `name`: its position in the info's `defs`,
// or -1 when there is none
static int typchkTypeEnvLookupAliasDef(TypeEnv *env, Token name) {
  for (int i = env->aliasCount - 1; i >= 0; i--) {
    if (internedNameEqualsToken(env->aliases[i].name, name))
      return env->aliases[i].def;
  }

  GenericAlias *generic = genericAliasLookup(env, name);

  return generic != NULL ? generic->def : -1;
}

// The declaration of the generic parameter in scope called `name`: its position
// in the info's `defs`, or -1 when there is none or no such parameter
static int typchkTypeEnvLookupGenericParamDef(TypeEnv *env, Token name) {
  for (int i = env->_genericParamCount - 1; i >= 0; i--) {
    if (internedNameEqualsToken(env->_genericParams[i].name, name))
      return env->_genericParams[i].def;
  }

  return -1;
}

// The declaration `name` refers to when it names a generic parameter, a struct,
// an enum or a type alias: its position in the info's `defs`, or -1 when there
// is none. A generic parameter hides the others.
static int typchkTypeNameDef(TypeEnv *env, Token name) {
  int def = typchkTypeEnvLookupGenericParamDef(env, name);

  if (def >= 0)
    return def;

  def = typeDeclaredDef(typchkTypeEnvLookupDeclared(env, name));

  return def >= 0 ? def : typchkTypeEnvLookupAliasDef(env, name);
}

// Records that the `Self` at `span` names the struct or enum the impl is for.
// There is none in a trait or in an impl for a built-in type.
static void typchkRecordSelfUse(TypeEnv *env, Span span) {
  if (env->_info == NULL)
    return;

  Type *target = env->_currentImplTargetType != NULL
                     ? env->_currentImplTargetType
                 : env->_currentImplSelfType != NULL ? env->_currentImplSelfType
                                                     : env->_traitArgsSelfType;
  int def = target != NULL ? typeDeclaredDef(target) : -1;

  if (def >= 0)
    typeInfoAddUse(env->_info, span, def, env->_infoParent);
}

// Records that `span` names a generic parameter, a struct, an enum or a type
// alias whose declaration was recorded
static void typchkRecordTypeUse(TypeEnv *env, Span span, Token name) {
  if (env->_info == NULL)
    return;

  if (tokenTextEquals(&name, "Self")) {
    typchkRecordSelfUse(env, span);
    return;
  }

  int def = typchkTypeNameDef(env, name);

  if (def >= 0)
    typeInfoAddUse(env->_info, span, def, env->_infoParent);
}

// Records that `span` names the built-in type `type`, and gives `type` back
static Type *typchkRecordBuiltinUse(TypeEnv *env, Span span, Token name,
                                    Type *type) {
  if (env->_info == NULL)
    return type;

  int def = typeInfoBuiltinDef(env->_info, type, internTokenName(name));

  if (def >= 0)
    typeInfoAddUse(env->_info, span, def, env->_infoParent);

  return type;
}

void typchkTypeEnvRegisterFunction(TypeEnv *env, Token name, Type *type) {
  bindingArrayWrite(&env->functions, &env->functionCount,
                    &env->functionCapacity, name, type);
}

Type *typchkTypeEnvLookupFunction(TypeEnv *env, Token name) {
  return bindingArrayLookup(env->functions, env->functionCount, name);
}

void typchkTypeEnvRegisterAlias(TypeEnv *env, Token name, Type *type) {
  bindingArrayWrite(&env->aliases, &env->aliasCount, &env->aliasCapacity, name,
                    type);
}

Type *typchkTypeEnvLookupAlias(TypeEnv *env, Token name) {
  return bindingArrayLookup(env->aliases, env->aliasCount, name);
}

void typchkTypeEnvRegisterTrait(TypeEnv *env, Token name, Type *type) {
  bindingArrayWrite(&env->traits, &env->traitCount, &env->traitCapacity, name,
                    type);
}

Type *typchkTypeEnvLookupTrait(TypeEnv *env, Token name) {
  return bindingArrayLookup(env->traits, env->traitCount, name);
}

void typchkTypeEnvSetSelfType(TypeEnv *env, Type *selfType) {
  env->_selfType = selfType;
}

Type *typchkTypeEnvGetSelfType(TypeEnv *env) { return env->_selfType; }

void typchkTypeEnvSetCurrentReturnType(TypeEnv *env, Type *returnType) {
  env->_currentReturnType = returnType;
}

Type *typchkTypeEnvGetCurrentReturnType(TypeEnv *env) {
  return env->_currentReturnType;
}

void typchkTypeEnvSetImplTargetType(TypeEnv *env, Type *implTargetType) {
  env->_currentImplTargetType = implTargetType;
}

Type *typchkTypeEnvGetImplTargetType(TypeEnv *env) {
  return env->_currentImplTargetType;
}

// Puts a declaration's generic parameters in scope and returns how many were
// in scope before, to give to typchkLeaveGenericParams. Each parameter's type
// is also written to `types`, and numbered from `firstIndex`. A parameter
// callers fill in is made when
// `isOpaque` is false, and the fixed type the declaration's own body sees when
// it is true. `bounds` has the traits each parameter must implement, or is
// NULL where a declaration has no bounds. An unknown trait is reported once,
// for the form callers fill in. `isLength` says which are lengths, declared as
// `const N`, and is NULL where none can be.
static bool typchkTypeEnvHasBound(Type *param, InternedName trait) {
  for (int i = 0; i < param->as.genericParam.boundCount; i++) {
    if (internedNamesEqual(param->as.genericParam.boundTraits[i], trait))
      return true;
  }

  return false;
}

static void typchkRecordUseOfDef(TypeEnv *env, Span span, int def);

// Puts the generic parameter `name` in scope, and records its declaration at
// `nameSpan`. The declaration is inside the one at position `ownerDef`, or has
// no parent when that is -1. `ownerSpan` is all of the declaration that has the
// parameter, where the name can be used. Declaring the same parameter again
// gives the same declaration.
static void typchkBindGenericParam(TypeEnv *env, Token name,
                                   const Span *nameSpan, Type *type,
                                   int ownerDef, Span ownerSpan) {
  bindingArrayWrite(&env->_genericParams, &env->_genericParamCount,
                    &env->_genericParamCapacity, name, type);

  if (env->_info == NULL || nameSpan == NULL)
    return;

  InfoRef outer = env->_infoParent;
  env->_infoParent = ownerDef >= 0
                         ? (InfoRef){.table = INFO_DEF, .index = ownerDef}
                         : INFO_NO_REF;
  env->_genericParams[env->_genericParamCount - 1].def =
      typchkAddDef(env, name, type, DEF_GENERIC_PARAM, *nameSpan, *nameSpan);
  env->_infoParent = outer;

  // A function's parameters are declared by its signature, before the function
  // is, and get their owner when its body declares them again
  int def = env->_genericParams[env->_genericParamCount - 1].def;

  typchkAddScopeName(env, typchkAddInfoScope(env, ownerSpan), def,
                     ownerSpan.startOffset);

  if (ownerDef >= 0 && def >= 0)
    env->_info->defs[def].parent =
        (InfoRef){.table = INFO_DEF, .index = ownerDef};
}

// Puts a declaration's generic parameters in scope with
// typchkBindGenericParam. `spans` holds where each name is written, and
// `ownerDef` is the declaration the parameters belong to, or -1. `ownerSpan` is
// all of that declaration.
static int typchkEnterGenericParams(TypeEnv *env, Token *names,
                                    const Span *spans, int ownerDef,
                                    Span ownerSpan, GenericBounds *bounds,
                                    const bool *isLength, int count,
                                    int firstIndex, bool isOpaque, Type **types,
                                    bool allowBoundArgs) {
  int previousCount = env->_genericParamCount;

  for (int i = 0; i < count; i++) {
    for (int j = 0; j < i; j++) {
      if (names[i].length == names[j].length &&
          memcmp(names[i].start, names[j].start, names[i].length) == 0) {
        if (!isOpaque) {
          typchkErrorAtTokenFmt(&names[i],
                                "Generic parameter '%.*s' is already declared.",
                                names[i].length, names[i].start);
        }
        break;
      }
    }

    types[i] = typeGenericParam(names[i], firstIndex + i, isOpaque);
    types[i]->as.genericParam.isLength = isLength != NULL && isLength[i];

    typchkBindGenericParam(env, names[i], spans != NULL ? &spans[i] : NULL,
                           types[i], ownerDef, ownerSpan);
  }

  // Bounds come second, so an argument can name any parameter of the list
  for (int i = 0; i < count; i++) {
    for (int j = 0; bounds != NULL && j < bounds[i].count; j++) {
      Token *traitName = &bounds[i].traits[j];
      Type *boundTrait = typchkTypeEnvLookupTrait(env, *traitName);
      int argCount =
          bounds[i].traitArgCounts == NULL ? 0 : bounds[i].traitArgCounts[j];
      AstNode **argNodes = argCount > 0 ? bounds[i].traitArgs[j] : NULL;

      if (!isOpaque && boundTrait != NULL)
        typchkRecordUseOfDef(env, bounds[i].traitSpans[j],
                             typeTraitDef(boundTrait));

      if (boundTrait == NULL) {
        if (!isOpaque) {
          typchkErrorAtTokenFmt(traitName, "Unknown trait '%.*s'.",
                                traitName->length, traitName->start);
        }
        continue;
      }

      int expected = typeTraitGenericParamCount(boundTrait);

      if (argCount != expected) {
        if (!isOpaque && expected == 0) {
          typchkErrorAtTokenFmt(traitName,
                                "'%.*s' has no type parameters, so it takes "
                                "no arguments.",
                                traitName->length, traitName->start);
        } else if (!isOpaque) {
          typchkErrorAtTokenFmt(
              traitName,
              "'%.*s' takes %d type argument(s), but this bound gives %d.",
              traitName->length, traitName->start, expected, argCount);
        }
        continue;
      }

      if (argCount > 0 && !allowBoundArgs) {
        if (!isOpaque) {
          typchkErrorAtTokenFmt(traitName,
                                "A bound with type arguments isn't supported "
                                "here yet. Only a function or method can have "
                                "one.");
        }
        continue;
      }

      Type **args = NULL;

      if (argCount > 0) {
        args = (Type **)typesAllocRaw((size_t)argCount * sizeof(Type *));

        // The signature pass reports a bad argument. The body pass sees the
        // same text again
        if (isOpaque)
          typchkMuteDepth++;

        bool ok = true;

        for (int k = 0; k < argCount; k++) {
          args[k] = typchkResolveType(env, argNodes[k]);
          ok = ok && args[k] != NULL;
        }

        if (isOpaque)
          typchkMuteDepth--;

        if (!ok)
          continue;
      }

      InternedName name = boundTrait->as.trait_.name;

      if (argCount > 0 && typchkTypeEnvHasBound(types[i], name)) {
        if (!isOpaque) {
          typchkErrorAtTokenFmt(traitName,
                                "'%.*s' is already a bound of '%.*s'.",
                                traitName->length, traitName->start,
                                names[i].length, names[i].start);
        }
        continue;
      }

      typeGenericParamAddBoundWithArgs(types[i], name, args, argCount);
    }
  }

  return previousCount;
}

static void typchkLeaveGenericParams(TypeEnv *env, int previousCount) {
  env->_genericParamCount = previousCount;
}

// Gives an impl's parameters the bounds of the struct's parameters, which they
// stand for in order.
static void typchkInheritStructBounds(Type *declaredType, Type **implParams,
                                      int count) {
  if (!typeIsDeclared(declaredType))
    return;

  Type **structParams = typeGenerics(declaredType)->genericParams;

  if (structParams == NULL)
    return;

  for (int i = 0; i < count; i++) {
    for (int j = 0; j < structParams[i]->as.genericParam.boundCount; j++) {
      typeGenericParamAddBound(implParams[i],
                               structParams[i]->as.genericParam.boundTraits[j]);
    }
  }
}

// Whether `trait` is `traitName` or has it as a supertrait.
static bool typchkTraitChainHas(TypeEnv *env, InternedName trait,
                                InternedName traitName) {
  InternedName current = trait;

  // A supertrait cycle is reported elsewhere, so the walk must still end
  for (int step = 0; step <= env->traitCount; step++) {
    if (internedNamesEqual(current, traitName))
      return true;

    Type *found = typchkTypeEnvLookupTrait(env, internedNameToToken(current));

    if (found == NULL || !found->as.trait_.hasSupertrait)
      return false;

    current = found->as.trait_.supertraitName;
  }

  return false;
}

// Numbers have the operator traits built in. They are the fast path, tried
// before the impls the standard library wrote for a number. Only a signed
// number can be negated.
static bool typchkNumberImplementsTrait(Type *number, InternedName traitName) {
  int count = getOperatorTraitCount();

  for (int i = 0; i < count; i++) {
    const OperatorTrait *entry = &table[i];

    if (!internedNameEqualsToken(traitName, tokenFromCString(entry->trait)))
      continue;

    return !entry->isUnary || numberKindInfo(number->as.number.kind)->isSigned;
  }

  return false;
}

static bool typchkComparesByValue(const Type *type);
static const char *typchkWithArticle(const char *name);

// False until every impl of the unit is registered. Until then an answer is
// given but not kept, because an impl still to come can change it.
//
// Once kept, an answer never changes. The compiler decides whether an enum has
// an `equals` when it compiles the declaration, so an `impl Eq` written later
// (in a later REPL input) can't give the enum one.
static bool typchkEqKeepAnswers = false;

static bool typchkEnumHasDefaultEq(const Type *type);

// Whether `==` can compare two values of the type, as an enum's generated
// `equals` does for each value it holds
static bool typchkValueHasEq(Type *type) {
  if (type == NULL)
    return false;

  if (typchkComparesByValue(type))
    return true;

  if (type->kind == TYPE_TUPLE) {
    for (int i = 0; i < type->as.tuple.count; i++) {
      if (!typchkValueHasEq(type->as.tuple.itemTypes[i]))
        return false;
    }

    return true;
  }

  if (!typeIsDeclared(type))
    return false;

  return typeDeclaredImplementsTrait(type,
                                     internTokenName(tokenFromCString("Eq"))) ||
         typchkEnumHasDefaultEq(type);
}

// The first value of an enum that can't be compared, or false when they all
// can. Gives the variant and the value's type.
static bool typchkEnumEqBlocker(const Type *type, int *variant, Type **value) {
  for (int i = 0; i < typeEnumData(type)->variantCount; i++) {
    const VariantValues *values = &typeEnumData(type)->variantValues[i];

    for (int j = 0; j < values->count; j++) {
      if (!typchkValueHasEq(values->types[j])) {
        *variant = i;
        *value = values->types[j];
        return true;
      }
    }
  }

  return false;
}

typedef struct {
  Type **items;
  int count;
  int capacity;
} EnumEqGroup;

static bool typchkEnumEqKnown(const Type *type) {
  return typeEnumData(type)->eq != ENUM_EQ_UNKNOWN;
}

// Adds an enum with values that has no answer yet to the group, and assumes
// it is comparable
static void typchkEnumEqGroupAdd(EnumEqGroup *group, Type *type) {
  if (group->count == group->capacity) {
    group->capacity = group->capacity == 0 ? 8 : group->capacity * 2;
    group->items = (Type **)realloc(group->items,
                                    (size_t)group->capacity * sizeof(Type *));
  }

  typeEnumData(type)->eq = ENUM_EQ_ASSUMED;
  group->items[group->count++] = type;
}

// Adds the enums in a value's type that the comparison of the value depends on.
// An enum with an `impl Eq` is compared by it, so what it holds doesn't matter.
static void typchkEnumEqGroupAddHeldBy(EnumEqGroup *group, Type *type) {
  if (type == NULL)
    return;

  if (type->kind == TYPE_TUPLE) {
    for (int i = 0; i < type->as.tuple.count; i++)
      typchkEnumEqGroupAddHeldBy(group, type->as.tuple.itemTypes[i]);

    return;
  }

  if (!typeEnumHasValues(type) || typchkEnumEqKnown(type) ||
      typeDeclaredImplementsTrait(type,
                                  internTokenName(tokenFromCString("Eq"))))
    return;

  typchkEnumEqGroupAdd(group, type);
}

// Works out whether `root` gets an `equals`, together with every enum that its
// answer depends on and that has no answer yet.
//
// Each enum starts as comparable. One is then ruled out when a value it holds
// can't be compared, which can rule out the enums that hold it, until nothing
// changes. An enum that holds itself, directly or through others, is
// comparable unless one of its other values rules it out. Each pass looks at
// every enum of the group once, and there is a pass only after an enum was
// ruled out. The work doesn't depend on how deeply enums nest or on how many
// times one is held.
static bool typchkSettleEnumEq(Type *root) {
  EnumEqGroup group = {NULL, 0, 0};

  typchkEnumEqGroupAdd(&group, root);

  for (int i = 0; i < group.count; i++) {
    const Type *type = group.items[i];

    for (int j = 0; j < typeEnumData(type)->variantCount; j++) {
      const VariantValues *values = &typeEnumData(type)->variantValues[j];

      for (int k = 0; k < values->count; k++)
        typchkEnumEqGroupAddHeldBy(&group, values->types[k]);
    }
  }

  bool changed;

  do {
    changed = false;

    for (int i = 0; i < group.count; i++) {
      Type *type = group.items[i];
      int variant;
      Type *value;

      if (typeEnumData(type)->eq == ENUM_EQ_ASSUMED &&
          typchkEnumEqBlocker(type, &variant, &value)) {
        typeEnumData(type)->eq = ENUM_EQ_NO;
        changed = true;
      }
    }
  } while (changed);

  bool comparable = typeEnumData(root)->eq != ENUM_EQ_NO;

  for (int i = 0; i < group.count; i++) {
    Type *type = group.items[i];

    if (!typchkEqKeepAnswers)
      typeEnumData(type)->eq = ENUM_EQ_UNKNOWN;
    else if (typeEnumData(type)->eq == ENUM_EQ_ASSUMED)
      typeEnumData(type)->eq = ENUM_EQ_YES;
  }

  free(group.items);
  return comparable;
}

// True when the enum gets an `equals` without an `impl Eq`: one with no values
// always does, and one with values does when each value can be compared. The
// one place that decides it.
static bool typchkEnumHasDefaultEq(const Type *type) {
  if (!typeIsEnum(type))
    return false;

  if (!typeEnumHasValues(type))
    return true;

  if (typchkEnumEqKnown(type))
    return typeEnumData(type)->eq != ENUM_EQ_NO;

  return typchkSettleEnumEq((Type *)type);
}

// Reports `==` or `!=` on a struct or an enum with no `impl Eq`. For an enum
// with values it names the first value that stops it getting one on its own.
static void typchkReportMissingEq(Token *op, Type *type, Type *shown) {
  const char *symbol = op->type == TOKEN_EQUAL_EQUAL ? "==" : "!=";
  int variant;
  Type *value;

  if (typeIsEnum(type) && typchkEnumEqBlocker(type, &variant, &value)) {
    InternedName name = typeEnumData(type)->variants[variant];

    typchkErrorAtTokenFmt(
        op,
        "%s needs 'impl Eq for %s' to support '%s', because variant '%.*s' "
        "holds %s, which doesn't implement Eq.",
        typeToStringUnbound(type), typeToStringUnbound(shown), symbol,
        name.length, internedNameChars(name),
        value == NULL ? "a value of an unknown type"
                      : typchkWithArticle(typeToStringUnbound(value)));
    return;
  }

  typchkErrorAtTokenFmt(op, "%s needs 'impl Eq for %s' to support '%s'.",
                        typeToStringUnbound(type), typeToStringUnbound(shown),
                        symbol);
}

// True when `==` on the enum compares the variants by identity: it has no
// values and no `impl Eq`
static bool typchkEnumComparesByIdentity(Type *type) {
  return typeIsEnum(type) && !typeEnumHasValues(type) &&
         !typeDeclaredImplementsTrait(type,
                                      internTokenName(tokenFromCString("Eq")));
}

// Whether values of `type` have the methods of a trait. A struct needs an
// impl. A generic parameter has them through a bound, or through a supertrait
// of a bound, so `T: Ord` also gives `Eq`.
static bool typchkListFillsTrait(TypeEnv *env, Type *type, InternedName trait);

static bool typchkFirstUnmetBound(TypeEnv *env, Type *param, Type *arg,
                                  Type **bindings, int bindingCount,
                                  InternedName *unmetTrait);

// Whether an instance such as `Box[Point]` meets the bounds its impl of
// `trait` put on the parameters, as `impl[T: Display] Display for Box[T]`
// does on `T`. A type that isn't an instance, or whose impl isn't generic,
// meets them. When one isn't met, its parameter's index and trait are written
// to `unmetIndex` and `unmetBound`.
static bool typchkStructImplBoundsMet(TypeEnv *env, Type *type,
                                      InternedName trait, int *unmetIndex,
                                      InternedName *unmetBound) {
  Type **params = typeDeclaredTraitImplParams(type, trait);

  if (params == NULL || !typeIsDeclared(type) ||
      typeGenerics(type)->typeConstructor == NULL)
    return true;

  int count = typeGenerics(type)->typeArgCount;
  Type **args = typeGenerics(type)->typeArgs;

  for (int i = 0; i < count; i++) {
    InternedName bound;

    if (!typchkFirstUnmetBound(env, params[i], args[i], args, count, &bound))
      continue;

    if (unmetIndex != NULL)
      *unmetIndex = i;
    if (unmetBound != NULL)
      *unmetBound = bound;

    return false;
  }

  return true;
}

static bool typchkTypeImplementsTrait(TypeEnv *env, Type *type,
                                      InternedName traitName) {
  if (type != NULL && (type->kind == TYPE_LIST || type->kind == TYPE_ARRAY ||
                       type->kind == TYPE_TUPLE))
    return typchkListFillsTrait(env, type, traitName);

  if (type != NULL && typeIsNumber(type))
    return typchkNumberImplementsTrait(type, traitName);

  // An enum without values can be compared, with or without an `impl Eq`
  if (typchkEnumHasDefaultEq(type) &&
      internedNameEqualsToken(traitName, tokenFromCString("Eq")))
    return true;

  if (type == NULL || type->kind != TYPE_GENERIC_PARAM) {
    return typeDeclaredImplementsTrait(type, traitName) &&
           (!typeIsDeclared(type) ||
            typchkStructImplBoundsMet(env, type, traitName, NULL, NULL));
  }

  for (int i = 0; i < type->as.genericParam.boundCount; i++) {
    if (typchkTraitChainHas(env, type->as.genericParam.boundTraits[i],
                            traitName))
      return true;
  }

  return false;
}

typedef enum {
  BOUND_METHOD_FOUND,
  BOUND_METHOD_MISSING,
  BOUND_METHOD_AMBIGUOUS
} BoundMethodResult;

// The type of a method a generic parameter's bounds give it, with `Self` read
// as the parameter. The method is looked up on each bound trait and then on
// its supertraits. A method that two different traits both have is ambiguous,
// and the two trait names are written to `first` and `second`.
static BoundMethodResult
typchkBoundMethodLookup(TypeEnv *env, Type *param, Token name, Type **found,
                        InternedName *first, InternedName *second, int *def) {
  *found = NULL;
  *def = -1;

  for (int i = 0; i < param->as.genericParam.boundCount; i++) {
    InternedName current = param->as.genericParam.boundTraits[i];

    for (int step = 0; step <= env->traitCount; step++) {
      Type *trait = typchkTypeEnvLookupTrait(env, internedNameToToken(current));

      if (trait == NULL)
        break;

      Type *methodType = typeTraitInstanceMethodLookup(trait, name);

      if (methodType != NULL) {
        if (*found != NULL && !internedNamesEqual(*first, current)) {
          *second = current;
          return BOUND_METHOD_AMBIGUOUS;
        }

        if (*found == NULL) {
          int argCount =
              step == 0 ? typeGenericParamBoundArgCount(param, i) : 0;

          if (argCount > 0) {
            methodType = typeSubstituteGenericParams(
                methodType, typeGenericParamBoundArgs(param, i), argCount);
          }

          *found = typeSubstituteSelf(methodType, param);
          *first = current;
          *def = typeTraitInstanceMethodDef(trait, name);
        }
        break;
      }

      if (!trait->as.trait_.hasSupertrait)
        break;

      current = trait->as.trait_.supertraitName;
    }
  }

  return *found != NULL ? BOUND_METHOD_FOUND : BOUND_METHOD_MISSING;
}

// `number` and `integer`, which only a native's declaration can use. They
// accept any number or integer kind.
static Type *typchkResolveNativeTypeName(Token *name) {
  if (tokenTextEquals(name, "number"))
    return typeAnyNumber();
  if (tokenTextEquals(name, "integer"))
    return typeAnyInteger();

  return NULL;
}

static bool typchkTypeArgsMeetBounds(TypeEnv *env, InternedName owner,
                                     Type **params, Type **args, int count,
                                     Token *token, AstNode *node);

// Resolves a type written with type arguments, such as `Box[f64]`, or
// `Wrapper[i64]`: the alias's target with its parameters replaced by the
// arguments.
// Resolves a type written in the source. `never` is only accepted where
// `neverOk` is set: a return type, or a type argument.
static Type *typchkResolveTypeIn(TypeEnv *env, AstNode *typeAnnotation,
                                 bool neverOk);

static Type *typchkInstantiateGenericAlias(TypeEnv *env, TypeNode *t,
                                           GenericAlias *alias) {
  if (t->genericArgCount != alias->paramCount) {
    typchkErrorAtTokenFmt(&t->name, "'%.*s' takes %d type argument(s), got %d.",
                          t->name.length, t->name.start, alias->paramCount,
                          t->genericArgCount);
    return NULL;
  }

  Type **typeArgs =
      (Type **)typesAllocRaw((size_t)t->genericArgCount * sizeof(Type *));

  for (int i = 0; i < t->genericArgCount; i++) {
    typeArgs[i] = typchkResolveTypeIn(env, t->genericArgs[i], true);

    if (typeArgs[i] == NULL)
      return NULL;
  }

  // The alias's own error was already reported
  if (alias->target == NULL)
    return NULL;

  if (!typchkTypeArgsMeetBounds(env, alias->name, alias->params, typeArgs,
                                t->genericArgCount, &t->name, NULL))
    return NULL;

  return typeSubstituteGenericParams(alias->target, typeArgs,
                                     t->genericArgCount);
}

// Whether the impl being checked is for an unknown type. The error about its
// name covers what else can't be used because of it.
static bool typchkIsInUnknownImpl(const TypeEnv *env) {
  return env->_currentImplSelfType != NULL &&
         env->_currentImplSelfType->kind == TYPE_UNKNOWN;
}

// `Self` was used where a struct is needed. Inside a primitive's impl block
// `Self` is the primitive, which has no fields or static methods.
static void typchkErrorSelfIsNotAStruct(TypeEnv *env, Token *token) {
  if (typchkIsInUnknownImpl(env))
    return;

  if (env->_currentPrimitiveOwner != NULL) {
    typchkErrorAtTokenFmt(token, "'Self' is '%s' in this impl, not a struct.",
                          env->_currentPrimitiveOwner);
    return;
  }

  typchkErrorAtToken(token, "'Self' can only be used inside an impl block.");
}

// `Self[U]` inside the impl of a generic struct.
static Type *typchkResolveGenericInstance(TypeEnv *env, TypeNode *t) {
  Type *declaration;

  if (tokenTextEquals(&t->name, "Self")) {
    declaration = env->_currentImplTargetType;

    if (declaration == NULL) {
      typchkErrorSelfIsNotAStruct(env, &t->name);
      return NULL;
    }
  } else {
    declaration = typchkTypeEnvLookupDeclared(env, t->name);
  }

  if (declaration == NULL) {
    GenericAlias *alias = genericAliasLookup(env, t->name);

    if (alias == NULL) {
      if (typchkTypeEnvLookupAlias(env, t->name) != NULL)
        typchkErrorAtTokenFmt(&t->name, "'%.*s' doesn't take type arguments.",
                              t->name.length, t->name.start);
      else
        typchkErrorAtToken(&t->name, "Unknown type.");
      return NULL;
    }

    return typchkInstantiateGenericAlias(env, t, alias);
  }

  // Its parameters can be what did not parse
  if (typchkHasBrokenTypeDecl &&
      typeDeclaredHasUnresolvedMembers(declaration) &&
      (!typeDeclaredIsGeneric(declaration) ||
       typeGenerics(declaration)->genericParamCount != t->genericArgCount))
    return typeUnknown();

  if (!typeDeclaredIsGeneric(declaration)) {
    typchkErrorAtTokenFmt(&t->name, "'%.*s' doesn't take type arguments.",
                          t->name.length, t->name.start);
    return NULL;
  }

  int expected = typeGenerics(declaration)->genericParamCount;

  if (t->genericArgCount != expected) {
    typchkErrorAtTokenFmt(&t->name, "'%.*s' takes %d type argument(s), got %d.",
                          t->name.length, t->name.start, expected,
                          t->genericArgCount);
    return NULL;
  }

  Type **typeArgs =
      (Type **)typesAllocRaw((size_t)t->genericArgCount * sizeof(Type *));

  for (int i = 0; i < t->genericArgCount; i++) {
    typeArgs[i] = typchkResolveTypeIn(env, t->genericArgs[i], true);

    if (typeArgs[i] == NULL)
      return NULL; // already reported below the recursive call
  }

  if (!typchkTypeArgsMeetBounds(env, typeDeclaredName(declaration),
                                typeGenerics(declaration)->genericParams,
                                typeArgs, t->genericArgCount, &t->name, NULL))
    return NULL;

  return typeDeclaredInstance(declaration, typeArgs, t->genericArgCount);
}

// The `const` parameter named as an array's length, such as the `N` of
// `[T; N]`, or NULL after reporting that there is none.
static Type *typchkResolveLength(TypeEnv *env, Token *name) {
  Type *param =
      bindingArrayLookup(env->_genericParams, env->_genericParamCount, *name);

  if (param == NULL) {
    if (tokenTextEquals(name, "_")) {
      typchkErrorAtToken(name, "Unknown length '_'.");
    } else {
      typchkErrorAtTokenFmt(name,
                            "Unknown length '%.*s'. Declare it as 'const "
                            "%.*s'.",
                            name->length, name->start, name->length,
                            name->start);
    }
    return NULL;
  }

  if (!param->as.genericParam.isLength) {
    typchkErrorAtTokenFmt(name, "'%.*s' is a type, not a length.", name->length,
                          name->start);
    return NULL;
  }

  return param;
}

// The number written as an array's length, or -1 after reporting that the
// expression isn't one.
static int typchkLiteralLength(AstNode *length) {
  LiteralNode *literal = &length->as.literal;

  if (length->kind != NODE_LITERAL || literal->kind != LITERAL_NUMBER ||
      !literal->as.number.literalIsPlainInteger) {
    typchkErrorAtNode(length,
                      "Array length must be a whole number, as in '[i64; 3]'.");
    return -1;
  }

  if (!literal->as.number.literalValueFits ||
      literal->as.number.literalValue > INT_MAX) {
    typchkErrorAtNode(length, "Array length is too large.");
    return -1;
  }

  return (int)literal->as.number.literalValue;
}

// The array type with the length written as `length`, or NULL after reporting
// why it isn't a length.
static Type *typchkResolveArray(TypeEnv *env, Type *elementType,
                                AstNode *length) {
  if (length->kind == NODE_VARIABLE) {
    Token *name = &length->as.variable.name;
    bool isDeclared =
        bindingArrayLookup(env->_genericParams, env->_genericParamCount,
                           *name) != NULL;

    // Only the standard library declares `const` parameters to name here
    if (isDeclared || env->_isStdlib) {
      Type *param = typchkResolveLength(env, name);

      if (param != NULL)
        typchkRecordUseOfDef(env, length->span,
                             typchkTypeEnvLookupGenericParamDef(env, *name));

      return elementType == NULL || param == NULL
                 ? NULL
                 : typeArrayOfParam(elementType, param);
    }

    typchkErrorAtToken(
        name, "Array length must be a whole number, as in '[i64; 3]'.");
    return NULL;
  }

  int value = typchkLiteralLength(length);

  return elementType == NULL || value < 0 ? NULL
                                          : typeArray(elementType, value);
}

Type *typchkResolveType(TypeEnv *env, AstNode *typeAnnotation) {
  return typchkResolveTypeIn(env, typeAnnotation, false);
}

static Type *typchkResolveTypeIn(TypeEnv *env, AstNode *typeAnnotation,
                                 bool neverOk) {
  if (typeAnnotation->kind == NODE_ERROR ||
      (typeAnnotation->kind == NODE_TYPE &&
       typeAnnotation->as.type_.name.length == 0))
    return typeUnknown();

  if (typeAnnotation->kind == NODE_TYPE_FUNCTION) {
    TypeFunctionNode *fn = &typeAnnotation->as.typeFunction;

    Type **paramTypes = NULL;
    if (fn->paramCount > 0) {
      paramTypes = (Type **)typesAllocRaw(fn->paramCount * sizeof(Type *));
      for (int i = 0; i < fn->paramCount; i++) {
        Type *paramType = typchkResolveType(env, fn->paramTypes[i]);
        if (paramType == NULL)
          return NULL; // error already reported below the recursive call
        paramTypes[i] = paramType;
      }
    }

    Type *returnType = typchkResolveTypeIn(env, fn->returnType, true);
    if (returnType == NULL)
      return NULL;

    return typeFunction(paramTypes, fn->paramCount, returnType);
  }

  if (typeAnnotation->kind == NODE_TYPE_LIST) {
    Type *elementType =
        typchkResolveTypeIn(env, typeAnnotation->as.typeList.elementType, true);
    return elementType == NULL ? NULL : typeList(elementType);
  }

  if (typeAnnotation->kind == NODE_TYPE_ARRAY) {
    Type *elementType = typchkResolveTypeIn(
        env, typeAnnotation->as.typeArray.elementType, true);

    return typchkResolveArray(env, elementType,
                              typeAnnotation->as.typeArray.length);
  }

  if (typeAnnotation->kind == NODE_TYPE_TUPLE) {
    TypeTupleNode *tuple = &typeAnnotation->as.typeTuple;
    Type **itemTypes =
        (Type **)typesAllocRaw((size_t)tuple->count * sizeof(Type *));
    bool ok = true;

    // Resolve every item, to report each unknown type
    for (int i = 0; i < tuple->count; i++) {
      itemTypes[i] = typchkResolveType(env, tuple->itemTypes[i]);
      ok = ok && itemTypes[i] != NULL;
    }

    return ok ? typeTuple(itemTypes, tuple->count) : NULL;
  }

  TypeNode *t = &typeAnnotation->as.type_;

  // A parameter hides any type of the same name inside its declaration
  Type *genericParam =
      bindingArrayLookup(env->_genericParams, env->_genericParamCount, t->name);
  if (genericParam != NULL) {
    typchkRecordTypeUse(env, t->nameSpan, t->name);

    if (genericParam->as.genericParam.isLength) {
      typchkErrorAtTokenFmt(&t->name, "'%.*s' is a length, not a type.",
                            t->name.length, t->name.start);
      return NULL;
    }
    if (t->genericArgCount > 0) {
      typchkErrorAtTokenFmt(&t->name, "'%.*s' doesn't take type arguments.",
                            t->name.length, t->name.start);
      return NULL;
    }
    return genericParam;
  }

  if (env->_resolvingNative && t->genericArgCount == 0) {
    Type *nativeType = typchkResolveNativeTypeName(&t->name);
    if (nativeType != NULL)
      return nativeType;
  }

  if (t->genericArgCount > 0) {
    typchkRecordTypeUse(env, t->nameSpan, t->name);
    return typchkResolveGenericInstance(env, t);
  }

  Span nameSpan = t->nameSpan;

  if (tokenTextEquals(&t->name, "unit"))
    return typchkRecordBuiltinUse(env, nameSpan, t->name, typeUnit());
  if (tokenTextEquals(&t->name, "never")) {
    if (!neverOk) {
      typchkErrorAtToken(&t->name,
                         "'never' can only be a return type or a type "
                         "argument.");
      return NULL;
    }

    return typchkRecordBuiltinUse(env, nameSpan, t->name, typeNever());
  }
  if (tokenTextEquals(&t->name, "bool"))
    return typchkRecordBuiltinUse(env, nameSpan, t->name, typeBool());
  if (tokenTextEquals(&t->name, "string"))
    return typchkRecordBuiltinUse(env, nameSpan, t->name, typeString());
  NumberKind numberKind;
  if (numberKindFromName(t->name.start, t->name.length, &numberKind))
    return typchkRecordBuiltinUse(env, nameSpan, t->name,
                                  typeNumber(numberKind));
  if (tokenTextEquals(&t->name, "Self")) {
    typchkRecordTypeUse(env, t->nameSpan, t->name);

    if (env->_currentImplSelfType != NULL)
      return env->_currentImplSelfType;

    return env->_currentImplTargetType != NULL ? env->_currentImplTargetType
                                               : typeSelfPlaceholder();
  }

  Type *declaredType = typchkTypeEnvLookupDeclared(env, t->name);
  if (declaredType != NULL) {
    typchkRecordTypeUse(env, t->nameSpan, t->name);

    if (typeDeclaredIsGeneric(declaredType)) {
      typchkErrorAtTokenFmt(&t->name, "'%.*s' needs %d type argument(s).",
                            t->name.length, t->name.start,
                            typeGenerics(declaredType)->genericParamCount);
      return NULL;
    }
    return declaredType;
  }

  Type *aliasType = typchkTypeEnvLookupAlias(env, t->name);
  if (aliasType != NULL) {
    typchkRecordTypeUse(env, t->nameSpan, t->name);
    return aliasType;
  }

  GenericAlias *genericAlias = genericAliasLookup(env, t->name);
  if (genericAlias != NULL) {
    typchkRecordTypeUse(env, t->nameSpan, t->name);
    typchkErrorAtTokenFmt(&t->name, "'%.*s' needs %d type argument(s).",
                          t->name.length, t->name.start,
                          genericAlias->paramCount);
    return NULL;
  }

  typchkErrorAtToken(&t->name, "Unknown type.");
  return NULL;
}

static Type *typchkInferLiteral(AstNode *node);
static Type *typchkInferUnary(TypeEnv *env, AstNode *node);
static Type *typchkInferBinary(TypeEnv *env, AstNode *node);
static Type *typchkInferCast(TypeEnv *env, AstNode *node);
static Type *typchkInferVariable(TypeEnv *env, AstNode *node);
static Type *typchkInferAssign(TypeEnv *env, AstNode *node);
static Type *typchkInferLogical(TypeEnv *env, AstNode *node);
static Type *typchkInferOrElse(TypeEnv *env, AstNode *node);
static Type *typchkInferCall(TypeEnv *env, AstNode *node);
static Type *typchkCheckCallAgainstFunctionType(TypeEnv *env, AstNode *node,
                                                Type *calleeType,
                                                AstNode **args, int argCount);
static Type *typchkInferGet(TypeEnv *env, AstNode *node);
static Type *typchkInferVariant(TypeEnv *env, AstNode *node);
static bool typchkTypeMeetsBound(TypeEnv *env, Type *arg, InternedName bound);
static bool typchkIsListOrArray(const Type *type);
static Type *typchkInferBareVariant(TypeEnv *env, AstNode *node);
static bool typchkIsTypeParameter(TypeEnv *env, Token name);
static Type *typchkInferTraitMethod(TypeEnv *env, GetNode *get,
                                    Token traitToken, Type *objectType,
                                    Type **given);
static void typchkMarkViaTrait(GetNode *get, InternedName trait);
static PrimitiveMethod *
typchkPrimitiveOtherTraitMethod(TypeEnv *env, const PrimitiveMethod *found);
static void typchkErrorAmbiguousMethod(TypeEnv *env, Token *method,
                                       InternedName first, InternedName second);
static const char *typchkPrimitiveOwner(const Type *type);
static PrimitiveMethod *
typchkPrimitiveMethodLookup(TypeEnv *env, const char *owner, Token name);
static PrimitiveMethod *
typchkPrimitiveTraitMethodLookup(TypeEnv *env, const char *owner, Token name,
                                 const InternedName *trait);
static Type *typchkInferSet(TypeEnv *env, AstNode *node);
static Type *typchkInferSelf(TypeEnv *env, AstNode *node);
static Type *typchkInferIndexGet(TypeEnv *env, AstNode *node);
static Type *typchkInferIndexSet(TypeEnv *env, AstNode *node);
static bool typchkCheckFieldAccess(TypeEnv *env, Type *type, Token *field);
static Type *typchkInsideImplOf(TypeEnv *env);
static bool typchkErrorTraitNeedsUse(TypeEnv *env, Type *type, Token *name,
                                     bool hasSelf);
static Type *typchkInferStructInit(TypeEnv *env, AstNode *node);
static Type *typchkInferVariantCall(TypeEnv *env, AstNode *node,
                                    Type *expected);
static Type *typchkInferVariantInit(TypeEnv *env, AstNode *node);
static Type *typchkNeverIfBuiltFromNever(Type *type);
static Type *typchkInferArray(TypeEnv *env, AstNode *node);
static Type *typchkInferInterpString(TypeEnv *env, AstNode *node);
static Type *typchkInferIf(TypeEnv *env, AstNode *node);
static Type *typchkInferMatch(TypeEnv *env, AstNode *node);
static bool typchkAlwaysYields(TypeEnv *env, AstNode *node);
static Type *typchkInferBlock(TypeEnv *env, AstNode *node);
static bool typchkCheckInto(TypeEnv *env, AstNode *node, Type *expected,
                            Type **actualOut, Reason reason);
static Type *typchkCheckBlockContents(TypeEnv *env, BlockNode *block,
                                      Type *expectedValueType, Reason reason,
                                      Type *valueHint);
static Type *typchkInferHinted(TypeEnv *env, AstNode *node, Type *hint);
static Type *typchkCheckOrInferLambda(TypeEnv *env, AstNode *node,
                                      Type *expected, Reason reason);
static Type *typchkCheckLambdaBody(TypeEnv *env, AstNode *node, Type *expected,
                                   Reason reason, Type **paramTypes);
static void typchkCheckVarDecl(TypeEnv *env, AstNode *node);
static void typchkCheckVarDeclWithType(TypeEnv *env, AstNode *node,
                                       Type *declaredType);
static void typchkCheckPattern(TypeEnv *env, AstNode *pattern, Type *type);
static void typchkDeclarePatternUnknown(TypeEnv *env, AstNode *pattern);
static InfoRef typchkEnterPattern(TypeEnv *env, const AstNode *pattern,
                                  int *entry);
static void typchkCheckFunctionDecl(TypeEnv *env, AstNode *node);
static bool typchkMembersUnreliable(Type *type);
static void typchkRecordSkipped(TypeEnv *env, AstNode *node);
static void typchkInferWithoutType(TypeEnv *env, AstNode *node);
static Type *typchkLookupVariableType(TypeEnv *env, Token *name);
static void typchkRecordUse(TypeEnv *env, Span span, Token name);
static bool typchkIsBound(TypeEnv *env, Token name);
static void typchkRecordImplTargetUse(TypeEnv *env, const ImplNode *impl);
static bool typchkIsGenericNonNative(Type *type);
static bool typchkCheckGenericFunctionValue(TypeEnv *env, AstNode *node,
                                            Type *genericType, Type *expected,
                                            Reason reason);
static Type *typchkFillGenericFunctionValue(TypeEnv *env, AstNode *node,
                                            Type *genericType, Type *expected);
static Type *typchkStructInitDeclaration(TypeEnv *env, StructInitNode *si,
                                         Type *expected);
static Type *typchkAliasedType(TypeEnv *env, Token name, int firstIndex,
                               Type ***params, int *count);
static Token typchkDeclaredNameToken(const Type *declaredType, int line);
static void typchkRememberStructMember(TypeEnv *env, Type *objectType,
                                       Type *declared);
static bool typchkCheckGenericStructInit(TypeEnv *env, AstNode *node,
                                         Type *expected, Reason reason);

// The largest integer a literal can be while still being exact in the kind.
static uint64_t typchkLargestExactInteger(NumberKind kind) {
  if (kind == NUMBER_KIND_F32)
    return (uint64_t)1 << 24;

  if (kind == NUMBER_KIND_F64)
    return (uint64_t)1 << 53;

  return numberKindMax(kind);
}

// A type that says nothing about what its value is: never, or a function that
// never returns, which fits any function with the same parameters.
static bool typchkIsNeverLike(const Type *type) {
  return type->kind == TYPE_NEVER ||
         (type->kind == TYPE_FN && type->as.function.returnType != NULL &&
          type->as.function.returnType->kind == TYPE_NEVER);
}

static bool typchkIsPlainIntegerLiteral(AstNode *node) {
  return node->kind == NODE_LITERAL &&
         node->as.literal.kind == LITERAL_NUMBER &&
         node->as.literal.as.number.literalIsPlainInteger;
}

// Whether a plain integer literal, such as `65`, can be written exactly in
// `kind`. Suffixed and decimal literals are an explicit choice and never fit.
static bool typchkPlainIntegerFits(AstNode *literal, NumberKind kind) {
  if (!typchkIsPlainIntegerLiteral(literal))
    return false;

  uint64_t value = literal->as.literal.as.number.literalValue;

  return literal->as.literal.as.number.literalValueFits &&
         value <= typchkLargestExactInteger(kind);
}

// Whether `-literal` can be written exactly in `kind`, which includes the
// smallest value of a signed kind, such as `-128` for `i8`.
static bool typchkNegatedPlainIntegerFits(AstNode *literal, NumberKind kind) {
  const NumberKindInfo *info = numberKindInfo(kind);

  if (!info->isSigned || !typchkIsPlainIntegerLiteral(literal) ||
      !literal->as.literal.as.number.literalValueFits)
    return false;

  uint64_t largest = info->isFloat ? typchkLargestExactInteger(kind)
                                   : 0 - (uint64_t)numberKindMin(kind);

  return literal->as.literal.as.number.literalValue <= largest;
}

// Rewrites a plain integer literal as a literal of `kind`. The compiler reads
// the literal's kind, so this happens before compilation.
static void typchkSetPlainIntegerKind(AstNode *literal, NumberKind kind) {
  LiteralNode *lit = &literal->as.literal;

  lit->as.number.kind = kind;
  lit->as.number.literalIsPlainInteger = false;

  if (numberKindInfo(kind)->isFloat)
    lit->as.number.as.f64 = (double)lit->as.number.literalValue;
  else
    lit->as.number.as.u64 = lit->as.number.literalValue;
}

// Rewrites `-literal` as one negative literal of `kind`.
static void typchkFoldNegatedPlainInteger(AstNode *node, NumberKind kind) {
  uint64_t value = node->as.unary.operand->as.literal.as.number.literalValue;

  node->kind = NODE_LITERAL;
  node->as.literal.kind = LITERAL_NUMBER;
  node->as.literal.as.number.kind = kind;
  node->as.literal.as.number.literalIsPlainInteger = false;

  if (numberKindInfo(kind)->isFloat)
    node->as.literal.as.number.as.f64 = -(double)value;
  else
    node->as.literal.as.number.as.i64 = (int64_t)(0 - value);
}

static bool typchkIsArithmeticOperator(TokenType type) {
  return type == TOKEN_PLUS || type == TOKEN_MINUS || type == TOKEN_STAR ||
         type == TOKEN_SLASH || type == TOKEN_MODULO;
}

// Called on each leaf of literal arithmetic: a number literal or `-literal`.
// Returning false stops the walk.
typedef bool (*LiteralLeafVisitor)(AstNode *leaf, NumberKind kind,
                                   void *context);

// Walks a value made only of number literals, brackets, `-` and arithmetic,
// such as `(1 + 2) * -3`, calling `visit` on each leaf. Returns false if the
// value is anything else, if `visit` returns false, or if `-` is applied to
// more than a literal while `kind` is unsigned.
static bool typchkVisitLiteralArithmetic(AstNode *node, NumberKind kind,
                                         LiteralLeafVisitor visit,
                                         void *context) {
  switch (node->kind) {
  case NODE_LITERAL:
    return node->as.literal.kind == LITERAL_NUMBER &&
           visit(node, kind, context);
  case NODE_GROUPING:
    return typchkVisitLiteralArithmetic(node->as.grouping.inner, kind, visit,
                                        context);
  case NODE_UNARY:
    if (node->as.unary.op.type != TOKEN_MINUS)
      return false;
    if (typchkIsPlainIntegerLiteral(node->as.unary.operand))
      return visit(node, kind, context);
    return numberKindInfo(kind)->isSigned &&
           typchkVisitLiteralArithmetic(node->as.unary.operand, kind, visit,
                                        context);
  case NODE_BINARY:
    return typchkIsArithmeticOperator(node->as.binary.op.type) &&
           typchkVisitLiteralArithmetic(node->as.binary.left, kind, visit,
                                        context) &&
           typchkVisitLiteralArithmetic(node->as.binary.right, kind, visit,
                                        context);
  default:
    return false;
  }
}

// A leaf fits if it can be written exactly in `kind` or already is `kind`.
static bool typchkLiteralLeafFits(AstNode *leaf, NumberKind kind,
                                  void *context) {
  (void)context;

  if (leaf->kind == NODE_UNARY)
    return typchkNegatedPlainIntegerFits(leaf->as.unary.operand, kind);

  if (typchkIsPlainIntegerLiteral(leaf))
    return typchkPlainIntegerFits(leaf, kind);

  return leaf->as.literal.as.number.kind == kind;
}

static bool typchkSetLiteralLeafKind(AstNode *leaf, NumberKind kind,
                                     void *context) {
  (void)context;

  if (leaf->kind == NODE_UNARY)
    typchkFoldNegatedPlainInteger(leaf, kind);
  else if (typchkIsPlainIntegerLiteral(leaf))
    typchkSetPlainIntegerKind(leaf, kind);

  return true;
}

static bool typchkLiteralLeafIsPlainInteger(AstNode *leaf, NumberKind kind,
                                            void *context) {
  (void)kind;
  (void)context;
  return leaf->kind == NODE_UNARY || typchkIsPlainIntegerLiteral(leaf);
}

// Whether every number in literal arithmetic can be of `kind`.
static bool typchkLiteralArithmeticFits(AstNode *node, NumberKind kind) {
  return typchkVisitLiteralArithmetic(node, kind, typchkLiteralLeafFits, NULL);
}

// Whether a value is literal arithmetic made only of plain integers, such as
// `2 * 3`, so it has no number type of its own until something gives it one.
static bool typchkIsPlainIntegerArithmetic(AstNode *node) {
  return typchkVisitLiteralArithmetic(node, NUMBER_KIND_I64,
                                      typchkLiteralLeafIsPlainInteger, NULL);
}

// Records the first leaf that doesn't fit `kind` in `context`.
static bool typchkFindMisfitLeaf(AstNode *leaf, NumberKind kind,
                                 void *context) {
  if (typchkLiteralLeafFits(leaf, kind, NULL))
    return true;

  *(AstNode **)context = leaf;
  return false;
}

// Reports why plain integer arithmetic can't be `kind`, naming the literal
// and what `kind` holds, e.g. "Integer literal 300 doesn't fit in u8, which
// holds 0 to 255."
static void typchkReportLiteralMisfit(AstNode *node, NumberKind kind,
                                      Reason reason) {
  const NumberKindInfo *info = numberKindInfo(kind);
  AstNode *leaf = NULL;

  typchkVisitLiteralArithmetic(node, kind, typchkFindMisfitLeaf, &leaf);

  if (leaf == NULL) {
    typchkErrorMismatch(node, reason, NULL, NULL, "%s can't be negative.",
                        info->name);
    return;
  }

  bool negative = leaf->kind == NODE_UNARY;
  AstNode *literal = negative ? leaf->as.unary.operand : leaf;

  if (!literal->as.literal.as.number.literalValueFits) {
    typchkErrorAtNode(leaf,
                      "Integer literal is too large for any number type.");
    return;
  }

  char value[32];
  snprintf(value, sizeof(value), "%s%llu ", negative ? "-" : "",
           (unsigned long long)literal->as.literal.as.number.literalValue);

  if (info->isFloat) {
    unsigned long long largest =
        (unsigned long long)typchkLargestExactInteger(kind);
    typchkErrorMismatch(leaf, reason, NULL, NULL,
                        "Integer literal %scan't be stored exactly in %s, "
                        "which holds whole numbers from -%llu to %llu "
                        "exactly.",
                        value, info->name, largest, largest);
    return;
  }

  typchkErrorMismatch(leaf, reason, NULL, NULL,
                      "Integer literal %sdoesn't fit in %s, which holds "
                      "%lld to %llu.",
                      value, info->name, (long long)numberKindMin(kind),
                      (unsigned long long)numberKindMax(kind));
}

// Called on a value, or a value it comes from. Returns true when it handled
// the value, which stops the walk going inside it.
typedef bool (*ValueSourceVisitor)(AstNode *value, NumberKind kind,
                                   void *context);

// Walks the places a value comes from: the value itself, or the value inside
// brackets, both if/else branches and a block's last value. Returns whether
// `visit` handled any of them.
static bool typchkVisitValueSources(AstNode *node, NumberKind kind,
                                    ValueSourceVisitor visit, void *context) {
  if (node == NULL)
    return false;

  if (visit(node, kind, context))
    return true;

  switch (node->kind) {
  case NODE_GROUPING:
    return typchkVisitValueSources(node->as.grouping.inner, kind, visit,
                                   context);
  case NODE_IF: {
    bool thenHandled =
        typchkVisitValueSources(node->as.if_.thenBranch, kind, visit, context);
    bool elseHandled =
        typchkVisitValueSources(node->as.if_.elseBranch, kind, visit, context);
    return thenHandled || elseHandled;
  }
  case NODE_MATCH: {
    bool handled = false;

    for (int i = 0; i < node->as.match_.armCount; i++)
      handled |= typchkVisitValueSources(node->as.match_.arms[i].body, kind,
                                         visit, context);

    return handled;
  }
  case NODE_BLOCK:
    return typchkVisitValueSources(node->as.block.value, kind, visit, context);
  default:
    return false;
  }
}

static bool typchkSetLiteralArithmeticKind(AstNode *value, NumberKind kind,
                                           void *context) {
  (void)context;

  if (!typchkLiteralArithmeticFits(value, kind))
    return false;

  typchkVisitLiteralArithmetic(value, kind, typchkSetLiteralLeafKind, NULL);
  return true;
}

// Plain integer arithmetic that is still plain didn't fit the expected kind.
// `context` is the Reason the kind was expected.
static bool typchkReportPlainIntegerArithmetic(AstNode *value, NumberKind kind,
                                               void *context) {
  if (!typchkIsPlainIntegerArithmetic(value))
    return false;

  typchkReportLiteralMisfit(value, kind, *(Reason *)context);
  return true;
}

static bool typchkIsPlainIntegerSource(AstNode *value, NumberKind kind,
                                       void *context) {
  (void)kind;
  (void)context;
  return typchkIsPlainIntegerArithmetic(value);
}

// Whether a value, or a value it comes from, is plain integer arithmetic, as
// in `if (flag) { 1 } else 2`.
static bool typchkHasPlainIntegerSource(AstNode *node) {
  return typchkVisitValueSources(node, NUMBER_KIND_I64,
                                 typchkIsPlainIntegerSource, NULL);
}

static bool typchkIsConcreteNumberType(Type *type) {
  return type != NULL && typeIsNumber(type) &&
         type->as.number.kind != NUMBER_KIND_COUNT;
}

typedef bool (*TupleItemVisitor)(AstNode *item, int position, void *context);

// Calls `visit` on each item of every tuple literal with `count` items that a
// value comes from. Returns false if any call did.
static bool typchkVisitTupleSourceItems(AstNode *node, int count,
                                        TupleItemVisitor visit, void *context) {
  if (node == NULL)
    return true;

  switch (node->kind) {
  case NODE_TUPLE: {
    if (node->as.tuple.count != count)
      return true;

    bool ok = true;

    for (int i = 0; i < count; i++) {
      if (!visit(node->as.tuple.items[i], i, context))
        ok = false;
    }

    return ok;
  }
  case NODE_GROUPING:
    return typchkVisitTupleSourceItems(node->as.grouping.inner, count, visit,
                                       context);
  case NODE_IF: {
    bool thenOk = typchkVisitTupleSourceItems(node->as.if_.thenBranch, count,
                                              visit, context);
    bool elseOk = typchkVisitTupleSourceItems(node->as.if_.elseBranch, count,
                                              visit, context);
    return thenOk && elseOk;
  }
  case NODE_MATCH: {
    bool ok = true;

    for (int i = 0; i < node->as.match_.armCount; i++) {
      if (!typchkVisitTupleSourceItems(node->as.match_.arms[i].body, count,
                                       visit, context))
        ok = false;
    }

    return ok;
  }
  case NODE_BLOCK:
    return typchkVisitTupleSourceItems(node->as.block.value, count, visit,
                                       context);
  default:
    return true;
  }
}

static bool typchkApplyExpectedNumberTypeBecause(AstNode *node, Type *expected,
                                                 Reason reason);

typedef struct {
  Type *expected;
  Reason reason;
} ExpectedTuple;

static bool typchkApplyExpectedTupleItemType(AstNode *item, int position,
                                             void *context) {
  ExpectedTuple *tuple = (ExpectedTuple *)context;
  Type *expected = tuple->expected->as.tuple.itemTypes[position];
  Type *declared = tuple->reason.declared;
  Type *declaredItem = declared != NULL && declared->kind == TYPE_TUPLE &&
                               position < declared->as.tuple.count
                           ? declared->as.tuple.itemTypes[position]
                           : NULL;

  return typchkApplyExpectedNumberTypeBecause(
      item, expected, typchkReasonPart(tuple->reason, declaredItem, expected));
}

// Gives the number literals in a value the number type expected of the value,
// so `let byte: u8 = 65;` needs no suffix and `let half: f64 = 7 / 2;` is 3.5.
// Arithmetic changes only when every number in it is a literal that fits, so
// a variable always keeps its own type. Plain integer arithmetic that can't
// be the expected type is reported. An expected tuple type does the same for
// each item of a tuple literal. Returns false after reporting.
static bool typchkApplyExpectedNumberTypeBecause(AstNode *node, Type *expected,
                                                 Reason reason) {
  if (node != NULL && expected != NULL && expected->kind == TYPE_TUPLE) {
    ExpectedTuple tuple = {expected, reason};
    return typchkVisitTupleSourceItems(node, expected->as.tuple.count,
                                       typchkApplyExpectedTupleItemType,
                                       &tuple);
  }

  if (node == NULL || !typchkIsConcreteNumberType(expected))
    return true;

  NumberKind kind = expected->as.number.kind;

  typchkVisitValueSources(node, kind, typchkSetLiteralArithmeticKind, NULL);

  return !typchkVisitValueSources(node, kind,
                                  typchkReportPlainIntegerArithmetic, &reason);
}

static bool typchkApplyExpectedNumberType(AstNode *node, Type *expected) {
  return typchkApplyExpectedNumberTypeBecause(node, expected, NO_REASON);
}

// An array index is a number of any kind.
static bool typchkCheckIndex(TypeEnv *env, AstNode *index) {
  Type *type = typchkInfer(env, index);

  if (type == NULL)
    return false;

  // An index that never finishes fits where an integer is expected
  if (type->kind == TYPE_NEVER)
    return true;

  if (!typeIsNumber(type)) {
    typchkErrorAtNodeFmt(index, "Array index must be an integer, got %s.",
                         typeToStringUnbound(type));
    return false;
  }

  if (numberKindInfo(type->as.number.kind)->isFloat) {
    typchkErrorAtNodeFmt(
        index, "Array index must be an integer, got %s. Cast it with `as`.",
        typeToStringUnbound(type));
    return false;
  }

  return true;
}

static Type *typchkInferTuple(TypeEnv *env, AstNode *node) {
  TupleNode *tuple = &node->as.tuple;
  Type **itemTypes =
      (Type **)typesAllocRaw((size_t)tuple->count * sizeof(Type *));

  bool hasNeverItem = false;

  for (int i = 0; i < tuple->count; i++) {
    itemTypes[i] = typchkInfer(env, tuple->items[i]);
    hasNeverItem = hasNeverItem ||
                   (itemTypes[i] != NULL && itemTypes[i]->kind == TYPE_NEVER);
  }

  // An item that never finishes means the tuple is never made
  if (hasNeverItem)
    return typeNever();

  return typeTuple(itemTypes, tuple->count);
}

// Checks a tuple literal item by item, so each item gets its expected type
static void typchkRecordSkipped(TypeEnv *env, AstNode *node);
static bool typchkCheckTuple(TypeEnv *env, AstNode *node, Type *expected,
                             Reason reason) {
  if (expected->kind != TYPE_TUPLE) {
    typchkErrorMismatch(node, reason, expected, NULL,
                        "Expected %s, got a tuple.",
                        typchkMismatchName(expected));
    for (int i = 0; i < node->as.tuple.count; i++)
      typchkRecordSkipped(env, node->as.tuple.items[i]);
    return false;
  }

  TupleNode *tuple = &node->as.tuple;

  if (tuple->count != expected->as.tuple.count) {
    typchkErrorMismatch(node, reason, expected, NULL,
                        "Expected %s, got a tuple with %d %s.",
                        typchkMismatchName(expected), tuple->count,
                        tuple->count == 1 ? "item" : "items");
    for (int i = 0; i < tuple->count; i++)
      typchkRecordSkipped(env, tuple->items[i]);
    return false;
  }

  Type *declared = reason.declared;
  bool hasDeclaredItems = declared != NULL && declared->kind == TYPE_TUPLE &&
                          declared->as.tuple.count == tuple->count;
  bool ok = true;

  for (int i = 0; i < tuple->count; i++) {
    Type *item = expected->as.tuple.itemTypes[i];
    Type *declaredItem =
        hasDeclaredItems ? declared->as.tuple.itemTypes[i] : NULL;

    if (!typchkCheckInto(env, tuple->items[i], item, NULL,
                         typchkReasonPart(reason, declaredItem, item)))
      ok = false;
  }

  return ok;
}

// Starts the entry for an expression and makes it the parent of the
// expressions inside it. Returns its position, or -1 when nothing is recorded.
static int typchkEnterSpan(TypeEnv *env, Span span, bool isBlock) {
  if (env->_info == NULL)
    return -1;

  int entry = typeInfoAddExpr(env->_info, span, env->_infoParent);
  env->_info->exprs[entry].isBlock = isBlock;
  env->_infoParent = (InfoRef){.table = INFO_EXPR, .index = entry};
  return entry;
}

static int typchkEnterExpr(TypeEnv *env, AstNode *node) {
  return typchkEnterSpan(env, node->span, node->kind == NODE_BLOCK);
}

// Makes the declaration at position `def` the parent of what is recorded next,
// and returns the parent to put back when the declaration's body is done. A
// `def` of -1 leaves the parent as it is.
static InfoRef typchkEnterDef(TypeEnv *env, int def) {
  InfoRef outer = env->_infoParent;

  if (def >= 0)
    env->_infoParent = (InfoRef){.table = INFO_DEF, .index = def};

  return outer;
}

// Ends the entry that typchkEnterExpr started, with the expression's type
static void typchkLeaveExpr(TypeEnv *env, int entry, Type *type) {
  if (entry < 0)
    return;

  InfoExpr *expr = &env->_info->exprs[entry];
  expr->type = type;
  env->_infoParent = expr->parent;
}

// Records the function a call names, which no inference of its own reaches. A
// generic function's type is the signature the call filled in.
static void typchkRecordCallee(TypeEnv *env, AstNode *callee, Type *type) {
  if (env->_info == NULL)
    return;

  int entry = typeInfoAddExpr(env->_info, callee->span, env->_infoParent);
  env->_info->exprs[entry].type = type;
  env->_filledCallee = NULL;
}

// A list or tuple that did not parse in full has no known number of items
static Type *typchkUnlessUnclosed(const AstNode *node, Type *type) {
  return node->broken ? typeUnknown() : type;
}

static Type *typchkInferInner(TypeEnv *env, AstNode *node);

// Infer the type of an expression
Type *typchkInfer(TypeEnv *env, AstNode *node) {
  int entry = typchkEnterExpr(env, node);
  Type *type = typchkInferInner(env, node);
  typchkLeaveExpr(env, entry, type);
  return type;
}

static Type *typchkInferInner(TypeEnv *env, AstNode *node) {
  switch (node->kind) {
  case NODE_ERROR:
    return typeUnknown();
  case NODE_LITERAL:
    return typchkInferLiteral(node);
  case NODE_UNARY:
    return typchkInferUnary(env, node);
  case NODE_BINARY:
    return typchkInferBinary(env, node);
  case NODE_CAST:
    return typchkInferCast(env, node);
  case NODE_GROUPING:
    return typchkInfer(env, node->as.grouping.inner);
  case NODE_VARIABLE:
    return typchkInferVariable(env, node);
  case NODE_ASSIGN:
    return typchkInferAssign(env, node);
  case NODE_AND:
  case NODE_OR:
    return typchkInferLogical(env, node);
  case NODE_OR_ELSE:
    return typchkInferOrElse(env, node);
  case NODE_CALL:
    return typchkInferCall(env, node);
  case NODE_GET:
    return typchkInferGet(env, node);
  case NODE_VARIANT:
    return typchkInferBareVariant(env, node);
  case NODE_SET:
    return typchkInferSet(env, node);
  case NODE_SELF:
    return typchkInferSelf(env, node);
  case NODE_INDEX_GET:
    return typchkInferIndexGet(env, node);
  case NODE_INDEX_SET:
    return typchkInferIndexSet(env, node);
  case NODE_STRUCT_INIT:
    return typchkInferStructInit(env, node);
  case NODE_ARRAY:
    return typchkUnlessUnclosed(node, typchkInferArray(env, node));
  case NODE_TUPLE:
    return typchkUnlessUnclosed(node, typchkInferTuple(env, node));
  case NODE_INTERP_STRING:
    return typchkInferInterpString(env, node);
  case NODE_IF:
    return typchkInferIf(env, node);
  case NODE_BLOCK:
    return typchkInferBlock(env, node);
  case NODE_FUNCTION:
    if (node->as.function.isLambda)
      return typchkCheckOrInferLambda(env, node, NULL, NO_REASON);
    typchkErrorAtNode(node, "Internal: unexpected function declaration in "
                            "expression position.");
    return NULL;
  case NODE_MATCH:
    return typchkInferMatch(env, node);
  default:
    typchkErrorAtNode(node, "Internal: this isn't a checkable expression.");
    return NULL;
  }
}

// Like typchkCheck. When the value is checked by working out its own type,
// that type is stored in `actualOut`, otherwise `actualOut` is left alone.
// `reason` is why the value is expected to have the type.
static bool typchkCheckInto(TypeEnv *env, AstNode *node, Type *expected,
                            Type **actualOut, Reason reason) {
  // A tuple literal gives each item its expected type as it is checked
  if (node->kind == NODE_TUPLE && expected != NULL) {
    int entry = typchkEnterExpr(env, node);
    bool ok = typchkCheckTuple(env, node, expected, reason);
    typchkLeaveExpr(env, entry, ok ? expected : NULL);
    return ok;
  }

  if (!typchkApplyExpectedNumberTypeBecause(node, expected, reason)) {
    typchkRecordSkipped(env, node);
    return false;
  }

  if (node->kind == NODE_FUNCTION && node->as.function.isLambda) {
    int entry = typchkEnterExpr(env, node);
    Type *lambda = typchkCheckOrInferLambda(env, node, expected, reason);
    typchkLeaveExpr(env, entry, lambda);
    return lambda != NULL;
  }

  if (node->kind == NODE_ARRAY && expected != NULL) {
    if (expected->kind != TYPE_LIST && expected->kind != TYPE_ARRAY) {
      typchkErrorMismatch(node, reason, expected, NULL,
                          "Expected %s, got an array.",
                          typchkMismatchName(expected));
      typchkRecordSkipped(env, node);
      return false;
    }

    int arrayEntry = typchkEnterExpr(env, node);

    ArrayNode *a = &node->as.array;
    bool isArray = expected->kind == TYPE_ARRAY;
    Type *elementType = isArray ? expected->as.array.elementType
                                : expected->as.list.elementType;

    a->isFixedSize = isArray;

    bool ok = true;

    // A length that callers still have to fill takes a literal of any size. A
    // fixed `const` length takes none, because the size isn't known
    Type *lengthParam = isArray ? expected->as.array.lengthParam : NULL;
    bool lengthIsOpen =
        lengthParam != NULL && !lengthParam->as.genericParam.isOpaque;

    if (isArray && !lengthIsOpen &&
        (lengthParam != NULL || a->count != expected->as.array.length)) {
      // The literal's type, so a filled in length can be named
      Type *literal = typeArray(elementType, a->count);

      typchkErrorMismatch(node, reason, expected, literal,
                          "Expected %s, got an array literal with %d %s.",
                          typchkMismatchName(expected), a->count,
                          a->count == 1 ? "item" : "items");
      ok = false;
    }

    Type *declaredElement = NULL;

    if (reason.declared != NULL && reason.declared->kind == TYPE_LIST)
      declaredElement = reason.declared->as.list.elementType;
    else if (reason.declared != NULL && reason.declared->kind == TYPE_ARRAY)
      declaredElement = reason.declared->as.array.elementType;

    Reason itemReason = typchkReasonPart(reason, declaredElement, elementType);

    for (int i = 0; i < a->count; i++) {
      AstNode *item = a->items[i];

      if (!typchkCheckInto(env, item, elementType, NULL, itemReason))
        ok = false;
    }

    typchkLeaveExpr(env, arrayEntry, ok ? expected : NULL);
    return ok;
  }

  if (node->kind == NODE_VARIABLE && expected != NULL &&
      expected->kind == TYPE_FN) {
    Type *named = typchkLookupVariableType(env, &node->as.variable.name);

    if (named != NULL && named->kind == TYPE_FN &&
        typchkIsGenericNonNative(named)) {
      int entry = typchkEnterExpr(env, node);
      typchkRecordUse(env, node->as.variable.nameSpan, node->as.variable.name);
      bool ok =
          typchkCheckGenericFunctionValue(env, node, named, expected, reason);
      typchkLeaveExpr(env, entry, ok ? expected : NULL);
      return ok;
    }
  }

  if (node->kind == NODE_STRUCT_INIT && expected != NULL &&
      expected->kind == TYPE_STRUCT &&
      typeGenerics(expected)->typeArgCount > 0 && typeIsFullyKnown(expected)) {
    Type *declaration =
        typchkStructInitDeclaration(env, &node->as.structInit, expected);

    if (declaration != NULL && declaration == typeStructDeclaration(expected) &&
        !typchkMembersUnreliable(declaration)) {
      int entry = typchkEnterExpr(env, node);
      bool ok = typchkCheckGenericStructInit(env, node, expected, reason);
      typchkLeaveExpr(env, entry, ok ? expected : NULL);
      return ok;
    }
  }

  if (node->kind == NODE_CALL)
    env->_callExpected = expected;

  if (node->kind == NODE_VARIANT ||
      (node->kind == NODE_STRUCT_INIT && node->as.structInit.variant != NULL))
    env->_variantExpected = expected;

  if (node->kind == NODE_IF || node->kind == NODE_MATCH ||
      node->kind == NODE_BLOCK)
    env->_branchExpected = expected;

  Type *actual = typchkInfer(env, node);

  if (actual == NULL)
    return true;

  if (expected == NULL)
    return true;

  if (expected->kind == TYPE_FN && actual->kind == TYPE_FN &&
      typchkIsGenericNonNative(actual))
    return typchkCheckGenericFunctionValue(env, node, actual, expected, reason);

  if (!typeAccepts(expected, actual)) {
    typchkErrorMismatch(node, reason, expected, actual, "Expected %s, got %s.",
                        typchkMismatchName(expected),
                        typchkMismatchName(actual));
    return false;
  }

  if (actualOut != NULL)
    *actualOut = actual;

  return true;
}

bool typchkCheck(TypeEnv *env, AstNode *node, Type *expected) {
  return typchkCheckInto(env, node, expected, NULL, NO_REASON);
}

// True if the struct's or enum's members couldn't be type checked
static bool typchkMembersUnreliable(Type *type) {
  return typeDeclaredHasUnresolvedMembers(type);
}

// The reason for a value given to a field of `owner`, whose type there is
// `expected`. A better reason that `from` already has is kept.
static Reason typchkStructFieldReason(Reason from, Type *owner,
                                      const Token *field, Type *expected) {
  if ((typchkCoversParts(from) && !typchkYieldsToField(from)) ||
      (from.declared != NULL && typeGenericParamCount(from.declared) > 0))
    return from;

  Type *declared = typeStructFieldLookup(typeStructDeclaration(owner), *field);

  if (declared == NULL || expected == NULL)
    return from;

  if (typeGenericParamCount(declared) == 0)
    return (Reason){.subject = SUBJECT_FIELD,
                    .name = field,
                    .owner = owner,
                    .expected = expected};

  if (typeGenerics(owner)->typeArgCount == 0)
    return from;

  Reason reason = {.owner = owner,
                   .ownerParamCount = typeGenerics(owner)->typeArgCount};

  return typchkReasonFor(reason, declared, expected);
}

// Infer the type of a literal value expression
static Type *typchkInferLiteral(AstNode *node) {
  LiteralNode *lit = &node->as.literal;
  switch (lit->kind) {
  case LITERAL_UNIT:
    return typeUnit();
  case LITERAL_BOOL:
    return typeBool();
  case LITERAL_NUMBER:
    if (lit->as.number.literalIsPlainInteger) {
      if (!lit->as.number.literalValueFits) {
        typchkErrorAtNode(node,
                          "Integer literal is too large for any number type.");
        return NULL;
      }

      if (lit->as.number.literalValue > numberKindMax(NUMBER_KIND_I64)) {
        typchkErrorAtNode(
            node,
            "Integer literal is too large for i64, add a suffix like u64.");
        return NULL;
      }

      return typeNumber(NUMBER_KIND_I64);
    }

    return typeNumber(lit->as.number.kind);
  case LITERAL_STRING:
    return typeString();
  }
  return NULL; // unreachable
}

typedef struct {
  TypeEnv *env;
  Type *type;
  Type *otherType;
  bool hasLiteral;
} TuplePairing;

static bool typchkPairNumberType(TypeEnv *env, AstNode *value, Type **type,
                                 Type *otherType);

static bool typchkPairTupleItem(AstNode *item, int position, void *context) {
  TuplePairing *pairing = (TuplePairing *)context;
  Type *itemType = pairing->type->as.tuple.itemTypes[position];
  pairing->hasLiteral = true;

  return typchkPairNumberType(pairing->env, item, &itemType,
                              pairing->otherType->as.tuple.itemTypes[position]);
}

// A plain integer value next to a number of another type takes that type, so
// `byte + 1` needs no suffix. Tuples of the same length do this item by item.
// Used for both sides of an operator and both branches of an if/else. Returns
// false after reporting a literal that can't be the other type.
static bool typchkPairNumberType(TypeEnv *env, AstNode *value, Type **type,
                                 Type *otherType) {
  if (*type == NULL || otherType == NULL || typesEqual(*type, otherType))
    return true;

  if ((*type)->kind == TYPE_TUPLE && otherType->kind == TYPE_TUPLE &&
      (*type)->as.tuple.count == otherType->as.tuple.count) {
    TuplePairing pairing = {env, *type, otherType, false};

    if (!typchkVisitTupleSourceItems(value, otherType->as.tuple.count,
                                     typchkPairTupleItem, &pairing))
      return false;

    if (!pairing.hasLiteral)
      return true;
  } else {
    if (!typeIsNumber(otherType) || !typeIsNumber(*type) ||
        !typchkHasPlainIntegerSource(value))
      return true;

    if (!typchkApplyExpectedNumberType(value, otherType))
      return false;
  }

  *type = typchkInfer(env, value);
  return *type != NULL;
}

// Infer the type of a unary expressoin
// Whether an operator can work on `type` through a trait, rather than as a
// built-in: a struct, or a generic parameter.
static bool typchkIsTraitOperand(Type *type) {
  return typeIsDeclared(type) || type->kind == TYPE_GENERIC_PARAM;
}

// Checks that `type` implements the trait of `entry`, which `-a` or `a + b`
// calls a method of. Reports it at `op` when it doesn't.
static bool typchkRequireOperatorTrait(TypeEnv *env, Type *type,
                                       const OperatorTrait *entry, Token *op) {
  InternedName trait = internTokenName(tokenFromCString(entry->trait));

  if (typchkTypeImplementsTrait(env, type, trait))
    return true;

  typchkErrorAtTokenFmt(op, "%s doesn't implement %s, required by '%.*s'.",
                        typeToStringUnbound(type), entry->trait, op->length,
                        op->start);
  return false;
}

static Type *typchkInferUnary(TypeEnv *env, AstNode *node) {
  UnaryNode *u = &node->as.unary;

  if (u->op.type == TOKEN_BANG) {
    return typchkCheck(env, u->operand, typeBool()) ? typeBool() : NULL;
  }

  // With no expected type, `-literal` is an i64. It stays plain so it can still
  // take the type of a paired value, as in `byte32 + -1`. Only the smallest
  // i64 is folded into one literal now, since its digits alone are too large
  // for an i64.
  if (typchkIsPlainIntegerLiteral(u->operand)) {
    Type *i64 = typeNumber(NUMBER_KIND_I64);
    AstNode *literal = u->operand;

    if (!typchkNegatedPlainIntegerFits(literal, NUMBER_KIND_I64)) {
      typchkReportLiteralMisfit(node, NUMBER_KIND_I64, NO_REASON);
      return NULL;
    }

    if (literal->as.literal.as.number.literalValue >
        numberKindMax(NUMBER_KIND_I64))
      typchkFoldNegatedPlainInteger(node, NUMBER_KIND_I64);
    else
      typchkLeaveExpr(env, typchkEnterExpr(env, literal), i64);

    return i64;
  }

  Type *operandType = typchkInfer(env, u->operand);

  if (operandType == NULL)
    return NULL;

  // Negating something that never finishes never finishes
  if (operandType->kind == TYPE_NEVER)
    return operandType;

  if (typchkIsTraitOperand(operandType)) {
    u->traitDispatch = operatorTraitFor(u->op.type, /*isUnary=*/true);
    return typchkRequireOperatorTrait(env, operandType, u->traitDispatch,
                                      &u->op)
               ? operandType
               : NULL;
  }

  if (!typeIsNumber(operandType)) {
    typchkErrorAtTokenFmt(&u->op, "Can't negate %s.",
                          typeToStringUnbound(operandType));
    return NULL;
  }

  if (!numberKindInfo(operandType->as.number.kind)->isSigned) {
    typchkErrorAtTokenFmt(&u->op, "Can't negate %s.",
                          typeToStringUnbound(operandType));
    return NULL;
  }

  return operandType;
}

// Infer the type of a binary expression
// Does the type have a Display impl, and so a to_string() method?
static bool typeImplementsDisplay(TypeEnv *env, Type *type) {
  return typchkTypeImplementsTrait(
      env, type, internTokenName(tokenFromCString("Display")));
}

static DisplayPlan *newDisplayPlan(DisplayPlanKind kind, int itemCount) {
  DisplayPlan *plan = (DisplayPlan *)astAllocRaw(sizeof(DisplayPlan));
  plan->kind = kind;
  plan->itemCount = itemCount;
  plan->items = itemCount == 0 ? NULL
                               : (DisplayPlan **)astAllocRaw(
                                     (size_t)itemCount * sizeof(DisplayPlan *));
  return plan;
}

// How a print function writes a value of this type, or NULL when it writes
// every part itself. Numbers, strings and bool are always left to it. A plan is
// only made when some item has a Display impl, so a list of numbers is printed
// as before.
static DisplayPlan *typchkDisplayPlan(TypeEnv *env, Type *type) {
  if (type == NULL)
    return NULL;

  switch (type->kind) {
  case TYPE_STRUCT:
  case TYPE_ENUM:
  case TYPE_GENERIC_PARAM:
    return typeImplementsDisplay(env, type)
               ? newDisplayPlan(DISPLAY_PLAN_DISPLAY, 0)
               : NULL;
  case TYPE_LIST:
  case TYPE_ARRAY: {
    Type *item = type->kind == TYPE_LIST ? type->as.list.elementType
                                         : type->as.array.elementType;
    DisplayPlan *itemPlan = typchkDisplayPlan(env, item);

    if (itemPlan == NULL)
      return NULL;

    DisplayPlan *plan = newDisplayPlan(
        type->kind == TYPE_LIST ? DISPLAY_PLAN_LIST : DISPLAY_PLAN_ARRAY, 1);
    plan->items[0] = itemPlan;
    return plan;
  }
  case TYPE_TUPLE: {
    DisplayPlan *plan =
        newDisplayPlan(DISPLAY_PLAN_TUPLE, type->as.tuple.count);
    bool any = false;

    for (int i = 0; i < plan->itemCount; i++) {
      DisplayPlan *itemPlan =
          typchkDisplayPlan(env, type->as.tuple.itemTypes[i]);
      any = any || itemPlan != NULL;
      plan->items[i] =
          itemPlan != NULL ? itemPlan : newDisplayPlan(DISPLAY_PLAN_AS_IS, 0);
    }

    return any ? plan : NULL;
  }
  default:
    return NULL;
  }
}

// The user-facing symbol for a binary operator token, used in error messages.
static const char *binaryOperatorSymbol(TokenType type) {
  switch (type) {
  case TOKEN_PLUS:
    return "+";
  case TOKEN_MINUS:
    return "-";
  case TOKEN_STAR:
    return "*";
  case TOKEN_SLASH:
    return "/";
  case TOKEN_MODULO:
    return "%";
  case TOKEN_EQUAL_EQUAL:
    return "==";
  case TOKEN_BANG_EQUAL:
    return "!=";
  case TOKEN_LESS:
    return "<";
  case TOKEN_GREATER:
    return ">";
  case TOKEN_LESS_EQUAL:
    return "<=";
  case TOKEN_GREATER_EQUAL:
    return ">=";
  default:
    return "?";
  }
}

// Whether `==` compares values of this type by their value alone
static bool typchkComparesByValue(const Type *type) {
  return typeIsNumber(type) || type->kind == TYPE_BOOL ||
         type->kind == TYPE_STRING || type->kind == TYPE_UNIT;
}

static bool typchkIsListOrArray(const Type *type) {
  return type->kind == TYPE_LIST || type->kind == TYPE_ARRAY;
}

// The innermost item type of a list or array that doesn't implement `trait`,
// or NULL when every item does
static Type *typchkListUnmetItem(TypeEnv *env, Type *list, InternedName trait) {
  if (list->kind == TYPE_TUPLE) {
    for (int i = 0; i < list->as.tuple.count; i++) {
      Type *item = list->as.tuple.itemTypes[i];

      if (item == NULL || !typeIsFullyKnown(item))
        continue;

      Type *unmet =
          item->kind == TYPE_TUPLE || typchkIsListOrArray(item)
              ? typchkListUnmetItem(env, item, trait)
              : (typchkTypeMeetsBound(env, item, trait) ? NULL : item);

      if (unmet != NULL)
        return unmet;
    }

    return NULL;
  }

  Type *item = list->kind == TYPE_LIST ? list->as.list.elementType
                                       : list->as.array.elementType;

  if (item == NULL || !typeIsFullyKnown(item))
    return NULL;

  if (typchkIsListOrArray(item) || item->kind == TYPE_TUPLE)
    return typchkListUnmetItem(env, item, trait);

  return typchkTypeMeetsBound(env, item, trait) ? NULL : item;
}

// Checks that a list or array can be used with the operator `op`, which calls
// a method of the trait. Reports the item that doesn't implement it, naming
// `compared`, which is `list` or a tuple that holds it.
static bool typchkRequireListTrait(TypeEnv *env, Token *op, Type *compared,
                                   Type *list, const char *traitName) {
  InternedName trait = internTokenName(tokenFromCString(traitName));
  Type *unmet = typchkListUnmetItem(env, list, trait);

  if (unmet == NULL)
    return true;

  typchkErrorAtTokenFmt(op, "Can't use '%.*s' on %s: %s doesn't implement %s.",
                        op->length, op->start, typeToStringUnbound(compared),
                        typeToStringUnbound(unmet), traitName);
  return false;
}

// How to compare two values of the tuple type `tuple`, an item of `compared`
// or `compared` itself. Every item has to implement Eq. Returns NULL after
// reporting one that doesn't.
static const TupleComparison *
typchkTupleComparison(TypeEnv *env, Token *op, Type *compared, Type *tuple) {
  TupleComparison *comparison =
      (TupleComparison *)astAllocRaw(sizeof(TupleComparison));
  comparison->count = tuple->as.tuple.count;
  comparison->items = (TupleItemComparison *)astAllocRaw(
      (size_t)comparison->count * sizeof(TupleItemComparison));

  InternedName eq = internTokenName(tokenFromCString("Eq"));

  for (int i = 0; i < comparison->count; i++) {
    Type *type = tuple->as.tuple.itemTypes[i];
    TupleItemComparison *item = &comparison->items[i];
    item->tuple = NULL;
    item->traitDispatch = NULL;

    if (type == NULL) {
      typchkErrorAtTokenFmt(
          op, "Can't use '%.*s' on %s: the type of an item isn't known.",
          op->length, op->start, typeToStringUnbound(compared));
      return NULL;
    }

    if (type->kind == TYPE_TUPLE) {
      item->tuple = typchkTupleComparison(env, op, compared, type);

      if (item->tuple == NULL)
        return NULL;
    } else if (typchkIsListOrArray(type)) {
      if (!typchkRequireListTrait(env, op, compared, type, "Eq"))
        return NULL;

      item->traitDispatch = operatorTraitFor(op->type, /*isUnary=*/false);
    } else if (typchkIsTraitOperand(type) &&
               typchkTypeImplementsTrait(env, type, eq)) {
      // An enum with no values and no `impl Eq` is equal only to the same
      // variant
      if (!typchkEnumComparesByIdentity(type))
        item->traitDispatch = operatorTraitFor(op->type, /*isUnary=*/false);
    } else if (!typchkComparesByValue(type)) {
      typchkErrorAtTokenFmt(
          op, "Can't use '%.*s' on %s: %s doesn't implement Eq.", op->length,
          op->start, typeToStringUnbound(compared), typeToStringUnbound(type));
      return NULL;
    }
  }

  return comparison;
}

// Checks the operands of a binary operator whose types are known. The shown
// types are the ones named in an error, which can differ from the checked
// types when an operand is never.
static Type *typchkCheckBinaryOperands(TypeEnv *env, AstNode *node,
                                       Type *leftType, Type *rightType,
                                       Type *shownLeft, Type *shownRight) {
  BinaryNode *b = &node->as.binary;

  if (!typchkPairNumberType(env, b->left, &leftType, rightType) ||
      !typchkPairNumberType(env, b->right, &rightType, leftType))
    return NULL;

  switch (b->op.type) {
  case TOKEN_PLUS:
    if (typeIsNumber(leftType) && typesEqual(leftType, rightType))
      return leftType;

    if (typesEqual(leftType, typeString()) &&
        typesEqual(rightType, typeString())) {
      b->isStringConcat = true;
      return typeString();
    }

    if (typchkIsTraitOperand(leftType) && typesEqual(leftType, rightType)) {
      b->traitDispatch = operatorTraitFor(b->op.type, /*isUnary=*/false);
      return typchkRequireOperatorTrait(env, leftType, b->traitDispatch, &b->op)
                 ? leftType
                 : NULL;
    }

    typchkErrorAtTokenFmt(
        &b->op,
        "'+' needs two numbers of the same type or two strings, got %s and %s.",
        typeToStringUnbound(shownLeft), typeToStringUnbound(shownRight));
    return NULL;

  case TOKEN_MINUS:
  case TOKEN_STAR:
  case TOKEN_SLASH:
  case TOKEN_MODULO:
    if (typeIsNumber(leftType) && typesEqual(leftType, rightType))
      return leftType;

    if (typchkIsTraitOperand(leftType) && typesEqual(leftType, rightType)) {
      b->traitDispatch = operatorTraitFor(b->op.type, /*isUnary=*/false);
      return typchkRequireOperatorTrait(env, leftType, b->traitDispatch, &b->op)
                 ? leftType
                 : NULL;
    }

    typchkErrorAtTokenFmt(
        &b->op, "'%s' needs two numbers of the same type, got %s and %s.",
        binaryOperatorSymbol(b->op.type), typeToStringUnbound(shownLeft),
        typeToStringUnbound(shownRight));
    return NULL;

  case TOKEN_EQUAL_EQUAL:
  case TOKEN_BANG_EQUAL:
    if (!typesEqual(leftType, rightType)) {
      typchkErrorAtTokenFmt(&b->op,
                            "Both sides of '%s' must be the same type, got %s "
                            "and %s.",
                            b->op.type == TOKEN_EQUAL_EQUAL ? "==" : "!=",
                            typeToStringUnbound(shownLeft),
                            typeToStringUnbound(shownRight));
      return NULL;
    }
    if (leftType->kind == TYPE_TUPLE) {
      b->tupleComparison =
          typchkTupleComparison(env, &b->op, leftType, leftType);
      return b->tupleComparison == NULL ? NULL : typeBool();
    }

    if (typchkIsListOrArray(leftType)) {
      if (!typchkRequireListTrait(env, &b->op, leftType, leftType, "Eq"))
        return NULL;

      b->traitDispatch = operatorTraitFor(b->op.type, /*isUnary=*/false);
      return typeBool();
    }

    // An enum with no values and no `impl Eq` is equal only to the same
    // variant
    if (typchkEnumComparesByIdentity(leftType))
      return typeBool();

    if (typeIsDeclared(leftType) &&
        !typeDeclaredImplementsTrait(leftType,
                                     internTokenName(tokenFromCString("Eq"))) &&
        !typchkEnumHasDefaultEq(leftType)) {
      typchkReportMissingEq(&b->op, leftType, shownLeft);
      return NULL;
    }

    if (typchkIsTraitOperand(leftType)) {
      b->traitDispatch = operatorTraitFor(b->op.type, /*isUnary=*/false);

      if (!typchkRequireOperatorTrait(env, leftType, b->traitDispatch, &b->op))
        return NULL;
    }

    return typeBool();

  case TOKEN_LESS:
  case TOKEN_GREATER:
  case TOKEN_LESS_EQUAL:
  case TOKEN_GREATER_EQUAL:
    if (typeIsNumber(leftType) && typesEqual(leftType, rightType))
      return typeBool();

    if (typchkIsTraitOperand(leftType) && typesEqual(leftType, rightType)) {
      b->traitDispatch = operatorTraitFor(b->op.type, /*isUnary=*/false);
      return typchkRequireOperatorTrait(env, leftType, b->traitDispatch, &b->op)
                 ? typeBool()
                 : NULL;
    }

    if ((typchkIsListOrArray(leftType) || leftType->kind == TYPE_TUPLE) &&
        typesEqual(leftType, rightType)) {
      if (!typchkRequireListTrait(env, &b->op, leftType, leftType, "Ord"))
        return NULL;

      b->traitDispatch = operatorTraitFor(b->op.type, /*isUnary=*/false);
      return typeBool();
    }

    typchkErrorAtTokenFmt(
        &b->op, "'%s' needs two numbers of the same type, got %s and %s.",
        binaryOperatorSymbol(b->op.type), typeToStringUnbound(shownLeft),
        typeToStringUnbound(shownRight));
    return NULL;

  default:
    typchkErrorAtToken(&b->op, "Internal: unhandled binary operator.");
    return NULL;
  }
}

// An operand that never finishes means the operator never runs. The other
// operand's type stands in for it, so that operand is still checked. The
// result of arithmetic is never, and a comparison is still a bool.
static Type *typchkInferBinary(TypeEnv *env, AstNode *node) {
  BinaryNode *b = &node->as.binary;
  Type *leftType = typchkInfer(env, b->left);
  Type *rightType = typchkInfer(env, b->right);

  if (leftType == NULL || rightType == NULL)
    return NULL;

  Type *shownLeft = leftType;
  Type *shownRight = rightType;
  bool isArithmetic = typchkIsArithmeticOperator(b->op.type);
  bool leftNever = leftType->kind == TYPE_NEVER;
  bool rightNever = rightType->kind == TYPE_NEVER;

  if (leftNever && rightNever)
    return isArithmetic ? typeNever() : typeBool();

  if (leftNever)
    leftType = rightType;
  else if (rightNever)
    rightType = leftType;

  Type *result = typchkCheckBinaryOperands(env, node, leftType, rightType,
                                           shownLeft, shownRight);

  if (result != NULL && isArithmetic && (leftNever || rightNever))
    return typeNever();

  return result;
}

static bool typchkEnumNumberFits(EnumNumber value, NumberKind kind) {
  if (value.isNegative)
    return value.magnitude <= 0 - (uint64_t)numberKindMin(kind);

  return value.magnitude <= numberKindMax(kind);
}

// A variant can be cast to a whole number type that holds every variant's
// number, whichever variant the value is
static Type *typchkCheckEnumCast(CastNode *c, Type *source, Type *target) {
  // typeToString reuses its buffer
  InternedName enumName = typeDeclaredName(source);
  int length = enumName.length;
  const char *chars = internedNameChars(enumName);

  if (!typeEnumData(source)->hasNumbers) {
    typchkErrorAtTokenFmt(
        &c->as, "Can't cast %.*s to %s, as '%.*s' has no numbers.", length,
        chars, typeToStringUnbound(target), length, chars);
    return NULL;
  }

  if (!typeIsNumber(target) ||
      numberKindInfo(target->as.number.kind)->isFloat) {
    typchkErrorAtTokenFmt(&c->as,
                          "Can't cast %.*s to %s. An enum can only be cast to "
                          "a whole number type.",
                          length, chars, typeToStringUnbound(target));
    return NULL;
  }

  NumberKind kind = target->as.number.kind;
  const EnumNumber *numbers = typeEnumData(source)->numbers;

  for (int i = 0; numbers != NULL && i < typeEnumData(source)->variantCount;
       i++) {
    if (typchkEnumNumberFits(numbers[i], kind))
      continue;

    InternedName variant = typeEnumData(source)->variants[i];
    typchkErrorAtTokenFmt(
        &c->as, "Can't cast %.*s to %s, as %.*s::%.*s is %s%llu.", length,
        chars, numberKindInfo(kind)->name, length, chars, variant.length,
        internedNameChars(variant), numbers[i].isNegative ? "-" : "",
        (unsigned long long)numbers[i].magnitude);
    return NULL;
  }

  c->target = kind;
  return target;
}

/**
 * `expr as Type` -- an explicit conversion between number types, e.g.
 * `value as u8`. Only f64 and u8 may appear on either side, so the legal
 * casts are f64->f64, f64->u8, u8->f64, and u8->u8. The u8->f64 widening is
 * always exact. The f64->u8 narrowing is checked at runtime: the value must
 * be an integer from 0 to 255, else the VM raises an error.
 */
static Type *typchkInferCast(TypeEnv *env, AstNode *node) {
  CastNode *c = &node->as.cast;

  Type *sourceType = typchkInfer(env, c->expr);
  if (sourceType == NULL)
    return NULL;

  Type *targetType = typchkResolveType(env, c->type);
  if (targetType == NULL)
    return NULL;

  if (typeIsEnum(sourceType))
    return typchkCheckEnumCast(c, sourceType, targetType);

  // A value that never finishes casts to any number type
  if ((!typeIsNumber(sourceType) && sourceType->kind != TYPE_NEVER) ||
      !typeIsNumber(targetType)) {
    typchkErrorAtTokenFmt(
        &c->as, "Can't cast %s to %s. Only numbers can be cast.",
        typeToStringUnbound(sourceType), typeToStringUnbound(targetType));
    return NULL;
  }

  // The compiler has no types, so it reads the target's number kind from
  // the node.
  c->target = targetType->as.number.kind;
  return targetType;
}

/**
 * Chooses how a value of this type becomes a string. Returns false when it
 * can't: only strings, numbers, bool, and types that implement Display can.
 */
static bool chooseStringConversion(TypeEnv *env, Type *type,
                                   StringConversion *conversion) {
  if (typesEqual(type, typeString()) || type->kind == TYPE_NEVER) {
    *conversion = STRING_CONVERSION_STRING;
  } else if (typeIsNumber(type)) {
    *conversion = STRING_CONVERSION_NUMBER;
  } else if (typesEqual(type, typeBool())) {
    *conversion = STRING_CONVERSION_BOOL;
  } else if (typchkTypeMeetsBound(
                 env, type, internTokenName(tokenFromCString("Display")))) {
    *conversion = STRING_CONVERSION_DISPLAY;
  } else {
    return false;
  }

  return true;
}

// Infer the type of an interpolated string. Also records how each placeholder
// becomes a string, because the compiler has no types to decide that itself.
static Type *typchkInferInterpString(TypeEnv *env, AstNode *node) {
  InterpStringNode *is = &node->as.interpString;

  for (int i = 0; i < is->count; i++) {
    InterpPart *part = &is->parts[i];

    // A NULL type means either an error was already reported, or the type
    // isn't known. Only the second needs its own error.
    bool hadErrorBefore = hadError;
    hadError = false;

    Type *type = typchkInfer(env, part->expr);

    bool partHadError = hadError;
    hadError = hadErrorBefore || partHadError;

    if (type == NULL) {
      // In a file that didn't parse, an unknown value comes from an error
      // reported elsewhere
      if (!partHadError && !typchkHasParseError) {
        typchkErrorAtNode(part->expr,
                          "Can't tell the type of this placeholder. Declare it "
                          "before this line, or give it a type, e.g. 'let n: "
                          "f64 = ...;'.");
      }
      continue;
    }

    if (!chooseStringConversion(env, type, &part->conversion)) {
      typchkErrorAtNodeFmt(part->expr,
                           "Can't interpolate %s. Only string, numbers, bool, "
                           "and types that implement Display can be "
                           "interpolated.",
                           typeToStringUnbound(type));
    }
  }

  return typeString();
}

// The declared type of a variable or function, which may still be generic
static Type *typchkLookupVariableType(TypeEnv *env, Token *name) {
  Type *type = typchkTypeEnvLookup(env, *name);

  if (type == NULL)
    type = typchkTypeEnvLookupFunction(env, *name);

  return type;
}

// True if the function type has generic parameters and isn't a native's
static bool typchkIsGenericNonNative(Type *type) {
  if (type->as.function.isNative)
    return false;

  for (int i = 0; i < typeGenericParamCount(type); i++) {
    Type *param = typeFindGenericParam(type, i);

    if (param != NULL)
      return true;
  }

  return false;
}

static bool typchkPrimitiveImplements(TypeEnv *env, const char *owner,
                                      InternedName trait);

// Whether `arg` fails to implement one of the bounds of `param`. The first
// bound it fails is written to `unmetTrait`. A type that isn't fully known yet
// can't be judged.
static bool typchkTypeMeetsBound(TypeEnv *env, Type *arg, InternedName bound);

// The arguments `type`'s impl of `trait` gave it, written to `args`. Returns
// false when the type doesn't implement the trait. A trait without type
// parameters has none, and `args` stays NULL. A generic parameter has the ones
// its bound gave.
static bool typchkTraitImplArgs(TypeEnv *env, Type *type, InternedName trait,
                                Type ***args);

// Words for the last unmet bound that has arguments, such as "Counter
// implements Source[i64], not Source[string]". Empty when the last unmet
// bound had none, or was only missing.
static char typchkUnmetDetail[512];

// The name of `trait` with its arguments, as in `Source[i64]`
static void typchkTraitWithArgsText(InternedName trait, Type **args, int count,
                                    char *out, size_t size) {
  size_t used = (size_t)snprintf(out, size, "%.*s", trait.length,
                                 internedNameChars(trait));

  for (int i = 0; i < count && used < size; i++) {
    used += (size_t)snprintf(out + used, size - used, "%s%s",
                             i == 0 ? "[" : ", ", typeToStringUnbound(args[i]));
  }

  if (count > 0 && used < size)
    snprintf(out + used, size - used, "]");
}

static int typchkTraitImplCount(TypeEnv *env, Type *type, InternedName trait);
static Type **typchkTraitImplArgsAt(TypeEnv *env, Type *type,
                                    InternedName trait, int index);
static bool typchkArgsAreConcrete(Type **args, int count);

// Whether the bound `index` of `param` has the arguments one of `arg`'s impls
// gave the trait. `bindings` fill the parameters the bound's arguments name.
// Arguments that aren't fully known yet can't be judged, so they count as met.
static bool typchkBoundArgsMet(TypeEnv *env, Type *param, int index, Type *arg,
                               Type **bindings, int bindingCount) {
  int count = typeGenericParamBoundArgCount(param, index);

  if (count == 0)
    return true;

  InternedName bound = param->as.genericParam.boundTraits[index];
  Type **wanted = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
  Type **declared = typeGenericParamBoundArgs(param, index);

  for (int i = 0; i < count; i++) {
    wanted[i] =
        bindings != NULL
            ? typeSubstituteGenericParams(declared[i], bindings, bindingCount)
            : declared[i];

    if (!typeIsFullyKnown(wanted[i]))
      return true;
  }

  int impls = typchkTraitImplCount(env, arg, bound);

  if (impls == 0)
    return true;

  char wantedText[96];
  typchkTraitWithArgsText(bound, wanted, count, wantedText, sizeof(wantedText));

  // Generic code can't tell which impl of a type with several to run
  if (impls > 1 && !typchkArgsAreConcrete(declared, count)) {
    snprintf(typchkUnmetDetail, sizeof(typchkUnmetDetail),
             "%.100s has several impls of %.*s, so a bound that leaves its "
             "arguments open can't pick one",
             typeToStringUnboundLengths(arg), bound.length,
             internedNameChars(bound));
    return false;
  }

  char haveText[200] = "";
  size_t used = 0;

  for (int impl = 0; impl < impls; impl++) {
    Type **given = typchkTraitImplArgsAt(env, arg, bound, impl);

    if (given == NULL)
      return true;

    bool same = true;

    for (int i = 0; i < count; i++)
      same = same && typesEqual(wanted[i], given[i]);

    if (same)
      return true;

    char givenText[96];
    typchkTraitWithArgsText(bound, given, count, givenText, sizeof(givenText));
    used += (size_t)snprintf(haveText + used, sizeof(haveText) - used, "%s%s",
                             impl == 0 ? "" : " and ", givenText);

    if (used >= sizeof(haveText))
      used = sizeof(haveText) - 1;
  }

  snprintf(typchkUnmetDetail, sizeof(typchkUnmetDetail),
           "%.100s implements %s, not %s", typeToStringUnboundLengths(arg),
           haveText, wantedText);
  return false;
}

static bool typchkFirstUnmetBound(TypeEnv *env, Type *param, Type *arg,
                                  Type **bindings, int bindingCount,
                                  InternedName *unmetTrait) {
  typchkUnmetDetail[0] = '\0';

  // A never argument meets every bound, because the call stops before the
  // bound is used
  if (param == NULL || param->as.genericParam.boundCount == 0 || arg == NULL ||
      arg->kind == TYPE_NEVER || !typeIsFullyKnown(arg))
    return false;

  for (int i = 0; i < param->as.genericParam.boundCount; i++) {
    InternedName bound = param->as.genericParam.boundTraits[i];

    if (!typchkTypeMeetsBound(env, arg, bound) ||
        !typchkBoundArgsMet(env, param, i, arg, bindings, bindingCount)) {
      *unmetTrait = bound;
      return true;
    }
  }

  return false;
}

// Whether `arg` has the methods of the trait `bound`. A primitive has the ones
// the standard library or the program implemented for it. A list or array has
// them when an impl exists and its item type meets that impl's bounds.
static bool typchkTypeMeetsBound(TypeEnv *env, Type *arg, InternedName bound) {
  if (typchkTypeImplementsTrait(env, arg, bound))
    return true;

  const char *owner = typchkPrimitiveOwner(arg);

  return owner != NULL && arg->kind != TYPE_LIST && arg->kind != TYPE_ARRAY &&
         arg->kind != TYPE_TUPLE &&
         typchkPrimitiveImplements(env, owner, bound);
}

// Writes the start of an unmet-bound message into `out`
static void typchkUnmetBoundText(Type *arg, InternedName bound, char *out,
                                 size_t size) {
  if (typchkUnmetDetail[0] != '\0') {
    snprintf(out, size, "%s", typchkUnmetDetail);
    return;
  }

  snprintf(out, size, "%s doesn't implement %.*s",
           typeToStringUnboundLengths(arg), bound.length,
           internedNameChars(bound));
}

// Checks the type arguments of the generic struct or alias `owner` against the
// bounds of its parameters. An argument that doesn't meet one is reported at
// `token`, or at `node` when `token` is NULL.
static bool typchkTypeArgsMeetBounds(TypeEnv *env, InternedName owner,
                                     Type **params, Type **args, int count,
                                     Token *token, AstNode *node) {
  if (params == NULL)
    return true;

  for (int i = 0; i < count; i++) {
    InternedName bound;

    if (!typchkFirstUnmetBound(env, params[i], args[i], NULL, 0, &bound))
      continue;

    char text[256];
    typchkUnmetBoundText(args[i], bound, text, sizeof(text));

    const char *format = "%s, required by %.*s.";

    if (token != NULL)
      typchkErrorAtTokenFmt(token, format, text, owner.length,
                            internedNameChars(owner));
    else
      typchkErrorAtNodeFmt(node, format, text, owner.length,
                           internedNameChars(owner));

    return false;
  }

  return true;
}

// The index of the first generic parameter of `genericType` that was filled
// with a type that doesn't implement one of the parameter's bounds, or -1.
// The trait that is missing is written to `unmetTrait`. A parameter that
// wasn't filled, or whose type isn't fully known yet, can't be judged.
static int typchkUnmetBoundIndex(TypeEnv *env, Type *genericType,
                                 Type **bindings, int count,
                                 InternedName *unmetTrait) {
  for (int i = 0; i < count; i++) {
    Type *param = typeFindGenericParam(genericType, i);

    if (typchkFirstUnmetBound(env, param, bindings[i], bindings, count,
                              unmetTrait))
      return i;
  }

  return -1;
}

static PrimitiveTraitImpl *typchkFindPrimitiveTraitImpl(TypeEnv *env,
                                                        const char *owner,
                                                        InternedName trait) {
  for (int i = 0; i < env->primitiveTraitImplCount; i++) {
    PrimitiveTraitImpl *impl = &env->primitiveTraitImpls[i];

    if (strcmp(impl->owner, owner) == 0 &&
        internedNamesEqual(impl->trait, trait))
      return impl;
  }

  return NULL;
}

// Whether a list, array or tuple has the methods of a trait. Its impl has to
// exist, and the item types have to meet the impl's bounds, as `[Cell]` doesn't
// for `impl[T: Display] Display for [T]` when Cell has no Display.
static bool typchkListFillsTrait(TypeEnv *env, Type *type, InternedName trait) {
  const char *owner = typchkPrimitiveOwner(type);

  if (owner == NULL)
    return false;

  PrimitiveTraitImpl *impl = typchkFindPrimitiveTraitImpl(env, owner, trait);

  if (impl == NULL)
    return false;

  int count =
      impl->receiver == NULL ? 0 : typeGenericParamCount(impl->receiver);

  if (count == 0)
    return true;

  Type **bindings = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
  memset(bindings, 0, (size_t)count * sizeof(Type *));
  typeBindGenericParams(impl->receiver, type, bindings, count);

  InternedName unmetTrait;
  return typchkUnmetBoundIndex(env, impl->receiver, bindings, count,
                               &unmetTrait) < 0;
}

static bool typchkTraitImplArgs(TypeEnv *env, Type *type, InternedName trait,
                                Type ***args) {
  *args = NULL;

  if (type == NULL)
    return false;

  if (type->kind == TYPE_GENERIC_PARAM) {
    for (int i = 0; i < type->as.genericParam.boundCount; i++) {
      if (internedNamesEqual(type->as.genericParam.boundTraits[i], trait)) {
        *args = typeGenericParamBoundArgs(type, i);
        return true;
      }
    }

    return typchkTypeImplementsTrait(env, type, trait);
  }

  if (typeIsDeclared(type)) {
    Type *traitType = typchkTypeEnvLookupTrait(env, internedNameToToken(trait));
    int argCount =
        traitType == NULL ? 0 : typeTraitGenericParamCount(traitType);

    *args = typeDeclaredTraitImplArgs(type, trait, argCount);
    return typeDeclaredImplementsTrait(type, trait);
  }

  const char *owner = typchkPrimitiveOwner(type);

  if (owner == NULL)
    return typchkTypeImplementsTrait(env, type, trait);

  PrimitiveTraitImpl *impl = typchkFindPrimitiveTraitImpl(env, owner, trait);

  if (impl == NULL)
    return false;

  int count =
      impl->receiver == NULL ? 0 : typeGenericParamCount(impl->receiver);
  int argCount = 0;

  if (impl->traitArgs == NULL)
    return true;

  // The impl's own parameters are filled from the type, so the arguments of
  // `impl[T] Source[T] for [T]` become the list's item type
  Type **bindings = NULL;

  if (count > 0) {
    bindings = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
    memset(bindings, 0, (size_t)count * sizeof(Type *));
    typeBindGenericParams(impl->receiver, type, bindings, count);
  }

  // The trait's parameter count is not kept on the impl, so it is read from
  // the trait itself
  Type *traitType = typchkTypeEnvLookupTrait(env, internedNameToToken(trait));
  argCount = traitType == NULL ? 0 : typeTraitGenericParamCount(traitType);

  Type **result = (Type **)typesAllocRaw((size_t)argCount * sizeof(Type *));

  for (int i = 0; i < argCount; i++) {
    result[i] =
        bindings == NULL
            ? impl->traitArgs[i]
            : typeSubstituteGenericParams(impl->traitArgs[i], bindings, count);
  }

  *args = result;
  return true;
}

// How many impls of `trait` the type has. Only a struct can have several.
static int typchkTraitImplCount(TypeEnv *env, Type *type, InternedName trait) {
  if (typeIsDeclared(type))
    return typeDeclaredTraitImplCount(type, trait);

  Type **args;
  return typchkTraitImplArgs(env, type, trait, &args) ? 1 : 0;
}

// The arguments of the type's impl number `index` of `trait`
static Type **typchkTraitImplArgsAt(TypeEnv *env, Type *type,
                                    InternedName trait, int index) {
  if (typeIsDeclared(type)) {
    Type *traitType = typchkTypeEnvLookupTrait(env, internedNameToToken(trait));
    int argCount =
        traitType == NULL ? 0 : typeTraitGenericParamCount(traitType);
    return typeDeclaredTraitImplArgsAt(type, trait, index, argCount);
  }

  Type **args = NULL;
  typchkTraitImplArgs(env, type, trait, &args);
  return args;
}

// Whether the arguments name no type parameter, so they are the same for every
// use of the impl
static bool typchkArgsAreConcrete(Type **args, int count) {
  for (int i = 0; i < count; i++) {
    if (typeGenericParamCount(args[i]) > 0 ||
        typeHasOpaqueGenericParam(args[i]))
      return false;
  }

  return true;
}

// The name an impl's methods have at run time. A trait with type parameters
// written for known types, as `Source[i64]`, is named with them, so a type can
// have several impls. Anything else is named by the trait alone.
static InternedName typchkImplKey(InternedName trait, Type **args, int count) {
  if (count == 0 || args == NULL || !typchkArgsAreConcrete(args, count))
    return trait;

  char text[256];
  typchkTraitWithArgsText(trait, args, count, text, sizeof(text));
  return internTokenName(tokenFromCString(text));
}

// The run-time name of a bound's methods, as for typchkImplKey
static InternedName typchkBoundKey(Type *param, InternedName trait) {
  for (int i = 0; i < param->as.genericParam.boundCount; i++) {
    int count = typeGenericParamBoundArgCount(param, i);

    if (count > 0 &&
        internedNamesEqual(param->as.genericParam.boundTraits[i], trait))
      return typchkImplKey(trait, typeGenericParamBoundArgs(param, i), count);
  }

  return trait;
}

static void typchkErrorUnmetBound(AstNode *node, Type *genericType,
                                  Type **bindings, int index,
                                  InternedName bound) {
  Type *param = typeFindGenericParam(genericType, index);
  InternedName name = param->as.genericParam.name;

  char text[256];
  typchkUnmetBoundText(bindings[index], bound, text, sizeof(text));

  typchkErrorAtNodeFmt(node, "%s, required by %.*s.", text, name.length,
                       internedNameChars(name));
}

// A generic function type with its parameters filled in from `expected`,
// which is a function type that may be partly unknown. A parameter filled
// with a type that doesn't implement its bound is reported at `node`, and the
// result is NULL.
static Type *typchkFillGenericFunctionValue(TypeEnv *env, AstNode *node,
                                            Type *genericType, Type *expected) {
  int count = typeGenericParamCount(genericType);
  Type **bindings = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
  memset(bindings, 0, (size_t)count * sizeof(Type *));

  if (genericType->as.function.paramCount == expected->as.function.paramCount) {
    for (int i = 0; i < genericType->as.function.paramCount; i++) {
      typeBindGenericParams(genericType->as.function.paramTypes[i],
                            expected->as.function.paramTypes[i], bindings,
                            count);
    }

    typeBindGenericParams(genericType->as.function.returnType,
                          expected->as.function.returnType, bindings, count);
  }

  InternedName unmetTrait;
  int unmet =
      typchkUnmetBoundIndex(env, genericType, bindings, count, &unmetTrait);

  if (unmet >= 0) {
    typchkErrorUnmetBound(node, genericType, bindings, unmet, unmetTrait);
    return NULL;
  }

  return typeSubstituteGenericParams(genericType, bindings, count);
}

// A generic function used as a value where a function type is expected, such
// as `let f: fun (i64) => i64 = id;`. The expected type fills in the
// function's generic parameters, and what is left must be accepted by it.
static bool typchkCheckGenericFunctionValue(TypeEnv *env, AstNode *node,
                                            Type *genericType, Type *expected,
                                            Reason reason) {
  Type *filled =
      typchkFillGenericFunctionValue(env, node, genericType, expected);

  if (filled == NULL)
    return false;

  if (typeAccepts(expected, typeEraseGenericParams(filled)))
    return true;

  typchkErrorMismatch(node, reason, expected, filled, "Expected %s, got %s.",
                      typchkMismatchName(expected), typchkMismatchName(filled));
  return false;
}

// Records that `span` names a local or a function, when its declaration was
// recorded. A local hides a function of the same name.
static void typchkRecordUse(TypeEnv *env, Span span, Token name) {
  if (env->_info == NULL)
    return;

  int def = typchkTypeEnvLookupDef(env, name);

  if (def < 0)
    def = typchkTypeEnvLookupFunctionDef(env, name);

  // A struct or an enum can be a value too, as in `@typeof(Point)`
  if (def < 0 && !typchkIsBound(env, name))
    def = typeDeclaredDef(typchkTypeEnvLookupDeclared(env, name));

  if (def >= 0)
    typeInfoAddUse(env->_info, span, def, env->_infoParent);
}

// Records a member of a value whose type is not known, which may refer to any
// declaration of that name
static void typchkRecordUnknownMember(TypeEnv *env, Span span, Token name) {
  if (env->_info != NULL)
    typeInfoAddMember(env->_info, span, internTokenName(name),
                      env->_infoParent);
}

// Records that `span` names the field `name` of the struct `type`, when the
// field's declaration was recorded
static void typchkRecordFieldUse(TypeEnv *env, Span span, Type *type,
                                 Token name) {
  if (env->_info == NULL)
    return;

  int def = typeStructFieldDef(type, name);

  if (def >= 0)
    typeInfoAddUse(env->_info, span, def, env->_infoParent);
}

// Records a method as a declaration inside the struct or enum it is written
// for, and returns its position, or -1 when nothing is recorded.
static int typchkAddMethodDef(TypeEnv *env, Type *owner,
                              const FunctionNode *method, Type *methodType) {
  InfoRef outer = typchkEnterDef(env, typeDeclaredDef(owner));
  int def = typchkAddDef(env, method->name, methodType, DEF_METHOD,
                         method->nameSpan, astFunctionSpan(method));
  env->_infoParent = outer;
  return def;
}

// Records that the method declared at `def` implements the method of the
// trait that has its name
static void typchkLinkTraitMethod(TypeEnv *env, int def, Type *traitType,
                                  const FunctionNode *method) {
  if (env->_info == NULL || def < 0)
    return;

  int traitDef = method->hasSelf
                     ? typeTraitInstanceMethodDef(traitType, method->name)
                     : typeTraitStaticMethodDef(traitType, method->name);

  env->_info->defs[def].implements = traitDef + 1;
}

static void typchkRecordUseOfDef(TypeEnv *env, Span span, int def) {
  if (env->_info != NULL && def >= 0)
    typeInfoAddUse(env->_info, span, def, env->_infoParent);
}

// The struct, enum or type alias name an impl is written for, as in
// `impl Point`
static void typchkRecordImplTargetUse(TypeEnv *env, const ImplNode *impl) {
  if (impl->targetKind != IMPL_TARGET_NAME)
    return;

  int def = typchkTypeNameDef(env, impl->targetName);
  Type *primitive = def < 0 ? typchkBuiltinTypeNamed(&impl->targetName) : NULL;

  if (primitive != NULL)
    typchkRecordBuiltinUse(env, impl->targetNameSpan, impl->targetName,
                           primitive);
  else
    typchkRecordUseOfDef(env, impl->targetNameSpan, def);
}

// Infer the type of an variable/identifier expression
static bool typchkIsBound(TypeEnv *env, Token name) {
  for (int i = env->scopeCount - 1; i >= 0; i--) {
    const TypeEnvScope *scope = &env->scopes[i];

    for (int j = scope->count - 1; j >= 0; j--) {
      if (internedNameEqualsToken(scope->bindings[j].name, name))
        return true;
    }
  }

  return typchkTypeEnvLookupFunction(env, name) != NULL;
}

// A global lambda's body can use a lambda global that hasn't been checked yet.
// Its type is only known if it was written, so anything else is an error.
static void typchkRequireGlobalType(TypeEnv *env, Token name) {
  Token full = declFullName(name);

  if (env->_lambdaGlobals == NULL ||
      !stringSetContains(env->_lambdaGlobals, full.start, full.length) ||
      typchkIsBound(env, name))
    return;

  typchkErrorAtTokenFmt(&name,
                        "Can't tell the type of '%.*s' here. Declare it before "
                        "this line, or give it a type.",
                        name.length, name.start);
}

static Type *typchkInferVariable(TypeEnv *env, AstNode *node) {
  if (node->as.variable.typeArgCount > 0) {
    typchkErrorAtTokenFmt(&node->as.variable.name,
                          "Type arguments after '::' only go on a trait in a "
                          "call, as in '%.*s::[...].method(value)'.",
                          node->as.variable.name.length,
                          node->as.variable.name.start);
    return NULL;
  }

  Type *type = typchkLookupVariableType(env, &node->as.variable.name);

  // A name has a declaration to go to even when its type is not known
  typchkRecordUse(env, node->as.variable.nameSpan, node->as.variable.name);

  if (type == NULL) {
    typchkRequireGlobalType(env, node->as.variable.name);
    return NULL;
  }

  // A generic native used as a value, such as `let pop = @list_pop;`, has no
  // single type to give it.
  if (typeGenericParamCount(type) > 0 && !typchkIsGenericNonNative(type))
    return NULL;

  return type;
}

// Infer the type of an assignment expression
static Type *typchkInferAssign(TypeEnv *env, AstNode *node) {
  AssignNode *a = &node->as.assign;
  Type *varType = typchkTypeEnvLookup(env, a->name);

  typchkRecordUse(env, a->nameSpan, a->name);

  if (varType == NULL)
    varType = typchkTypeEnvLookupFunction(env, a->name);

  if (varType == NULL) {
    typchkRequireGlobalType(env, a->name);
    typchkInfer(env, a->value);
    return NULL;
  }

  Reason reason = {
      .subject = SUBJECT_VARIABLE, .name = &a->name, .expected = varType};

  if (!typchkCheckInto(env, a->value, varType, NULL, reason))
    return NULL;

  return varType;
}

// Infer the type of a logic operator e.g. and, or
static Type *typchkInferLogical(TypeEnv *env, AstNode *node) {
  LogicalNode *l = &node->as.logical;

  // Both operands are conditions, so both are bool and so is the result.
  // The VM still short circuits, it just can't yield a non-bool operand.
  bool ok = typchkCheck(env, l->left, typeBool());

  if (!typchkCheck(env, l->right, typeBool()))
    ok = false;

  return ok ? typeBool() : NULL;
}

// Is this an instance of the standard library's Option? A program can't declare
// its own Option, so the name is enough.
static bool typchkIsOption(const Type *type) {
  if (type == NULL || type->kind != TYPE_ENUM || !typeIsDeclared(type) ||
      typeGenerics(type)->typeArgCount != 1)
    return false;

  InternedName name = typeDeclaredName(type);

  return strlen("Option") == (size_t)name.length &&
         memcmp(internedNameChars(name), "Option", name.length) == 0;
}

// The position of a variant in a declared enum, found by name.
static int typchkVariantPosition(const Type *enumType, const char *name) {
  const EnumData *data = typeEnumData(enumType);
  size_t length = strlen(name);

  for (int i = 0; i < data->variantCount; i++) {
    InternedName variant = data->variants[i];

    if ((size_t)variant.length == length &&
        memcmp(internedNameChars(variant), name, length) == 0)
      return i;
  }

  return -1;
}

// Infer the type of `??`. The left side is an Option[T], the fallback is a T
// and so is the result.
static Type *typchkInferOrElse(TypeEnv *env, AstNode *node) {
  LogicalNode *l = &node->as.logical; // reuses LogicalNode, like compiler.c
  Type *left = typchkInfer(env, l->left);

  if (left == NULL || !typchkIsOption(left)) {
    if (left != NULL)
      typchkErrorAtNodeFmt(node, "'?\?' needs an Option on its left, got %s.",
                           typchkMismatchName(left));

    typchkInfer(env, l->right); // reports the fallback's own errors
    return NULL;
  }

  Type *held = typeGenerics(left)->typeArgs[0];

  l->someVariant = typchkVariantPosition(left, "Some");
  return typchkCheck(env, l->right, held) ? held : NULL;
}

// Reads a constant number out of an expression: a number literal, possibly
// negated with '-' and possibly wrapped in parentheses. Anything else, such as
// a variable or arithmetic, isn't treated as constant.
static bool typchkConstantNumber(AstNode *node, double *value) {
  switch (node->kind) {
  case NODE_LITERAL:
    if (node->as.literal.kind != LITERAL_NUMBER)
      return false;

    *value = numberToDouble(node->as.literal.as.number.kind,
                            node->as.literal.as.number.as);
    return true;
  case NODE_GROUPING:
    return typchkConstantNumber(node->as.grouping.inner, value);
  case NODE_UNARY:
    if (node->as.unary.op.type != TOKEN_MINUS)
      return false;
    if (!typchkConstantNumber(node->as.unary.operand, value))
      return false;
    *value = -*value;
    return true;
  default:
    return false;
  }
}

// Some natives can never accept certain arguments. When the argument is a
// constant, report it now instead of when the call runs. Arguments that aren't
// constant are still checked at runtime by the native itself.
static void typchkCheckNativeConstantArgs(AstNode *node) {
  CallNode *c = &node->as.call;

  for (int i = 0; i < nativeArgConstraintCount; i++) {
    const NativeArgConstraint *constraint = &nativeArgConstraints[i];
    double value;

    if (constraint->paramIndex < c->argCount &&
        tokenTextEquals(&c->callee->as.variable.name, constraint->name) &&
        typchkConstantNumber(c->args[constraint->paramIndex], &value) &&
        !constraint->isValid(value)) {
      typchkErrorAtNodeFmt(
          c->args[constraint->paramIndex],
          "function %s expects argument %d to be %s but got %g.",
          constraint->name, constraint->paramIndex + 1, constraint->expectation,
          value);
    }
  }
}

// Is this @print, @println, @eprint, or @eprintln?
static bool isPrintNative(Token *name) {
  static const char *printNatives[] = {"@print", "@println", "@eprint",
                                       "@eprintln"};

  for (size_t i = 0; i < sizeof(printNatives) / sizeof(*printNatives); i++) {
    if ((int)strlen(printNatives[i]) == name->length &&
        memcmp(printNatives[i], name->start, (size_t)name->length) == 0)
      return true;
  }

  return false;
}

// Decides how a call of a print native writes its argument, which has the type
// `type`. Reports an enum that has no text.
static void typchkPlanPrint(TypeEnv *env, CallNode *call, Type *type) {
  if (type == NULL)
    return;

  // A list, array or tuple is written by the print function itself, with its
  // items' Display text where they have one
  if (!typchkIsListOrArray(type) && type->kind != TYPE_TUPLE &&
      typeImplementsDisplay(env, type)) {
    call->argUsesDisplay = true;
    return;
  }

  // The compiler writes the parts that have a Display impl
  call->argDisplayPlan = typchkDisplayPlan(env, type);

  if (call->argDisplayPlan == NULL && typeIsEnum(type))
    typchkErrorAtNodeFmt(call->args[0],
                         "Can't print %s. An enum needs to implement "
                         "Display to be printed.",
                         typeToStringUnbound(type));
}

// Whether a plain integer receiver could take its type from this argument.
// A lambda or array literal is never a number, and needs the parameter's type.
static bool typchkCanGiveReceiverType(AstNode *arg) {
  return !typchkHasPlainIntegerSource(arg) && arg->kind != NODE_ARRAY &&
         arg->kind != NODE_FUNCTION;
}

// Gives a plain integer receiver, as in `5.max(byte)`, the number type of an
// argument, when that type's method takes the argument as its own type.
// Returns false after reporting a receiver that can't be that type.
static bool typchkPairMethodReceiver(TypeEnv *env, GetNode *get, int index,
                                     Type *argType) {
  if (!typeIsNumber(argType))
    return true;

  const char *owner = typchkPrimitiveOwner(argType);
  PrimitiveMethod *method = typchkPrimitiveMethodLookup(env, owner, get->name);

  if (method == NULL)
    method = typchkPrimitiveTraitMethodLookup(env, owner, get->name, NULL);

  if (method == NULL || !method->hasSelf ||
      index >= method->type->as.function.paramCount ||
      !typesEqual(method->type->as.function.paramTypes[index], argType))
    return true;

  return typchkApplyExpectedNumberType(get->object, argType);
}

// The argument a plain integer receiver takes its type from: the first one the
// method declares as `Self` that isn't a plain integer itself. 0 if none.
static int typchkTraitReceiverPair(CallNode *c, Type *declared) {
  if (!typchkHasPlainIntegerSource(c->args[0]))
    return 0;

  for (int i = 1; i <= declared->as.function.paramCount && i < c->argCount;
       i++) {
    if (declared->as.function.paramTypes[i - 1]->kind == TYPE_SELF &&
        typchkCanGiveReceiverType(c->args[i]))
      return i;
  }

  return 0;
}

// Whether the type's impl of `trait` has the arguments written on a call, as
// `Source::[i64].next(value)` needs `Source[i64]`. Reports the arguments the
// type has otherwise.
static bool typchkImplHasArgs(TypeEnv *env, Type *type, Type *trait,
                              Type **given, GetNode *get) {
  InternedName name = trait->as.trait_.name;
  int count = typeTraitGenericParamCount(trait);
  Type **have = NULL;

  // A struct or an enum picks among its impls when the method is looked up
  if (typeIsDeclared(type))
    return true;

  if (!typchkTraitImplArgs(env, type, name, &have) || have == NULL)
    return true;

  bool same = true;

  for (int i = 0; i < count; i++)
    same = same && typesEqual(have[i], given[i]);

  if (same)
    return true;

  char haveText[96], givenText[96];
  typchkTraitWithArgsText(name, have, count, haveText, sizeof(haveText));
  typchkTraitWithArgsText(name, given, count, givenText, sizeof(givenText));
  typchkErrorAtTokenFmt(&get->name, "%.100s implements %s, not %s.",
                        typeToStringUnboundLengths(type), haveText, givenText);
  return false;
}

// `Trait.method(value, ...)` runs the trait's method on `value`, even when
// the value's type has a method of its own with that name. The first argument
// is the value, and the rest are checked against the method's parameters.
// Returns false when the call isn't one of these. Otherwise `result` is the
// call's type, or NULL after reporting an error.
static bool typchkInferTraitCall(TypeEnv *env, AstNode *node, Type *expected,
                                 Type **result) {
  CallNode *c = &node->as.call;
  GetNode *get = &c->callee->as.get;
  *result = NULL;

  if (get->object->kind != NODE_VARIABLE)
    return false;

  Token *name = &get->object->as.variable.name;
  int argNodeCount = get->object->as.variable.typeArgCount;

  bool shadowed = typchkTypeEnvLookup(env, *name) != NULL ||
                  typchkTypeEnvLookupFunction(env, *name) != NULL ||
                  bindingArrayLookup(env->_genericParams,
                                     env->_genericParamCount, *name) != NULL;
  Type *trait = shadowed ? NULL : typchkTypeEnvLookupTrait(env, *name);

  if (trait == NULL && argNodeCount > 0) {
    typchkErrorAtTokenFmt(name,
                          "'%.*s' isn't a trait, so it takes no type "
                          "arguments after '::'.",
                          name->length, name->start);
    return true;
  }

  if (trait == NULL)
    return false;

  c->isTraitCall = true;

  // Also when the call has a mistake, such as a missing value
  typchkRecordUseOfDef(env, get->object->as.variable.nameSpan,
                       typeTraitDef(trait));
  typchkRecordUseOfDef(env, get->nameSpan,
                       typeTraitInstanceMethodDef(trait, get->name));

  // The arguments written as `Source::[i64].next(value)`
  Type **given = NULL;
  int expectedArgs = typeTraitGenericParamCount(trait);
  bool argsOk = true;

  if (argNodeCount > 0 && argNodeCount != expectedArgs) {
    if (expectedArgs == 0) {
      typchkErrorAtTokenFmt(name,
                            "'%.*s' has no type parameters, so it takes no "
                            "arguments.",
                            name->length, name->start);
    } else {
      typchkErrorAtTokenFmt(
          name, "'%.*s' takes %d type argument(s), but this call gives %d.",
          name->length, name->start, expectedArgs, argNodeCount);
    }

    argsOk = false;
  } else if (argNodeCount > 0) {
    given = (Type **)typesAllocRaw((size_t)argNodeCount * sizeof(Type *));

    for (int i = 0; i < argNodeCount; i++) {
      given[i] = typchkResolveType(env, get->object->as.variable.typeArgs[i]);
      argsOk = argsOk && given[i] != NULL;
    }
  }

  bool receiverTyped = false;
  int pair = 0;

  if (typeTraitHasUnresolvedMembers(trait) || !argsOk) {
    // already reported once, at the trait's own declaration or just above
  } else if (typeTraitStaticMethodLookup(trait, get->name) != NULL) {
    typchkErrorAtTokenFmt(&get->name,
                          "'%.*s' is a static method of '%.*s'. Call it on a "
                          "type instead.",
                          get->name.length, get->name.start, name->length,
                          name->start);
  } else if (typeTraitInstanceMethodLookup(trait, get->name) == NULL) {
    typchkErrorAtTokenFmt(&get->name, "Trait '%.*s' has no method '%.*s'.",
                          name->length, name->start, get->name.length,
                          get->name.start);
  } else if (c->argCount == 0) {
    typchkErrorAtTokenFmt(&get->name,
                          "'%.*s.%.*s' needs the value to call it on, as in "
                          "'%.*s.%.*s(value)'.",
                          name->length, name->start, get->name.length,
                          get->name.start, name->length, name->start,
                          get->name.length, get->name.start);
  } else {
    Type *valueType = typchkInfer(env, c->args[0]);
    receiverTyped = true;

    Type *pairType = NULL;

    if (valueType != NULL)
      pair = typchkTraitReceiverPair(
          c, typeTraitInstanceMethodLookup(trait, get->name));

    if (pair > 0) {
      pairType = typchkInfer(env, c->args[pair]);

      if (pairType == NULL ||
          !typchkPairNumberType(env, c->args[0], &valueType, pairType))
        valueType = NULL;
    }

    env->_member = NO_REASON;
    Type *method = valueType == NULL ? NULL
                                     : typchkInferTraitMethod(env, get, *name,
                                                              valueType, given);

    if (method != NULL && given != NULL &&
        !typchkImplHasArgs(env, valueType, trait, given, get)) {
      method = NULL;
    }

    if (method != NULL) {
      env->_callExpected = expected;
      env->_checkedArg = pair > 0 ? c->args[pair] : NULL;
      env->_checkedArgType = pairType;
      *result = typchkCheckCallAgainstFunctionType(
          env, node, method, c->args + 1, c->argCount - 1);
      return true;
    }
  }

  // Check the arguments anyway, to report any errors they contain
  for (int i = receiverTyped ? 1 : 0; i < c->argCount; i++) {
    if (pair == 0 || i != pair)
      typchkInfer(env, c->args[i]);
  }

  return true;
}

// The type of `node`, or NULL, worked out without reporting or recording
// anything, for a node that is checked again afterwards
static Type *typchkPeek(TypeEnv *env, AstNode *node) {
  TypeInfo *info = env->_info;
  env->_info = NULL;
  typchkMuteDepth++;
  Type *type = typchkInfer(env, node);
  typchkMuteDepth--;
  env->_info = info;
  return type;
}

// Records the names in a value that an error kept from being checked. The
// error is already reported, so this adds no other.
static void typchkRecordSkipped(TypeEnv *env, AstNode *node) {
  if (env->_info == NULL || node->kind == NODE_LITERAL)
    return;

  typchkMuteDepth++;
  typchkInfer(env, node);
  typchkMuteDepth--;
}

// Checks a value that has no type to be checked against
static void typchkInferWithoutType(TypeEnv *env, AstNode *node) {
  typchkNoTypeDepth++;
  typchkInfer(env, node);
  typchkNoTypeDepth--;
}

// The length of the trait's name in an impl's key, as `Source` in `Source[i64]`
static int typchkTraitNameLength(InternedName key) {
  const char *chars = internedNameChars(key);
  const char *bracket = memchr(chars, '[', (size_t)key.length);

  return bracket != NULL ? (int)(bracket - chars) : key.length;
}

// Whether two impls' keys, such as `Source[i64]` and `Source[string]`, are for
// one trait
static bool typchkIsSameTrait(InternedName a, InternedName b) {
  int length = typchkTraitNameLength(a);

  return length == typchkTraitNameLength(b) &&
         memcmp(internedNameChars(a), internedNameChars(b), (size_t)length) ==
             0;
}

// The most impls of one trait that a call can pick from
enum { MAX_SEVERAL_IMPLS = 16 };

static const TypeMethods *typchkMethodsOf(Type *type);

// Whether one of the methods is called `name` and comes from a trait that the
// code being checked has no `use` line for
static bool typchkHasHiddenMethod(TypeEnv *env, const TypeMember *methods,
                                  int count, Token name) {
  for (int i = 0; i < count; i++) {
    if (internedNameEqualsToken(methods[i].name, name) &&
        !moduleHasTrait(env->_implModule, methods[i].traitDecl))
      return true;
  }

  return false;
}

// The methods `name` that a struct or an enum has from traits that the code
// being checked declares or has a `use` line for. Returns how many there are,
// and writes the first MAX_SEVERAL_IMPLS to `keys` and `methods`.
// `isNameShared` is set to whether a another trait has one too, static or not.
static int typchkTraitMethods(TypeEnv *env, Type *type, Token name,
                              bool hasSelf, InternedName *keys, Type **methods,
                              bool *isNameShared) {
  const TypeMethods *declared = typchkMethodsOf(type);
  const TypeMember *members =
      hasSelf ? declared->traitInstanceMethods : declared->traitStaticMethods;
  int count = hasSelf ? declared->traitInstanceMethodCount
                      : declared->traitStaticMethodCount;
  int found = 0;

  *isNameShared =
      typchkHasHiddenMethod(env, declared->traitInstanceMethods,
                            declared->traitInstanceMethodCount, name) ||
      typchkHasHiddenMethod(env, declared->traitStaticMethods,
                            declared->traitStaticMethodCount, name);

  for (int i = 0; i < count; i++) {
    if (!internedNameEqualsToken(members[i].name, name) ||
        !moduleHasTrait(env->_implModule, members[i].traitDecl))
      continue;

    if (found < MAX_SEVERAL_IMPLS) {
      keys[found] = members[i].trait;
      methods[found] =
          typeDeclaredTraitMethodOf(type, members[i].trait, name, hasSelf);
    }

    found++;
  }

  return found;
}

// Whether the method `name` comes from two impls or more, all of one trait.
// Writes the impls' keys and the method's type in each to `keys` and `methods`,
// which have room for MAX_SEVERAL_IMPLS, and how many there are to `count`.
static bool typchkHasSeveralImpls(TypeEnv *env, Type *type, Token name,
                                  InternedName *keys, Type **methods,
                                  int *count) {
  bool isNameShared;
  *count = typchkTraitMethods(env, type, name, /*hasSelf=*/true, keys, methods,
                              &isNameShared);

  if (*count < 2 || *count > MAX_SEVERAL_IMPLS)
    return false;

  // Two traits with a method of the same name are ambiguous
  for (int i = 1; i < *count; i++) {
    if (!typchkIsSameTrait(keys[0], keys[i]))
      return false;
  }

  return true;
}

// `value.method(args)` where the value's type has the method from several
// impls of one trait, such as `Source[i64]` and `Source[string]`. The impl is
// the one whose parameters take the arguments and whose result the call's
// expected type takes. Returns false when the call isn't one of these.
// Otherwise `result` is the call's type, or NULL after reporting an error.
static bool typchkInferSeveralImplsCall(TypeEnv *env, AstNode *node,
                                        Type *expected, Type **result) {
  CallNode *c = &node->as.call;
  GetNode *get = &c->callee->as.get;
  *result = NULL;

  if (!env->hasSeveralImpls || get->name.type == TOKEN_NUMBER)
    return false;

  Type *objectType = typchkPeek(env, get->object);

  if (!typeIsDeclared(objectType) || typchkMembersUnreliable(objectType) ||
      typeDeclaredInstanceMethodLookup(objectType, get->name) != NULL)
    return false;

  InternedName keys[MAX_SEVERAL_IMPLS];
  Type *methods[MAX_SEVERAL_IMPLS];
  int found;

  if (!typchkHasSeveralImpls(env, objectType, get->name, keys, methods, &found))
    return false;

  // The object is checked for real now, inside the callee
  int callee = typchkEnterExpr(env, c->callee);
  typchkInfer(env, get->object);
  typchkLeaveExpr(env, callee, NULL);

  bool keep[MAX_SEVERAL_IMPLS];
  int remaining = 0;

  for (int i = 0; i < found; i++) {
    keep[i] = methods[i]->kind == TYPE_FN &&
              methods[i]->as.function.paramCount == c->argCount;
    remaining += keep[i] ? 1 : 0;
  }

  // The arguments' own types, which only rule impls out when some remain
  if (remaining > 1) {
    Type **argTypes =
        (Type **)typesAllocRaw((size_t)(c->argCount + 1) * sizeof(Type *));

    for (int a = 0; a < c->argCount; a++)
      argTypes[a] = typchkPeek(env, c->args[a]);

    bool fits[MAX_SEVERAL_IMPLS];
    int fitting = 0;

    for (int i = 0; i < found; i++) {
      fits[i] = keep[i];

      for (int a = 0; fits[i] && a < c->argCount; a++) {
        fits[i] =
            argTypes[a] == NULL ||
            typeAccepts(methods[i]->as.function.paramTypes[a], argTypes[a]);
      }

      fitting += fits[i] ? 1 : 0;
    }

    if (fitting > 0) {
      memcpy(keep, fits, sizeof(keep));
      remaining = fitting;
    }
  }

  // The type the result is used as
  if (remaining > 1 && expected != NULL && typeIsFullyKnown(expected)) {
    bool fits[MAX_SEVERAL_IMPLS];
    int fitting = 0;

    for (int i = 0; i < found; i++) {
      fits[i] =
          keep[i] && typeAccepts(expected, methods[i]->as.function.returnType);
      fitting += fits[i] ? 1 : 0;
    }

    if (fitting > 0) {
      memcpy(keep, fits, sizeof(keep));
      remaining = fitting;
    }
  }

  int first = -1, second = -1;

  for (int i = 0; i < found; i++) {
    if (!keep[i])
      continue;

    if (first < 0)
      first = i;
    else if (second < 0)
      second = i;
  }

  if (first < 0) {
    typchkErrorAtTokenFmt(&get->name,
                          "None of the impls with '%.*s' on %s take %d "
                          "argument(s).",
                          get->name.length, get->name.start,
                          typeToStringUnbound(objectType), c->argCount);

    for (int a = 0; a < c->argCount; a++)
      typchkInfer(env, c->args[a]);

    return true;
  }

  if (second >= 0) {
    typchkErrorAmbiguousMethod(env, &get->name, keys[first], keys[second]);

    for (int a = 0; a < c->argCount; a++)
      typchkInfer(env, c->args[a]);

    return true;
  }

  typchkMarkViaTrait(get, keys[first]);

  callee = typchkEnterExpr(env, c->callee);
  typchkRecordUseOfDef(
      env, get->nameSpan,
      typeDeclaredTraitMethodDefOf(objectType, keys[first], get->name, true));
  typchkLeaveExpr(env, callee, methods[first]);

  env->_member = NO_REASON;
  env->_callExpected = expected;
  *result = typchkCheckCallAgainstFunctionType(env, node, methods[first],
                                               c->args, c->argCount);
  return true;
}

// Checks what comes before a member name that the source leaves out. A type
// name is only recorded, as it isn't a value
static Type *typchkInferBeforeNoName(TypeEnv *env, AstNode *object) {
  if (object->kind == NODE_VARIABLE) {
    Token name = object->as.variable.name;

    if (typchkTypeEnvLookup(env, name) == NULL &&
        typchkTypeEnvLookupFunction(env, name) == NULL) {
      typchkRecordUseOfDef(env, object->as.variable.nameSpan,
                           typchkTypeNameDef(env, name));
      return typeUnknown();
    }
  }

  typchkInfer(env, object);
  return typeUnknown();
}

static Type *typchkInferCallType(TypeEnv *env, AstNode *node) {
  CallNode *c = &node->as.call;
  Type *expected = env->_callExpected;
  env->_callExpected = NULL;
  env->_member = NO_REASON;

  bool noMethodName =
      c->callee->kind == NODE_GET && c->callee->as.get.name.length == 0;
  bool noVariantName =
      c->callee->kind == NODE_VARIANT && c->callee->as.variant.name.length == 0;

  if (noMethodName || noVariantName) {
    if (noMethodName)
      typchkInferBeforeNoName(env, c->callee->as.get.object);

    for (int i = 0; i < c->argCount; i++)
      typchkInfer(env, c->args[i]);

    return typeUnknown();
  }

  if (c->callee->kind == NODE_VARIANT)
    return typchkInferVariantCall(env, node, expected);

  if (c->callee->kind == NODE_GET) {
    Type *traitCallType;

    if (typchkInferTraitCall(env, node, expected, &traitCallType))
      return traitCallType;

    if (typchkInferSeveralImplsCall(env, node, expected, &traitCallType))
      return traitCallType;
  }

  if (c->callee->kind == NODE_VARIABLE) {
    Token *name = &c->callee->as.variable.name;
    Type *calleeType = typchkTypeEnvLookup(env, *name);

    if (calleeType == NULL)
      calleeType = typchkTypeEnvLookupFunction(env, *name);

    typchkRecordUse(env, c->callee->as.variable.nameSpan, *name);

    if (calleeType == NULL) {
      typchkRequireGlobalType(env, *name);

      // A variable whose type is not known
      if (typchkIsBound(env, *name))
        typchkRecordCallee(env, c->callee, NULL);

      // The arguments can still have type errors of their own
      for (int i = 0; i < c->argCount; i++)
        typchkInfer(env, c->args[i]);

      return NULL;
    }

    env->_callExpected = expected;
    env->_filledCallee = NULL;
    Type *returnType = typchkCheckCallAgainstFunctionType(env, node, calleeType,
                                                          c->args, c->argCount);
    Type *filled = env->_filledCallee;
    typchkRecordCallee(env, c->callee, filled != NULL ? filled : calleeType);

    if (returnType != NULL) {
      // Used to validate args passed native functions like `@sqrt`
      typchkCheckNativeConstantArgs(node);

      if (filled != NULL && isPrintNative(name))
        typchkPlanPrint(env, c, filled->as.function.paramTypes[0]);
    }

    return returnType;
  }

  // An argument typed early, to give a plain integer receiver its type
  AstNode *pairArg = NULL;
  Type *pairType = NULL;
  bool receiverOk = true;

  if (c->callee->kind == NODE_GET &&
      typchkHasPlainIntegerSource(c->callee->as.get.object)) {
    for (int i = 0; i < c->argCount && pairArg == NULL; i++) {
      if (!typchkCanGiveReceiverType(c->args[i]))
        continue;

      pairArg = c->args[i];
      pairType = typchkInfer(env, pairArg);
      receiverOk =
          pairType != NULL &&
          typchkPairMethodReceiver(env, &c->callee->as.get, i, pairType);
    }
  }

  Type *calleeType = NULL;

  if (receiverOk) {
    env->_member = NO_REASON;
    calleeType = typchkInfer(env, c->callee);

    // Only a callee such as `box.put` is a member. Reading one inside any
    // other callee says nothing about the arguments
    if (c->callee->kind != NODE_GET ||
        c->callee->as.get.name.type == TOKEN_NUMBER)
      env->_member = NO_REASON;
  }

  if (calleeType == NULL) {
    for (int i = 0; i < c->argCount; i++) {
      if (c->args[i] != pairArg)
        typchkInfer(env, c->args[i]);
    }

    return NULL;
  }

  env->_callExpected = expected;
  env->_checkedArg = pairArg;
  env->_checkedArgType = pairType;
  return typchkCheckCallAgainstFunctionType(env, node, calleeType, c->args,
                                            c->argCount);
}

static Type *typchkInferCall(TypeEnv *env, AstNode *node) {
  Type *type = typchkInferCallType(env, node);

  node->as.call.neverReturns = type != NULL && type->kind == TYPE_NEVER;

  return type;
}

// The bindings with every parameter that only `never` filled left open, so a
// later value can fill it with a real type. Returns `bindings` itself when
// none is `never`.
static Type **typchkOpenBindings(Type **bindings, int count) {
  bool anyNever = false;

  for (int i = 0; i < count; i++) {
    if (bindings[i] != NULL && bindings[i]->kind == TYPE_NEVER)
      anyNever = true;
  }

  if (!anyNever)
    return bindings;

  Type **open = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));

  for (int i = 0; i < count; i++) {
    bool isNever = bindings[i] != NULL && bindings[i]->kind == TYPE_NEVER;
    open[i] = isNever ? NULL : bindings[i];
  }

  return open;
}

// Checks one argument, or one field of a struct literal, against a type that
// may still hold generic parameters. A type with none left is checked like any
// other. Otherwise the value's type fills them, as `[i64]` fills T in `[T]`.
// The value is checked once. Sets `sawUnknown` when its type isn't known.
// Returns false after reporting an error.
static bool typchkUnifyValue(TypeEnv *env, AstNode *arg, Type *pattern,
                             Type **bindings, int genericCount,
                             bool *sawUnknown, Reason member) {
  Type **open = typchkOpenBindings(bindings, genericCount);
  Type *param = typeSubstituteGenericParams(pattern, open, genericCount);

  Type *declared = member.declared != NULL ? member.declared : pattern;
  Reason reason = typchkResolveReason(member, declared, param);

  if (typeGenericParamCount(param) == 0)
    return typchkCheckInto(env, arg, param, NULL, reason);

  // Each item of a tuple literal fills its own part of a tuple type
  if (arg->kind == NODE_TUPLE && param->kind == TYPE_TUPLE &&
      arg->as.tuple.count == param->as.tuple.count) {
    int entry = typchkEnterExpr(env, arg);
    bool ok = true;

    for (int i = 0; i < arg->as.tuple.count; i++) {
      Reason item = member;
      item.declared = member.declared != NULL &&
                              member.declared->kind == TYPE_TUPLE &&
                              i < member.declared->as.tuple.count
                          ? member.declared->as.tuple.itemTypes[i]
                          : NULL;

      if (!typchkUnifyValue(env, arg->as.tuple.items[i],
                            param->as.tuple.itemTypes[i], bindings,
                            genericCount, sawUnknown, item))
        ok = false;
    }

    typchkLeaveExpr(env, entry,
                    ok ? typeSubstituteGenericParams(
                             pattern,
                             typchkOpenBindings(bindings, genericCount),
                             genericCount)
                       : NULL);
    return ok;
  }

  Type *known = typeEraseGenericParams(param);
  Type *actual;

  if (arg->kind == NODE_ARRAY && arg->as.array.count == 0 &&
      param->kind == TYPE_LIST) {
    // A list is expected, so `[]` is a list. Its item type is not known
    // yet, and the generic parameter stays unfilled
    actual = typeList(NULL);
    typchkLeaveExpr(env, typchkEnterExpr(env, arg), actual);
  } else if (arg->kind == NODE_FUNCTION && arg->as.function.isLambda) {
    int entry = typchkEnterExpr(env, arg);
    actual = typchkCheckOrInferLambda(env, arg, known, reason);
    typchkLeaveExpr(env, entry, actual);
  } else {
    actual = typchkInfer(env, arg);

    if (actual == NULL && arg->kind == NODE_VARIABLE)
      actual = typchkLookupVariableType(env, &arg->as.variable.name);

    if (actual != NULL && actual->kind == TYPE_FN && known != NULL &&
        known->kind == TYPE_FN &&
        actual->as.function.paramCount == known->as.function.paramCount &&
        typchkIsGenericNonNative(actual)) {
      Type *filled = typchkFillGenericFunctionValue(env, arg, actual, known);

      if (filled == NULL)
        return false;

      actual = typeEraseGenericParams(filled);
    }
  }

  if (actual == NULL || actual->kind == TYPE_UNKNOWN) {
    *sawUnknown = true;
    return true;
  }

  // A literal given where a list is expected is a list, as with a
  // parameter that has no generic parameters in it.
  if (arg->kind == NODE_ARRAY && param->kind == TYPE_LIST &&
      actual->kind == TYPE_ARRAY) {
    arg->as.array.isFixedSize = false;
    actual = typeList(actual->as.array.elementType);
  }

  if (!typeAccepts(known, actual)) {
    typchkErrorMismatch(arg, reason, param, actual, "Expected %s, got %s.",
                        typchkMismatchName(param), typchkMismatchName(actual));
    return false;
  }

  typeBindGenericParams(param, actual, open, genericCount);

  if (open != bindings) {
    for (int i = 0; i < genericCount; i++) {
      if (open[i] != NULL)
        bindings[i] = open[i];
    }
  }

  // A parameter named twice in `param` was filled by its first use, so the
  // value has to match what filled it everywhere else
  Type *filledIn = typeEraseGenericParams(
      typeSubstituteGenericParams(param, bindings, genericCount));

  if (!typeAccepts(filledIn, actual)) {
    typchkErrorMismatch(arg, typchkReasonFor(member, declared, filledIn),
                        filledIn, actual, "Expected %s, got %s.",
                        typchkMismatchName(filledIn),
                        typchkMismatchName(actual));
    return false;
  }

  return true;
}

// The member reason for parameter `index` of a callee that is a member
static Reason typchkMemberParam(Reason member, int index) {
  if (member.declared == NULL || member.declared->kind != TYPE_FN ||
      index >= member.declared->as.function.paramCount)
    return NO_REASON;

  member.declared = member.declared->as.function.paramTypes[index];
  return member;
}

// The name of what a call calls, or NULL when it has none
static const Token *typchkCalleeName(const CallNode *c) {
  if (c->callee->kind == NODE_VARIABLE)
    return &c->callee->as.variable.name;

  if (c->callee->kind == NODE_VARIANT)
    return &c->callee->as.variant.name;

  if (c->callee->kind == NODE_GET &&
      c->callee->as.get.name.type != TOKEN_NUMBER)
    return &c->callee->as.get.name;

  return NULL;
}

// The reason for argument `index` of a call. A parameter whose declared type
// names no generic parameter says which argument it is. A parameter of a callee
// with no generic parameters and no member type can't name one, so it isn't
// searched.
static Reason typchkArgumentReason(const CallNode *c, Reason member,
                                   Type *calleeType, int index,
                                   bool calleeIsGeneric) {
  Reason reason = typchkMemberParam(member, index);
  Type *param = calleeType->as.function.paramTypes[index];
  Type *declared = reason.declared != NULL ? reason.declared : param;

  if (declared == NULL || ((calleeIsGeneric || reason.declared != NULL) &&
                           typeGenericParamCount(declared) > 0))
    return reason;

  // `Trait.method(value, ...)` writes the value as its first argument
  return (Reason){.subject = SUBJECT_ARGUMENT,
                  .name = typchkCalleeName(c),
                  .position = index + (c->isTraitCall ? 2 : 1),
                  .expected = param};
}

// The first of `args` whose parameter type mentions generic parameter
// `index`, to point an error at. The call itself when none does, as when only
// the type the call is expected to return filled it.
static AstNode *typchkArgumentOfParam(AstNode *call, AstNode **args,
                                      int argCount, Type *calleeType,
                                      int index) {
  for (int i = 0; i < argCount; i++) {
    if (typeFindGenericParam(calleeType->as.function.paramTypes[i], index) !=
        NULL)
      return args[i];
  }

  return call;
}

// Fills parameters that only a bound names. In `fun first[T, S: Source[T]]`,
// the type given for `S` has an impl of `Source[i64]`, which tells that `T` is
// `i64`.
static void typchkInferFromBounds(TypeEnv *env, Type *calleeType,
                                  Type **bindings, int count) {
  for (int i = 0; i < count; i++) {
    Type *param = typeFindGenericParam(calleeType, i);

    if (param == NULL || bindings[i] == NULL || !typeIsFullyKnown(bindings[i]))
      continue;

    for (int j = 0; j < param->as.genericParam.boundCount; j++) {
      int argCount = typeGenericParamBoundArgCount(param, j);
      InternedName bound = param->as.genericParam.boundTraits[j];

      // Several impls leave it open which one fills the arguments
      if (argCount == 0 || typchkTraitImplCount(env, bindings[i], bound) != 1)
        continue;

      Type **given = typchkTraitImplArgsAt(env, bindings[i], bound, 0);

      if (given == NULL)
        continue;

      Type **declared = typeGenericParamBoundArgs(param, j);

      for (int k = 0; k < argCount; k++)
        typeBindGenericParams(declared[k], given[k], bindings, count);
    }
  }
}

// Checks a call to a function with generic parameters, such as
// `fun ([T], T) => unit`. Goes through the arguments in order, each checked
// once. Generic parameters that are never filled are unknown for a native.
// Whether `node` is a variant written with no values, such as `Option::None`.
// Its type arguments can only come from somewhere else.
static bool typchkIsBareVariant(const AstNode *node) {
  return node->kind == NODE_VARIANT;
}

// Whether the value of `node` is a variant with no values: written as is, as
// the last value of a block, or as every branch of an if or match
static bool typchkEndsInBareVariant(const AstNode *node) {
  switch (node->kind) {
  case NODE_BLOCK:
    return node->as.block.value != NULL &&
           typchkEndsInBareVariant(node->as.block.value);

  case NODE_IF:
    return node->as.if_.elseBranch != NULL &&
           typchkEndsInBareVariant(node->as.if_.thenBranch) &&
           typchkEndsInBareVariant(node->as.if_.elseBranch);

  case NODE_MATCH:
    for (int i = 0; i < node->as.match_.armCount; i++) {
      if (!typchkEndsInBareVariant(node->as.match_.arms[i].body))
        return false;
    }
    return node->as.match_.armCount > 0;

  default:
    return typchkIsBareVariant(node);
  }
}

static Type *typchkCheckGenericCall(TypeEnv *env, AstNode *node,
                                    Type *calleeType, int genericCount,
                                    Type *expected, AstNode **args,
                                    int argCount, Reason member) {
  CallNode *c = &node->as.call;
  Type **bindings =
      (Type **)typesAllocRaw((size_t)genericCount * sizeof(Type *));
  memset(bindings, 0, (size_t)genericCount * sizeof(Type *));
  bool ok = true;
  bool sawUnknownArg = false;

  // A variant with no values needs its type arguments from another argument,
  // as in `pick(Option::None, Option::Some(3))`, so these are checked last.
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < argCount; i++) {
      if (typchkIsBareVariant(args[i]) != (pass == 1))
        continue;

      if (!typchkUnifyValue(
              env, args[i], calleeType->as.function.paramTypes[i], bindings,
              genericCount, &sawUnknownArg,
              typchkArgumentReason(c, member, calleeType, i, true)))
        ok = false;
    }
  }

  if (!ok)
    return NULL;

  // What the call is expected to return fills any parameter the arguments left
  // empty, such as the `T` of `fun new(): Self[T]`
  if (expected != NULL) {
    typeBindGenericParams(calleeType->as.function.returnType, expected,
                          bindings, genericCount);
  }

  typchkInferFromBounds(env, calleeType, bindings, genericCount);

  // The arguments have to fill every parameter, except a native's, which can
  // stay unknown. An opaque one is already a fixed type. An argument that
  // already failed to check explains a missing one, so it isn't reported again.
  bool mustFill = !calleeType->as.function.isNative && !sawUnknownArg;

  for (int i = 0; i < genericCount && mustFill; i++) {
    Type *param = typeFindGenericParam(calleeType, i);

    if (bindings[i] == NULL && param != NULL &&
        !param->as.genericParam.isOpaque) {
      typchkErrorAtTokenFmt(&c->paren,
                            "Can't tell what '%.*s' is from the arguments.",
                            param->as.genericParam.name.length,
                            internedNameChars(param->as.genericParam.name));
      return NULL;
    }
  }

  // Each type that filled a parameter has to implement the parameter's bound
  InternedName unmetTrait;
  int unmet = typchkUnmetBoundIndex(env, calleeType, bindings, genericCount,
                                    &unmetTrait);

  if (unmet >= 0) {
    typchkErrorUnmetBound(
        typchkArgumentOfParam(node, args, argCount, calleeType, unmet),
        calleeType, bindings, unmet, unmetTrait);
    return NULL;
  }

  env->_filledCallee = typeEraseGenericParams(
      typeSubstituteGenericParams(calleeType, bindings, genericCount));

  Type *result = typeEraseGenericParams(typeSubstituteGenericParams(
      calleeType->as.function.returnType, bindings, genericCount));

  // A result built from a parameter that only a never argument filled, such
  // as `Box[never]`, is never made, because the call stops first
  for (int i = 0; i < genericCount; i++) {
    if (bindings[i] != NULL && bindings[i]->kind == TYPE_NEVER &&
        typeContainsNever(result))
      return typeNever();
  }

  return result;
}

// Records the types in the arguments of a call that has too few or too many,
// and reports nothing about them. A lambda takes its parameters' types from the
// parameter it is written for, as far as the arguments before it fill them.
static void typchkRecordSkippedArgs(TypeEnv *env, Type *calleeType,
                                    AstNode **args, int argCount,
                                    const AstNode *checkedArg) {
  if (env->_info == NULL)
    return;

  int genericCount = typeGenericParamCount(calleeType);
  Type **bindings =
      (Type **)typesAllocRaw((size_t)(genericCount + 1) * sizeof(Type *));
  memset(bindings, 0, (size_t)(genericCount + 1) * sizeof(Type *));

  for (int i = 0; i < argCount; i++) {
    Type *param = i < calleeType->as.function.paramCount
                      ? calleeType->as.function.paramTypes[i]
                      : NULL;
    Type *actual = args[i] == checkedArg ? env->_checkedArgType : NULL;

    if (args[i] != checkedArg) {
      bool isLambda = args[i]->kind == NODE_FUNCTION && param != NULL &&
                      param->kind == TYPE_FN;

      typchkMuteDepth++;

      if (isLambda)
        typchkCheckInto(env, args[i],
                        typeEraseGenericParams(typeSubstituteGenericParams(
                            param, bindings, genericCount)),
                        &actual, NO_REASON);
      else
        actual = typchkInfer(env, args[i]);

      typchkMuteDepth--;
    }

    if (genericCount > 0 && param != NULL && actual != NULL)
      typeBindGenericParams(param, actual, bindings, genericCount);
  }
}

static Type *typchkCheckCallAgainstFunctionType(TypeEnv *env, AstNode *node,
                                                Type *calleeType,
                                                AstNode **args, int argCount) {
  CallNode *c = &node->as.call;
  Type *expected = env->_callExpected;
  env->_callExpected = NULL;
  AstNode *checkedArg = env->_checkedArg;
  env->_checkedArg = NULL;
  Reason member = env->_member;
  env->_member = NO_REASON;

  if (calleeType->kind != TYPE_FN) {
    typchkErrorAtTokenFmt(&c->paren, "%s isn't callable.",
                          typeToStringUnbound(calleeType));
    for (int i = 0; i < argCount; i++)
      if (args[i] != checkedArg)
        typchkRecordSkipped(env, args[i]);
    return NULL;
  }
  if (argCount != calleeType->as.function.paramCount) {
    // The count means nothing when the call, or the signature it is compared
    // with, did not parse
    Type *returns = calleeType->as.function.returnType;

    if (node->broken || (returns != NULL && returns->kind == TYPE_UNKNOWN)) {
      typchkRecordSkippedArgs(env, calleeType, args, argCount, checkedArg);
      return typeUnknown();
    }

    const Token *name = typchkCalleeName(c);
    int value = c->isTraitCall ? 1 : 0;
    int expectedCount = calleeType->as.function.paramCount + value;

    if (name != NULL)
      typchkErrorAtTokenFmt(&c->paren, "'%.*s' expects %d argument(s), got %d.",
                            name->length, name->start, expectedCount,
                            argCount + value);
    else
      typchkErrorAtTokenFmt(&c->paren, "Expected %d argument(s), got %d.",
                            expectedCount, argCount + value);

    typchkRecordSkippedArgs(env, calleeType, args, argCount, checkedArg);

    return NULL;
  }

  int genericCount = typeGenericParamCount(calleeType);

  if (genericCount > 0)
    return typchkCheckGenericCall(env, node, calleeType, genericCount, expected,
                                  args, argCount, member);

  bool ok = true;
  for (int i = 0; i < argCount; i++) {
    Type *param = calleeType->as.function.paramTypes[i];

    Reason argument = typchkArgumentReason(c, member, calleeType, i, false);
    Reason reason = typchkResolveReason(argument, argument.declared, param);

    if (args[i] != checkedArg) {
      ok = typchkCheckInto(env, args[i], param, NULL, reason) && ok;
    } else if (!typeAccepts(param, env->_checkedArgType)) {
      typchkErrorMismatch(args[i], reason, param, env->_checkedArgType,
                          "Expected %s, got %s.", typchkMismatchName(param),
                          typchkMismatchName(env->_checkedArgType));
      ok = false;
    }
  }
  if (!ok)
    return NULL;

  return calleeType->as.function.returnType;
}

// The primitive type a name refers to, or NULL if it isn't one
Type *typchkBuiltinTypeNamed(const Token *name) {
  if (tokenTextEquals(name, "unit"))
    return typeUnit();
  if (tokenTextEquals(name, "bool"))
    return typeBool();
  if (tokenTextEquals(name, "string"))
    return typeString();

  NumberKind kind;
  if (numberKindFromName(name->start, name->length, &kind))
    return typeNumber(kind);

  return NULL;
}

// The name primitive methods are grouped under, or NULL if the type can't have
// methods. The name is the type's own spelling, such as "string" or "u8", and
// lives for the whole program
static const char *typchkPrimitiveOwner(const Type *type) {
  switch (type->kind) {
  case TYPE_STRING:
    return "string";
  case TYPE_BOOL:
    return "bool";
  case TYPE_UNIT:
    return "unit";
  case TYPE_LIST:
    return "list";
  case TYPE_ARRAY:
    return "array";
  case TYPE_TUPLE:
    return tupleOwnerName(type->as.tuple.count);
  case TYPE_NUMBER:
    return numberKindInfo(type->as.number.kind)->name;
  default:
    return NULL;
  }
}

// The method an `impl string { ... }` block declared, not one from a trait
static PrimitiveMethod *
typchkPrimitiveMethodLookup(TypeEnv *env, const char *owner, Token name) {
  InternedName interned = internTokenName(name);

  for (int i = 0; i < env->primitiveMethodCount; i++) {
    PrimitiveMethod *method = &env->primitiveMethods[i];

    if (!method->isTrait && strcmp(method->owner, owner) == 0 &&
        internedNamesEqual(method->name, interned))
      return method;
  }

  return NULL;
}

// The method a trait gave the type. With a `trait`, only that trait's method
// counts. At most one trait can provide a given name to one type.
static PrimitiveMethod *
typchkPrimitiveTraitMethodLookup(TypeEnv *env, const char *owner, Token name,
                                 const InternedName *trait) {
  InternedName interned = internTokenName(name);

  for (int i = 0; i < env->primitiveMethodCount; i++) {
    PrimitiveMethod *method = &env->primitiveMethods[i];

    if (method->isTrait && strcmp(method->owner, owner) == 0 &&
        internedNamesEqual(method->name, interned) &&
        (trait == NULL ? moduleHasTrait(env->_implModule, method->traitDecl)
                       : internedNamesEqual(method->trait, *trait)))
      return method;
  }

  return NULL;
}

// An instance method of the same name that another trait gave the same owner,
// or NULL
static PrimitiveMethod *
typchkPrimitiveOtherTraitMethod(TypeEnv *env, const PrimitiveMethod *found) {
  for (int i = 0; i < env->primitiveMethodCount; i++) {
    PrimitiveMethod *method = &env->primitiveMethods[i];

    if (method->isTrait && strcmp(method->owner, found->owner) == 0 &&
        internedNamesEqual(method->name, found->name) &&
        !internedNamesEqual(method->trait, found->trait) &&
        moduleHasTrait(env->_implModule, method->traitDecl))
      return method;
  }

  return NULL;
}

static PrimitiveMethod *typchkPrimitiveMethodAppend(TypeEnv *env) {
  if (env->primitiveMethodCount == env->primitiveMethodCapacity) {
    env->primitiveMethodCapacity =
        env->primitiveMethodCapacity < 8 ? 8 : env->primitiveMethodCapacity * 2;
    env->primitiveMethods = (PrimitiveMethod *)realloc(
        env->primitiveMethods,
        sizeof(PrimitiveMethod) * (size_t)env->primitiveMethodCapacity);
    if (env->primitiveMethods == NULL) {
      fprintf(stderr, "realloc failed in typchkPrimitiveMethodAppend\n");
      exit(1);
    }
  }

  return &env->primitiveMethods[env->primitiveMethodCount++];
}

// The type a list, array or tuple impl is for, as it is written: `[T]`,
// `[T; N]` or `(A, B)`. Allocated like a type. NULL for any other impl.
static const char *typchkImplTargetText(const ImplNode *impl) {
  StrBuf text;
  sb_init(&text);

  switch (impl->targetKind) {
  case IMPL_TARGET_LIST:
    sb_appendf(&text, "[%.*s]", impl->itemName.length, impl->itemName.start);
    break;
  case IMPL_TARGET_ARRAY:
    sb_appendf(&text, "[%.*s; %.*s]", impl->itemName.length,
               impl->itemName.start, impl->lengthName.length,
               impl->lengthName.start);
    break;
  case IMPL_TARGET_TUPLE:
    sb_append(&text, "(");

    for (int i = 0; i < impl->tupleItemCount; i++)
      sb_appendf(&text, "%s%.*s", i == 0 ? "" : ", ",
                 impl->tupleItems[i].length, impl->tupleItems[i].start);

    sb_append(&text, impl->tupleItemCount == 1 ? ",)" : ")");
    break;
  default:
    sb_free(&text);
    return NULL;
  }

  char *copy = (char *)typesAllocRaw(strlen(text.data) + 1);

  strcpy(copy, text.data);
  sb_free(&text);
  return copy;
}

// Records a method of an impl for a built-in type as a declaration, and
// returns its position, or -1 when nothing is recorded. A type with a name,
// such as `string`, owns the method. A list, array or tuple does not, so the
// method keeps the type the impl is written for.
static int typchkAddPrimitiveMethodDef(TypeEnv *env, const ImplNode *impl,
                                       Type *primitive,
                                       const FunctionNode *method,
                                       Type *methodType) {
  if (env->_info == NULL)
    return -1;

  int owner = impl->targetKind == IMPL_TARGET_NAME
                  ? typeInfoBuiltinDef(env->_info, primitive,
                                       internTokenName(impl->targetName))
                  : -1;
  InfoRef outer = typchkEnterDef(env, owner);
  int def = typchkAddDef(env, method->name, methodType, DEF_METHOD,
                         method->nameSpan, astFunctionSpan(method));

  env->_infoParent = outer;
  env->_info->defs[def].owner = typchkImplTargetText(impl);
  return def;
}

static void typchkPrimitiveMethodAdd(TypeEnv *env, const char *owner,
                                     Token name, Type *type, bool isPublic,
                                     int def) {
  *typchkPrimitiveMethodAppend(env) =
      (PrimitiveMethod){owner,
                        internTokenName(name),
                        type,
                        isPublic,
                        true,
                        false,
                        {0},
                        NULL,
                        env->_currentImplReceiver,
                        env->_implGenericCount,
                        def};
}

static void typchkPrimitiveTraitMethodAdd(TypeEnv *env, const char *owner,
                                          Token name, Type *type, bool hasSelf,
                                          InternedName trait,
                                          const Decl *traitDecl, int def) {
  *typchkPrimitiveMethodAppend(env) =
      (PrimitiveMethod){owner,
                        internTokenName(name),
                        type,
                        true,
                        hasSelf,
                        true,
                        trait,
                        traitDecl,
                        env->_currentImplReceiver,
                        env->_implGenericCount,
                        def};
}

static bool typchkPrimitiveImplements(TypeEnv *env, const char *owner,
                                      InternedName trait) {
  return typchkFindPrimitiveTraitImpl(env, owner, trait) != NULL;
}

static void typchkPrimitiveImplementsAdd(TypeEnv *env, const char *owner,
                                         InternedName trait, Type **traitArgs) {
  if (env->primitiveTraitImplCount == env->primitiveTraitImplCapacity) {
    env->primitiveTraitImplCapacity = env->primitiveTraitImplCapacity < 8
                                          ? 8
                                          : env->primitiveTraitImplCapacity * 2;
    env->primitiveTraitImpls = (PrimitiveTraitImpl *)realloc(
        env->primitiveTraitImpls,
        sizeof(PrimitiveTraitImpl) * (size_t)env->primitiveTraitImplCapacity);
    if (env->primitiveTraitImpls == NULL) {
      fprintf(stderr, "realloc failed in typchkPrimitiveImplementsAdd\n");
      exit(1);
    }
  }

  env->primitiveTraitImpls[env->primitiveTraitImplCount++] =
      (PrimitiveTraitImpl){owner, trait, env->_currentImplReceiver, traitArgs};
}

// The type of `method` called on a value of type `receiver`. For a list or
// array impl, the impl's parameters take what the receiver has, so `first` of
// `impl [T]` called on `[i64]` gives `i64`.
static Type *typchkPrimitiveMethodType(const PrimitiveMethod *method,
                                       Type *receiver) {
  if (method->receiver == NULL)
    return method->type;

  int count = typeGenericParamCount(method->receiver);

  if (count == 0)
    return method->type;

  Type **bindings = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
  memset(bindings, 0, (size_t)count * sizeof(Type *));
  typeBindGenericParams(method->receiver, receiver, bindings, count);
  return typeSubstituteGenericParams(method->type, bindings, count);
}

// Marks a call of a trait's method on a primitive for the compiler. The
// compiler outlives the checker's name storage, so it gets a copy of the trait
// name.
static void typchkMarkPrimitiveTraitCall(GetNode *get, const char *owner,
                                         const PrimitiveMethod *method) {
  int length = method->trait.length;
  char *trait = (char *)astAllocRaw((size_t)length + 1);
  memcpy(trait, internedNameChars(method->trait), (size_t)length);
  trait[length] = '\0';

  get->primitiveOwner = owner;
  get->primitiveTrait = trait;
  get->primitiveIsStatic = !method->hasSelf;
}

// `f64.default()`, `Self.default()` inside an impl for a primitive, or the
// same through a type alias. Returns the method's type, or NULL after an
// error.
static Type *typchkInferPrimitiveStaticGet(TypeEnv *env, GetNode *get,
                                           Type *primitive) {
  const char *owner = typchkPrimitiveOwner(primitive);
  assert(owner != NULL);

  Member member =
      typchkFindStaticMember(env, primitive, get->name, /*insideImplOf=*/NULL);

  if (member.status == MEMBER_IS_INSTANCE) {
    typchkErrorAtTokenFmt(&get->name,
                          "'%.*s' is an instance method. Call it on a "
                          "value of '%s'.",
                          get->name.length, get->name.start, owner);
    return NULL;
  }

  if (member.status != MEMBER_FOUND &&
      typchkErrorTraitNeedsUse(env, primitive, &get->name, /*hasSelf=*/false))
    return NULL;

  if (member.status != MEMBER_FOUND) {
    typchkErrorAtTokenFmt(&get->name, "%s has no static method '%.*s'.", owner,
                          get->name.length, get->name.start);
    return NULL;
  }

  typchkMarkPrimitiveTraitCall(get, owner, member.primitive);
  typchkRecordUseOfDef(env, get->nameSpan, member.def);
  return member.type;
}

// `Source[i64]` as a call is written `Source::[i64]`
static const char *typchkTraitCallText(InternedName key) {
  const char *chars = internedNameChars(key);
  const char *bracket = memchr(chars, '[', (size_t)key.length);

  if (bracket == NULL)
    return typchkFormat("%.*s", key.length, chars);

  return typchkFormat("%.*s::%.*s", (int)(bracket - chars), chars,
                      key.length - (int)(bracket - chars), bracket);
}

static void typchkErrorAmbiguousMethod(TypeEnv *env, Token *method,
                                       InternedName first,
                                       InternedName second) {
  const char *call = typchkTraitCallText(first);
  StrBuf written;
  sb_init(&written);

  if (env->_implModule != NULL)
    moduleWriteTypes(env->_implModule, call, &written);
  else
    sb_append(&written, call);

  typchkErrorAtTokenFmt(
      method,
      "Method '%.*s' is in both %.*s and %.*s. Call it as '%s.%.*s(value)'.",
      method->length, method->start, first.length, internedNameChars(first),
      second.length, internedNameChars(second), written.data, method->length,
      method->start);
  sb_free(&written);
}

// Makes the compiler run `trait`'s version of the method the get names. The
// compiler outlives the checker's name storage, so it gets a copy.
static void typchkMarkViaTrait(GetNode *get, InternedName trait) {
  char *name = (char *)astAllocRaw((size_t)trait.length + 1);
  memcpy(name, internedNameChars(trait), (size_t)trait.length);
  name[trait.length] = '\0';

  get->viaTrait = name;
}

// Records that a callee is a member of a generic struct, declared as `declared`
static void typchkRememberStructMember(TypeEnv *env, Type *objectType,
                                       Type *declared) {
  if (typeIsDeclared(objectType) && typeGenerics(objectType)->typeArgCount > 0)
    env->_member =
        (Reason){.declared = declared,
                 .owner = objectType,
                 .ownerParamCount = typeGenerics(objectType)->typeArgCount};
}

// Whether `receiver` meets the bounds of the list or array impl that `method`
// is from, as `[Cell]` does not for `impl[T: Display] [T]`. A receiver that
// doesn't is reported at `name`, unless that is NULL.
static bool typchkReceiverMeetsBounds(TypeEnv *env,
                                      const PrimitiveMethod *method,
                                      Type *receiver, Token *name) {
  int count =
      method->receiver == NULL ? 0 : typeGenericParamCount(method->receiver);

  if (count == 0)
    return true;

  Type **bindings = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
  memset(bindings, 0, (size_t)count * sizeof(Type *));
  typeBindGenericParams(method->receiver, receiver, bindings, count);

  InternedName unmetTrait;
  int unmet = typchkUnmetBoundIndex(env, method->receiver, bindings, count,
                                    &unmetTrait);

  if (unmet < 0)
    return true;

  if (name == NULL)
    return false;

  InternedName param =
      typeFindGenericParam(method->receiver, unmet)->as.genericParam.name;
  char text[256];
  typchkUnmetBoundText(bindings[unmet], unmetTrait, text, sizeof(text));

  typchkErrorAtTokenFmt(name, "Can't call '%.*s' on %s: %s, required by %.*s.",
                        name->length, name->start,
                        typeToStringUnboundLengths(receiver), text,
                        param.length, internedNameChars(param));
  return false;
}

// Records what the list or array `receiver` filled in for `method`
static void typchkRememberPrimitiveMember(TypeEnv *env,
                                          const PrimitiveMethod *method,
                                          Type *receiver) {
  if (method->receiver != NULL)
    env->_member = (Reason){.declared = method->type,
                            .owner = receiver,
                            .ownerParamCount = method->implParamCount};
}

// The type of `method` called on `receiver`, recording what a list or array
// filled in. Returns NULL after reporting a receiver that doesn't meet the
// impl's bounds.
static Type *typchkUsePrimitiveMethod(TypeEnv *env,
                                      const PrimitiveMethod *method,
                                      Type *receiver, Token *name) {
  if (!typchkReceiverMeetsBounds(env, method, receiver, name))
    return NULL;

  typchkRememberPrimitiveMember(env, method, receiver);
  return typchkPrimitiveMethodType(method, receiver);
}

// The method of `Trait.method(value)`, for the value's type `objectType`.
// Marks the callee `get` so the compiler runs the trait's version. Returns the
// method's type, or NULL after reporting an error.
static Type *typchkInferTraitMethod(TypeEnv *env, GetNode *get,
                                    Token traitToken, Type *objectType,
                                    Type **given) {
  Type *trait = typchkTypeEnvLookupTrait(env, traitToken);
  InternedName traitName = trait->as.trait_.name;
  Type *declared = typeTraitInstanceMethodLookup(trait, get->name);

  typchkRecordUseOfDef(env, get->object->as.variable.nameSpan,
                       typeTraitDef(trait));
  typchkRecordUseOfDef(env, get->nameSpan,
                       typeTraitInstanceMethodDef(trait, get->name));

  if (objectType->kind == TYPE_GENERIC_PARAM) {
    bool hasBound = false;

    for (int i = 0; i < objectType->as.genericParam.boundCount; i++) {
      hasBound =
          hasBound ||
          typchkTraitChainHas(env, objectType->as.genericParam.boundTraits[i],
                              traitName);
    }

    if (!hasBound) {
      typchkErrorAtTokenFmt(&traitToken, "%s doesn't have the bound '%.*s'.",
                            typeToStringUnbound(objectType), traitToken.length,
                            traitToken.start);
      return NULL;
    }

    typchkMarkViaTrait(get, typchkBoundKey(objectType, traitName));

    for (int i = 0; i < objectType->as.genericParam.boundCount; i++) {
      int argCount = typeGenericParamBoundArgCount(objectType, i);

      if (argCount > 0 &&
          internedNamesEqual(objectType->as.genericParam.boundTraits[i],
                             traitName)) {
        declared = typeSubstituteGenericParams(
            declared, typeGenericParamBoundArgs(objectType, i), argCount);
      }
    }

    return typeSubstituteSelf(declared, objectType);
  }

  const char *owner = typchkPrimitiveOwner(objectType);

  if (owner != NULL) {
    PrimitiveMethod *method =
        typchkPrimitiveTraitMethodLookup(env, owner, get->name, &traitName);

    if (method == NULL) {
      typchkErrorAtTokenFmt(&traitToken, "%s doesn't implement %.*s.",
                            typeToStringUnbound(objectType), traitToken.length,
                            traitToken.start);
      return NULL;
    }

    typchkMarkPrimitiveTraitCall(get, owner, method);
    return typchkUsePrimitiveMethod(env, method, objectType, &get->name);
  }

  if (typeIsDeclared(objectType) &&
      typchkTypeImplementsTrait(env, objectType, traitName) &&
      typeDeclaredImplementsTrait(objectType, traitName)) {
    int paramCount = typeTraitGenericParamCount(trait);
    int impls = typeDeclaredTraitImplCount(objectType, traitName);
    Type **have = NULL;
    int pick = 0;

    if (impls > 1 || (given != NULL && impls == 1)) {
      pick = -1;

      for (int i = 0; i < impls; i++) {
        Type **other =
            typeDeclaredTraitImplArgsAt(objectType, traitName, i, paramCount);
        bool same = given != NULL && other != NULL;

        for (int k = 0; same && k < paramCount; k++)
          same = typesEqual(other[k], given[k]);

        if (same)
          pick = i;
      }

      if (pick < 0) {
        char listed[200] = "";
        size_t used = 0;

        for (int i = 0; i < impls && used < sizeof(listed); i++) {
          char one[96];
          typchkTraitWithArgsText(
              traitName,
              typeDeclaredTraitImplArgsAt(objectType, traitName, i, paramCount),
              paramCount, one, sizeof(one));
          used += (size_t)snprintf(listed + used, sizeof(listed) - used, "%s%s",
                                   i == 0 ? "" : " and ", one);
        }

        if (given != NULL) {
          char wanted[96];
          typchkTraitWithArgsText(traitName, given, paramCount, wanted,
                                  sizeof(wanted));
          typchkErrorAtTokenFmt(&get->name, "%.100s implements %s, not %s.",
                                typeToStringUnboundLengths(objectType), listed,
                                wanted);
        } else {
          typchkErrorAtTokenFmt(
              &traitToken,
              "%.100s implements %s, so name the one to call, as in "
              "'%.*s::[...].%.*s(value)'.",
              typeToStringUnboundLengths(objectType), listed, traitToken.length,
              traitToken.start, get->name.length, get->name.start);
        }

        return NULL;
      }
    }

    have = typeDeclaredTraitImplArgsAt(objectType, traitName, pick, paramCount);
    InternedName key = typchkImplKey(traitName, have, paramCount);

    typchkMarkViaTrait(get, key);
    return typeDeclaredTraitMethodOf(objectType, key, get->name,
                                     /*hasSelf=*/true);
  }

  // The `equals` an enum has without an `impl Eq`
  if (typchkEnumHasDefaultEq(objectType) &&
      typchkTypeImplementsTrait(env, objectType, traitName)) {
    typchkMarkViaTrait(get, traitName);
    return typeSubstituteSelf(declared, objectType);
  }

  typchkErrorAtTokenFmt(&traitToken, "%s doesn't implement %.*s.",
                        typeToStringUnbound(objectType), traitToken.length,
                        traitToken.start);
  return NULL;
}

// Infer the type of a get expression
// The type of `Name::Variant`, where `Name` is an enum, `Self` or an alias
// The enum name and the variant of `Colors::Red`. `Self` is no use of the
// enum, and an alias name is a use of the alias.
static void typchkRecordVariantUses(TypeEnv *env, const VariantNode *variant,
                                    Type *enumType) {
  if (env->_info == NULL)
    return;

  if (tokenTextEquals(&variant->owner, "Self"))
    typchkRecordSelfUse(env, variant->ownerSpan);
  else
    typchkRecordUseOfDef(env, variant->ownerSpan,
                         typchkTypeNameDef(env, variant->owner));

  typchkRecordUseOfDef(env, variant->nameSpan,
                       typeEnumVariantDef(enumType, variant->index));
}

static Type *typchkInferVariant(TypeEnv *env, AstNode *node) {
  VariantNode *variant = &node->as.variant;
  Token *owner = &variant->owner;
  Type *type = NULL;

  if (typchkIsTypeParameter(env, *owner)) {
    typchkErrorAtTokenFmt(owner, "'%.*s' is a type parameter, not an enum.",
                          owner->length, owner->start);
    return NULL;
  }

  if (tokenTextEquals(owner, "Self")) {
    type = typchkTypeEnvGetImplTargetType(env);

    if (type == NULL) {
      typchkErrorSelfIsNotAStruct(env, owner);
      return NULL;
    }
  } else {
    type = typchkTypeEnvLookupDeclared(env, *owner);

    if (type == NULL) {
      Type **params;
      int count;
      type = typchkAliasedType(env, *owner, 0, &params, &count);
    }

    if (type == NULL && typchkBuiltinTypeNamed(owner) == NULL) {
      typchkErrorAtTokenFmt(owner, "Unknown enum '%.*s'.", owner->length,
                            owner->start);
      return NULL;
    }
  }

  if (!typeIsEnum(type)) {
    typchkErrorAtTokenFmt(owner, "'%.*s' isn't an enum.", owner->length,
                          owner->start);
    return NULL;
  }

  if (variant->name.length == 0)
    return NULL;

  variant->index = typeEnumVariantIndex(type, variant->name);

  if (variant->index < 0 && typchkHasBrokenTypeDecl &&
      typeDeclaredHasUnresolvedMembers(type))
    return NULL;

  if (variant->index < 0) {
    typchkErrorAtTokenFmt(&variant->name, "%s has no variant '%.*s'.",
                          typeToStringUnbound(type), variant->name.length,
                          variant->name.start);
    return NULL;
  }

  variant->enumName = typchkDeclaredNameToken(type, owner->line);
  typchkRecordVariantUses(env, variant, type);
  return type;
}

// `'a'`, `'a' and 'b'` or `'a', 'b' and 'c'`
static void typchkAppendValueNames(StrBuf *sb, const VariantValues *values) {
  for (int i = 0; i < values->count; i++) {
    Token name = internedNameToToken(values->names[i]);

    if (i > 0)
      sb_append(sb, i == values->count - 1 ? " and " : ", ");

    sb_appendf(sb, "'%.*s'", name.length, name.start);
  }
}

// Shows how a variant is built, as it was declared, such as `Variant 'Rect'
// holds values. Build it as 'Shape::Rect { width: f64, height: f64 }'.`
static void typchkReportVariantBuild(Type *enumType, const Token *name,
                                     const VariantValues *values) {
  StrBuf shape;
  sb_init(&shape);
  sb_append(&shape, values->names != NULL ? " { " : "(");

  for (int i = 0; i < values->count; i++) {
    if (i > 0)
      sb_append(&shape, ", ");

    if (values->names != NULL) {
      Token valueName = internedNameToToken(values->names[i]);
      sb_appendf(&shape, "%.*s: ", valueName.length, valueName.start);
    }

    sb_append(&shape, values->types[i] == NULL
                          ? "?"
                          : typeToStringUnbound(values->types[i]));
  }

  sb_append(&shape, values->names != NULL ? " }" : ")");

  typchkErrorAtTokenFmt(
      (Token *)name, "Variant '%.*s' holds values. Build it as '%s::%.*s%s'.",
      name->length, name->start, typeToStringUnbound(enumType), name->length,
      name->start, shape.data);
  sb_free(&shape);
}

// A generic enum written with no type arguments, such as the `Option` of
// `Option::Some(1)`
static bool typchkIsOpenEnum(const Type *type) {
  return typeIsEnum(type) && typeGenerics(type)->typeConstructor == NULL &&
         typeGenerics(type)->genericParamCount > 0;
}

// The type a variant of the open enum `type` is built as when `expected` is
// an instance of that enum with every argument known, or `type` itself
static Type *typchkVariantTypeFor(Type *type, Type *expected) {
  if (typchkIsOpenEnum(type) && expected != NULL && typeIsEnum(expected) &&
      typeGenerics(expected)->typeConstructor == type &&
      typeIsFullyKnown(expected))
    return expected;

  return type;
}

// `Option[i64]` for `Option`, as an example of the type to write
static const char *typchkExampleInstance(const Type *open) {
  StrBuf text;
  sb_init(&text);
  InternedName name = typeDeclaredName(open);
  sb_appendf(&text, "%.*s[", name.length, internedNameChars(name));

  for (int i = 0; i < typeGenerics(open)->genericParamCount; i++)
    sb_append(&text, i > 0 ? ", i64" : "i64");

  sb_append(&text, "]");
  const char *example = typchkFormat("%s", text.data);
  sb_free(&text);
  return example;
}

// A variant that holds values can only be used with them
static Type *typchkInferBareVariant(TypeEnv *env, AstNode *node) {
  Type *expected = env->_variantExpected;
  env->_variantExpected = NULL;

  Type *type = typchkInferVariant(env, node);
  VariantNode *variant = &node->as.variant;

  if (type != NULL && typeEnumVariantValues(type, variant->name) != NULL) {
    typchkReportVariantBuild(type, &variant->name,
                             typeEnumVariantValues(type, variant->name));
    return NULL;
  }

  if (type == NULL)
    return NULL;

  Type *built = typchkVariantTypeFor(type, expected);

  if (typchkIsOpenEnum(built)) {
    if (!env->_annotationFailed)
      typchkErrorAtTokenFmt(
          &variant->name,
          "Can't tell the type arguments of '%.*s'. Give the variable a type, "
          "such as '%s'.",
          variant->owner.length, variant->owner.start,
          typchkExampleInstance(built));
    return NULL;
  }

  return built;
}

// Checks the values of a variant, or reports why it can't be built with the
// brackets written. Returns NULL after an error.
static const VariantValues *typchkVariantToBuild(TypeEnv *env, AstNode *variant,
                                                 const Token *paren,
                                                 Type *expected,
                                                 Type **enumType) {
  bool withBraces = paren == NULL;
  *enumType = typchkInferVariant(env, variant);

  if (*enumType == NULL)
    return NULL;

  *enumType = typchkVariantTypeFor(*enumType, expected);

  Token *name = &variant->as.variant.name;
  const VariantValues *values = typeEnumVariantValues(*enumType, *name);

  if (values == NULL && !withBraces) {
    typchkErrorAtTokenFmt((Token *)paren, "%s isn't callable.",
                          typeToStringUnbound(*enumType));
    return NULL;
  }

  if (values == NULL) {
    typchkErrorAtTokenFmt(name,
                          "Variant '%.*s' holds no values, so it has no '{ }' "
                          "literal.",
                          name->length, name->start);
    return NULL;
  }

  if (withBraces != (values->names != NULL)) {
    typchkReportVariantBuild(*enumType, name, values);
    return NULL;
  }

  return values;
}

// A value whose type didn't resolve was already reported
static bool typchkValuesResolved(const VariantValues *values) {
  for (int i = 0; i < values->count; i++) {
    if (values->types[i] == NULL)
      return false;
  }

  return true;
}

// `Shape::Circle(2.0)`: a call is checked like a function from the variant's
// values to the enum
static Type *typchkInferVariantCall(TypeEnv *env, AstNode *node,
                                    Type *expected) {
  CallNode *c = &node->as.call;
  Type *enumType;
  const VariantValues *values =
      typchkVariantToBuild(env, c->callee, &c->paren, expected, &enumType);

  if (values == NULL || !typchkValuesResolved(values)) {
    for (int i = 0; i < c->argCount; i++)
      typchkInfer(env, c->args[i]);

    return values == NULL ? NULL : enumType;
  }

  // The type arguments of an open enum are filled from the values, like the
  // parameters of a generic function. The expected type fills what is left.
  Type *result = enumType;

  if (typchkIsOpenEnum(enumType)) {
    int paramCount = typeGenerics(enumType)->genericParamCount;
    result = typeEnumInstance(enumType, typeGenerics(enumType)->genericParams,
                              paramCount);

    // A parameter that none of the variant's values mention, such as the `E`
    // of `Result::Ok(1)`, can only come from the expected type
    Type **fromExpected =
        (Type **)typesAllocRaw((size_t)paramCount * sizeof(Type *));
    memset(fromExpected, 0, (size_t)paramCount * sizeof(Type *));

    if (expected != NULL)
      typeBindGenericParams(result, expected, fromExpected, paramCount);

    for (int i = 0; i < paramCount; i++) {
      bool mentioned = false;

      for (int j = 0; j < values->count && !mentioned; j++)
        mentioned = typeFindGenericParam(values->types[j], i) != NULL;

      if (!mentioned && fromExpected[i] == NULL) {
        Token *owner = &c->callee->as.variant.owner;

        if (!env->_annotationFailed)
          typchkErrorAtTokenFmt(
              &c->callee->as.variant.name,
              "Can't tell the type arguments of '%.*s'. Give the variable a "
              "type, such as '%s'.",
              owner->length, owner->start, typchkExampleInstance(enumType));

        for (int a = 0; a < c->argCount; a++)
          typchkInfer(env, c->args[a]);

        return NULL;
      }
    }

    env->_callExpected = expected;
  }

  Type *builder = typeFunction(values->types, values->count, result);

  return typchkCheckCallAgainstFunctionType(env, node, builder, c->args,
                                            c->argCount);
}

// `Shape::Rect { width: 1.0, height: 2.0 }`: every value is named once
static Type *typchkInferVariantInit(TypeEnv *env, AstNode *node) {
  StructInitNode *si = &node->as.structInit;
  Type *expected = env->_variantExpected;
  env->_variantExpected = NULL;
  Type *enumType;
  const VariantValues *values =
      typchkVariantToBuild(env, si->variant, NULL, expected, &enumType);

  if (values == NULL) {
    for (int i = 0; i < si->fieldCount; i++)
      typchkInfer(env, si->fields[i].value);

    return NULL;
  }

  Token *variantName = &si->variant->as.variant.name;
  bool ok = true;
  bool *given = (bool *)calloc((size_t)values->count, sizeof(bool));

  // The type arguments of an open enum are filled from the values
  bool isOpen = typchkIsOpenEnum(enumType);
  int paramCount = isOpen ? typeGenerics(enumType)->genericParamCount : 0;
  Type **bindings =
      (Type **)typesAllocRaw((size_t)(paramCount + 1) * sizeof(Type *));
  memset(bindings, 0, (size_t)(paramCount + 1) * sizeof(Type *));
  bool sawUnknown = false;

  for (int i = 0; i < si->fieldCount; i++) {
    StructInitFieldNode *field = &si->fields[i];
    int position = -1;

    for (int j = 0; j < values->count && position < 0; j++) {
      if (internedNameEqualsToken(values->names[j], field->name))
        position = j;
    }

    if (position < 0) {
      typchkErrorAtTokenFmt(&field->name, "Variant '%.*s' has no value '%.*s'.",
                            variantName->length, variantName->start,
                            field->name.length, field->name.start);
      typchkInfer(env, field->value);
      ok = false;
      continue;
    }

    given[position] = true;
    field->position = position;

    if (values->defs != NULL)
      typchkRecordUseOfDef(env, field->nameSpan, values->defs[position]);

    Reason reason = {.subject = SUBJECT_VARIANT_VALUE,
                     .name = &field->name,
                     .expected = values->types[position]};

    if (values->types[position] == NULL)
      continue;

    if (isOpen) {
      if (typeGenericParamCount(values->types[position]) > 0)
        reason = NO_REASON;

      if (!typchkUnifyValue(env, field->value, values->types[position],
                            bindings, paramCount, &sawUnknown, reason))
        ok = false;
    } else if (!typchkCheckInto(env, field->value, values->types[position],
                                NULL, reason)) {
      ok = false;
    }
  }

  VariantValues absent = {.names = (InternedName *)calloc(
                              (size_t)values->count, sizeof(InternedName))};

  for (int i = 0; i < values->count; i++) {
    if (!given[i])
      absent.names[absent.count++] = values->names[i];
  }

  if (absent.count > 0 && !node->broken) {
    StrBuf list;
    sb_init(&list);
    typchkAppendValueNames(&list, &absent);
    typchkErrorAtTokenFmt(variantName, "Variant '%.*s' needs the value%s %s.",
                          variantName->length, variantName->start,
                          absent.count == 1 ? "" : "s", list.data);
    sb_free(&list);
    ok = false;
  }

  free(absent.names);

  free(given);

  if (!ok)
    return NULL;

  if (!isOpen)
    return enumType;

  for (int i = 0; i < paramCount && !sawUnknown; i++) {
    if (bindings[i] == NULL) {
      if (!env->_annotationFailed)
        typchkErrorAtTokenFmt(
            &si->variant->as.variant.owner,
            "Can't tell the type arguments of '%.*s' from its values. Give "
            "the variable a type, such as '%s'.",
            si->variant->as.variant.owner.length,
            si->variant->as.variant.owner.start,
            typchkExampleInstance(enumType));
      return NULL;
    }
  }

  if (!typchkTypeArgsMeetBounds(env, typeDeclaredName(enumType),
                                typeGenerics(enumType)->genericParams, bindings,
                                paramCount, /*token=*/NULL, node))
    return NULL;

  return typchkNeverIfBuiltFromNever(
      typeEnumInstance(enumType, bindings, paramCount));
}

// The position `name` reads in a tuple of `count` items, or -1 if it has none.
// Only the plain spelling counts, so `01` is not a position.
static int typchkTuplePosition(const Token *name, int count) {
  for (int i = 0; i < count; i++) {
    char text[12];
    snprintf(text, sizeof(text), "%d", i);

    if (tokenTextEquals(name, text))
      return i;
  }

  return -1;
}

// Infer the type of `tuple.0`
static Type *typchkInferTupleGet(TypeEnv *env, GetNode *get) {
  Type *objectType = typchkInfer(env, get->object);

  // An unknown value is checked when the program runs, which only needs the
  // position to be one a tuple could have
  int count = UINT8_MAX;

  if (objectType != NULL) {
    if (objectType->kind != TYPE_TUPLE) {
      typchkErrorAtTokenFmt(&get->name, "Can't access '.%.*s' on a %s.",
                            get->name.length, get->name.start,
                            typeToStringUnbound(objectType));
      return NULL;
    }

    count = objectType->as.tuple.count;
  }

  int position = typchkTuplePosition(&get->name, count);

  if (position < 0) {
    typchkErrorAtTokenFmt(&get->name, "%s does not have field '%.*s'.",
                          objectType == NULL ? "A tuple"
                                             : typeToStringUnbound(objectType),
                          get->name.length, get->name.start);
    return NULL;
  }

  return objectType == NULL ? NULL : objectType->as.tuple.itemTypes[position];
}

// The type whose impl is being checked, or NULL
static Type *typchkInsideImplOf(TypeEnv *env) {
  return env->_currentPrimitiveOwner != NULL
             ? env->_currentImplSelfType
             : typchkTypeEnvGetImplTargetType(env);
}

static Member typchkFindBoundMember(TypeEnv *env, Type *param, Token name) {
  Member member = {.source = MEMBER_OF_BOUND};
  BoundMethodResult result =
      typchkBoundMethodLookup(env, param, name, &member.type, &member.trait,
                              &member.otherTrait, &member.def);

  member.status = result == BOUND_METHOD_FOUND       ? MEMBER_FOUND
                  : result == BOUND_METHOD_AMBIGUOUS ? MEMBER_AMBIGUOUS
                                                     : MEMBER_MISSING;
  return member;
}

static Member typchkFindPrimitiveMember(TypeEnv *env, Type *receiver,
                                        const char *owner, Token name,
                                        const Type *insideImplOf) {
  PrimitiveMethod *method = typchkPrimitiveMethodLookup(env, owner, name);

  if (method == NULL)
    method = typchkPrimitiveTraitMethodLookup(env, owner, name, NULL);

  if (method == NULL)
    return (Member){.status = MEMBER_MISSING, .def = -1};

  Member member = {.source = MEMBER_OF_PRIMITIVE,
                   .def = method->def,
                   .trait = method->trait,
                   .primitive = method};
  const char *inside =
      insideImplOf != NULL ? typchkPrimitiveOwner(insideImplOf) : NULL;
  PrimitiveMethod *other =
      method->isTrait ? typchkPrimitiveOtherTraitMethod(env, method) : NULL;

  if (!method->isPublic && (inside == NULL || strcmp(inside, owner) != 0)) {
    member.status = MEMBER_PRIVATE;
  } else if (!method->hasSelf) {
    member.status = MEMBER_IS_STATIC;
  } else if (other != NULL) {
    member.status = MEMBER_AMBIGUOUS;
    member.otherTrait = other->trait;
  } else if (!typchkReceiverMeetsBounds(env, method, receiver, NULL)) {
    member.status = MEMBER_BOUND_NOT_MET;
  } else {
    member.status = MEMBER_FOUND;
    member.type = typchkPrimitiveMethodType(method, receiver);
  }

  return member;
}

void typchkSetMemberModule(TypeEnv *env, const struct Module *module) {
  env->_implModule = module;
}

// Whether the code being checked can use a private member of `type` that
// belongs to the module `owner`: it is in that module, or in a `module` block
// inside it. An `impl` of the type can when a module is not known
static bool typchkCanUsePrivate(TypeEnv *env, Type *type,
                                const struct Module *owner,
                                const Type *insideImplOf) {
  if (owner != NULL && moduleIsInside(env->_implModule, owner))
    return true;

  return insideImplOf == typeDeclaration(type) &&
         (env->_implModule == NULL || owner == NULL);
}

// Reports the use of a private member, and says which module can use it
static void typchkErrorPrivate(const char *kind, Token *name, Type *type,
                               const struct Module *owner) {
  const char *place = owner != NULL ? modulePlace(owner) : NULL;

  if (place != NULL)
    typchkErrorAtTokenFmt(name, "%s '%.*s' is private to %s.", kind,
                          name->length, name->start, place);
  else
    typchkErrorAtTokenFmt(name, "%s '%.*s' is private to '%s'.", kind,
                          name->length, name->start, typeToStringUnbound(type));
}

static Member typchkFindField(TypeEnv *env, Type *receiver, Token name,
                              const Type *insideImplOf) {
  Type *type = typeStructFieldLookup(receiver, name);

  if (type == NULL)
    return (Member){.status = MEMBER_MISSING, .def = -1};

  bool canUse = typeStructFieldIsPublic(receiver, name) ||
                typchkCanUsePrivate(env, receiver, typeDeclaredModule(receiver),
                                    insideImplOf);

  return (Member){.status = canUse ? MEMBER_FOUND : MEMBER_PRIVATE,
                  .source = MEMBER_OF_FIELD,
                  .type = type,
                  .def = typeStructFieldDef(receiver, name)};
}

static Member typchkFindDeclaredMethod(TypeEnv *env, Type *receiver, Token name,
                                       const Type *insideImplOf) {
  Type *type = typeDeclaredInstanceMethodLookup(receiver, name);
  Member own = {.status = MEMBER_MISSING, .def = -1};

  if (type != NULL) {
    bool canUse = typeDeclaredInstanceMethodIsPublic(receiver, name) ||
                  typchkCanUsePrivate(env, receiver,
                                      typeDeclaredMethodModule(
                                          receiver, name, /*isStatic=*/false),
                                      insideImplOf);

    own = (Member){.status = canUse ? MEMBER_FOUND : MEMBER_PRIVATE,
                   .source = MEMBER_OF_IMPL,
                   .type = type,
                   .def = typeDeclaredInstanceMethodDef(receiver, name)};

    if (canUse)
      return own;
  }

  // Then methods that came from an `impl Trait for X` block
  InternedName keys[MAX_SEVERAL_IMPLS];
  Type *methods[MAX_SEVERAL_IMPLS];
  bool isNameShared;
  int count = typchkTraitMethods(env, receiver, name, /*hasSelf=*/true, keys,
                                 methods, &isNameShared);

  if (count > 0) {
    Member member = {
        .status = MEMBER_FOUND,
        .source = MEMBER_OF_TRAIT_IMPL,
        .type = methods[0],
        .def = typeDeclaredTraitMethodDefOf(receiver, keys[0], name,
                                            /*hasSelf=*/true),
        .trait = keys[0],
        .isNameShared = isNameShared || own.status == MEMBER_PRIVATE};

    if (count > 1) {
      member.otherTrait = keys[1];
      member.status =
          typchkHasSeveralImpls(env, receiver, name, keys, methods, &count)
              ? MEMBER_SEVERAL_IMPLS
              : MEMBER_AMBIGUOUS;
    } else if (!typchkStructImplBoundsMet(env, receiver, member.trait, NULL,
                                          NULL)) {
      member.status = MEMBER_BOUND_NOT_MET;
    }

    return member;
  }

  if (own.status == MEMBER_PRIVATE)
    return own;

  InternedName eq = internTokenName(tokenFromCString("Eq"));

  if (typchkEnumHasDefaultEq(receiver) && tokenTextEquals(&name, "equals") &&
      !typeDeclaredImplementsTrait(receiver, eq)) {
    Type *trait = typchkTypeEnvLookupTrait(env, internedNameToToken(eq));

    return (Member){.status = MEMBER_FOUND,
                    .source = MEMBER_OF_DEFAULT_EQ,
                    .type = typeSubstituteSelf(
                        typeTraitInstanceMethodLookup(trait, name), receiver),
                    .def = typeTraitInstanceMethodDef(trait, name),
                    .trait = eq};
  }

  return (Member){
      .status = MEMBER_MISSING, .def = -1, .isNameShared = isNameShared};
}

static Member typchkFindDeclaredMember(TypeEnv *env, Type *receiver, Token name,
                                       MemberUse use,
                                       const Type *insideImplOf) {
  Member field = typchkFindField(env, receiver, name, insideImplOf);

  if (use == MEMBER_READ && field.status != MEMBER_MISSING)
    return field;

  Member method = typchkFindDeclaredMethod(env, receiver, name, insideImplOf);

  if (method.status != MEMBER_MISSING)
    return method;

  if (field.status != MEMBER_MISSING) {
    field.isNameShared = method.isNameShared;
    return field;
  }

  InternedName keys[MAX_SEVERAL_IMPLS];
  Type *methods[MAX_SEVERAL_IMPLS];
  bool isNameShared;
  bool isStatic = typeDeclaredStaticMethodLookup(receiver, name) != NULL ||
                  typchkTraitMethods(env, receiver, name, /*hasSelf=*/false,
                                     keys, methods, &isNameShared) > 0;

  return (Member){.status = isStatic ? MEMBER_IS_STATIC : MEMBER_MISSING,
                  .def = -1};
}

Member typchkFindMember(TypeEnv *env, Type *receiver, Token name, MemberUse use,
                        const Type *insideImplOf) {
  const char *owner = receiver != NULL ? typchkPrimitiveOwner(receiver) : NULL;

  if (owner != NULL)
    return typchkFindPrimitiveMember(env, receiver, owner, name, insideImplOf);

  // A generic parameter has the methods of its bounds, and nothing else
  if (receiver != NULL && receiver->kind == TYPE_GENERIC_PARAM)
    return typchkFindBoundMember(env, receiver, name);

  if (receiver != NULL && typeIsDeclared(receiver))
    return typchkFindDeclaredMember(env, receiver, name, use, insideImplOf);

  return (Member){.status = MEMBER_MISSING, .def = -1};
}

Member typchkFindStaticMember(TypeEnv *env, Type *type, Token name,
                              const Type *insideImplOf) {
  const char *owner = typchkPrimitiveOwner(type);

  if (owner != NULL) {
    PrimitiveMethod *method =
        typchkPrimitiveTraitMethodLookup(env, owner, name, NULL);

    if (method != NULL && !method->hasSelf)
      return (Member){.status = MEMBER_FOUND,
                      .source = MEMBER_OF_PRIMITIVE,
                      .type = method->type,
                      .def = method->def,
                      .trait = method->trait,
                      .primitive = method};

    bool isInstance =
        method != NULL || typchkPrimitiveMethodLookup(env, owner, name) != NULL;

    return (Member){.status = isInstance ? MEMBER_IS_INSTANCE : MEMBER_MISSING,
                    .def = -1};
  }

  if (!typeIsDeclared(type))
    return (Member){.status = MEMBER_MISSING, .def = -1};

  Type *method = typeDeclaredStaticMethodLookup(type, name);
  Member own = {.status = MEMBER_MISSING, .def = -1};

  if (method != NULL) {
    bool canUse =
        typeDeclaredStaticMethodIsPublic(type, name) ||
        typchkCanUsePrivate(
            env, type, typeDeclaredMethodModule(type, name, /*isStatic=*/true),
            insideImplOf);

    own = (Member){.status = canUse ? MEMBER_FOUND : MEMBER_PRIVATE,
                   .source = MEMBER_OF_IMPL,
                   .type = method,
                   .def = typeDeclaredStaticMethodDef(type, name)};

    if (canUse)
      return own;
  }

  // Two traits that the same code can use never both have it
  InternedName keys[MAX_SEVERAL_IMPLS];
  Type *methods[MAX_SEVERAL_IMPLS];
  bool isNameShared;

  if (typchkTraitMethods(env, type, name, /*hasSelf=*/false, keys, methods,
                         &isNameShared) == 0)
    return own;

  return (Member){.status = MEMBER_FOUND,
                  .source = MEMBER_OF_TRAIT_IMPL,
                  .type = methods[0],
                  .def = typeDeclaredTraitMethodDefOf(type, keys[0], name,
                                                      /*hasSelf=*/false),
                  .trait = keys[0],
                  .isNameShared = isNameShared || own.status == MEMBER_PRIVATE};
}

// The names a type may have members for, each one once
typedef struct {
  InternedName *names;
  int count;
  int capacity;
} MemberNames;

static void typchkAddMemberName(MemberNames *names, InternedName name) {
  for (int i = 0; i < names->count; i++) {
    if (internedNamesEqual(names->names[i], name))
      return;
  }

  if (names->count == names->capacity) {
    names->capacity = names->capacity < 16 ? 16 : names->capacity * 2;
    names->names = (InternedName *)realloc(
        names->names, sizeof(InternedName) * (size_t)names->capacity);

    if (names->names == NULL) {
      fprintf(stderr, "realloc failed in typchkAddMemberName\n");
      exit(1);
    }
  }

  names->names[names->count++] = name;
}

static void typchkAddMemberNames(MemberNames *names, const TypeMember *members,
                                 int count) {
  for (int i = 0; i < count; i++)
    typchkAddMemberName(names, members[i].name);
}

static void typchkAddPrimitiveNames(TypeEnv *env, MemberNames *names,
                                    const char *owner) {
  for (int i = 0; i < env->primitiveMethodCount; i++) {
    if (strcmp(env->primitiveMethods[i].owner, owner) == 0)
      typchkAddMemberName(names, env->primitiveMethods[i].name);
  }
}

// The methods of a type parameter's bounds and of their supertraits
static void typchkAddBoundNames(TypeEnv *env, MemberNames *names,
                                const Type *param) {
  for (int i = 0; i < param->as.genericParam.boundCount; i++) {
    InternedName current = param->as.genericParam.boundTraits[i];

    // A supertrait cycle is reported elsewhere, so the walk must still end
    for (int step = 0; step <= env->traitCount; step++) {
      Type *trait = typchkTypeEnvLookupTrait(env, internedNameToToken(current));

      if (trait == NULL)
        break;

      typchkAddMemberNames(names, trait->as.trait_.instanceMethods,
                           trait->as.trait_.instanceMethodCount);

      if (!trait->as.trait_.hasSupertrait)
        break;

      current = trait->as.trait_.supertraitName;
    }
  }
}

static const TypeMethods *typchkMethodsOf(Type *type) {
  Type *declaration = typeDeclaration(type);

  return typeIsEnum(declaration) ? &typeEnumData(declaration)->methods
                                 : &typeStructData(declaration)->methods;
}

void typchkForEachMember(TypeEnv *env, Type *receiver, const Type *insideImplOf,
                         MemberVisitor visit, void *context) {
  MemberNames names = {0};
  const char *owner = receiver != NULL ? typchkPrimitiveOwner(receiver) : NULL;

  if (owner != NULL) {
    typchkAddPrimitiveNames(env, &names, owner);
  } else if (receiver != NULL && receiver->kind == TYPE_GENERIC_PARAM) {
    typchkAddBoundNames(env, &names, receiver);
  } else if (receiver != NULL && typeIsDeclared(receiver)) {
    const TypeMethods *methods = typchkMethodsOf(receiver);

    if (receiver->kind == TYPE_STRUCT) {
      const StructData *data = typeStructData(typeStructDeclaration(receiver));
      typchkAddMemberNames(&names, data->fields, data->fieldCount);
    }

    typchkAddMemberNames(&names, methods->instanceMethods,
                         methods->instanceMethodCount);
    typchkAddMemberNames(&names, methods->traitInstanceMethods,
                         methods->traitInstanceMethodCount);

    if (typeIsEnum(receiver))
      typchkAddMemberName(&names, internTokenName(tokenFromCString("equals")));
  }

  for (int i = 0; i < names.count; i++) {
    Token name = internedNameToToken(names.names[i]);
    Member read =
        typchkFindMember(env, receiver, name, MEMBER_READ, insideImplOf);
    Member called =
        typchkFindMember(env, receiver, name, MEMBER_CALLED, insideImplOf);

    if (read.status == MEMBER_FOUND || read.status == MEMBER_SEVERAL_IMPLS)
      visit(names.names[i], &read, context);

    if (called.source != read.source && (called.status == MEMBER_FOUND ||
                                         called.status == MEMBER_SEVERAL_IMPLS))
      visit(names.names[i], &called, context);
  }

  free(names.names);
}

void typchkForEachStaticMember(TypeEnv *env, Type *type,
                               const Type *insideImplOf, MemberVisitor visit,
                               void *context) {
  MemberNames names = {0};
  const char *owner = typchkPrimitiveOwner(type);

  if (owner != NULL) {
    typchkAddPrimitiveNames(env, &names, owner);
  } else if (typeIsDeclared(type)) {
    const TypeMethods *methods = typchkMethodsOf(type);

    typchkAddMemberNames(&names, methods->staticMethods,
                         methods->staticMethodCount);
    typchkAddMemberNames(&names, methods->traitStaticMethods,
                         methods->traitStaticMethodCount);
  }

  for (int i = 0; i < names.count; i++) {
    Member member = typchkFindStaticMember(
        env, type, internedNameToToken(names.names[i]), insideImplOf);

    if (member.status == MEMBER_FOUND)
      visit(names.names[i], &member, context);
  }

  free(names.names);
}

// Reports that the bounds of the type parameter `param` have no method `name`
static void typchkErrorBoundHasNoMethod(TypeEnv *env, Type *param,
                                        Token *name) {
  char names[256] = "";
  int count = param->as.genericParam.boundCount;

  for (int i = 0; i < count; i++) {
    InternedName bound = param->as.genericParam.boundTraits[i];

    // A trait that didn't resolve was already reported
    if (typeTraitHasUnresolvedMembers(
            typchkTypeEnvLookupTrait(env, internedNameToToken(bound))))
      return;

    size_t used = strlen(names);
    snprintf(names + used, sizeof(names) - used, "%s%.*s", i == 0 ? "" : " + ",
             bound.length, internedNameChars(bound));
  }

  typchkErrorAtTokenFmt(name, "%s's %s '%s' %s no method '%.*s'.",
                        typeToStringUnbound(param),
                        count == 1 ? "bound" : "bounds", names,
                        count == 1 ? "has" : "have", name->length, name->start);
}

// Reports a method of the generic struct or enum `type` whose impl needs a
// trait that a type argument lacks
static void typchkErrorBoundNotMet(TypeEnv *env, Type *type, InternedName trait,
                                   Token *name) {
  int unmet = 0;
  InternedName bound = {0};
  char text[256];

  typchkStructImplBoundsMet(env, type, trait, &unmet, &bound);
  typchkUnmetBoundText(typeGenerics(type)->typeArgs[unmet], bound, text,
                       sizeof(text));

  InternedName param =
      typeDeclaredTraitImplParams(type, trait)[unmet]->as.genericParam.name;

  typchkErrorAtTokenFmt(name, "Can't call '%.*s' on %s: %s, required by %.*s.",
                        name->length, name->start, typeToStringUnbound(type),
                        text, param.length, internedNameChars(param));
}

// Reports why the member `name` can't be used on a value of type `type`
// Reports a method of a trait that the code being checked can use but has no
// `use` line for, and returns true if there is one
static bool typchkErrorTraitNeedsUse(TypeEnv *env, Type *type, Token *name,
                                     bool hasSelf) {
  const Decl *trait = NULL;
  const char *owner = typchkPrimitiveOwner(type);

  for (int i = 0; owner != NULL && i < env->primitiveMethodCount; i++) {
    const PrimitiveMethod *method = &env->primitiveMethods[i];

    if (method->isTrait && method->hasSelf == hasSelf &&
        strcmp(method->owner, owner) == 0 &&
        internedNameEqualsToken(method->name, *name) &&
        moduleCanUse(env->_implModule, method->traitDecl))
      trait = method->traitDecl;
  }

  if (typeIsDeclared(type)) {
    const TypeMethods *methods = typchkMethodsOf(type);
    const TypeMember *members =
        hasSelf ? methods->traitInstanceMethods : methods->traitStaticMethods;
    int count = hasSelf ? methods->traitInstanceMethodCount
                        : methods->traitStaticMethodCount;

    for (int i = 0; i < count; i++) {
      if (internedNameEqualsToken(members[i].name, *name) &&
          moduleCanUse(env->_implModule, members[i].traitDecl))
        trait = members[i].traitDecl;
    }
  }

  if (trait == NULL || moduleHasTrait(env->_implModule, trait))
    return false;

  StrBuf path;
  sb_init(&path);
  moduleWriteUsePath(env->_implModule, trait, &path);
  typchkErrorAtTokenFmt(
      name, "Add 'use %s;' at the top of the %s to use '%.*s'.", path.data,
      moduleBlockName(env->_implModule) != NULL ? "module" : "file",
      name->length, name->start);
  sb_free(&path);
  return true;
}

static void typchkErrorMember(TypeEnv *env, Type *type, Token *name,
                              const Member *member) {
  bool isBound =
      type->kind == TYPE_GENERIC_PARAM && type->as.genericParam.boundCount > 0;
  const char *owner = typchkPrimitiveOwner(type);

  switch (member->status) {
  case MEMBER_PRIVATE:
    if (typchkIsInUnknownImpl(env))
      break;

    if (owner != NULL)
      typchkErrorAtTokenFmt(name, "Method '%.*s' is private to '%s'.",
                            name->length, name->start, owner);
    else if (member->source == MEMBER_OF_FIELD)
      typchkErrorPrivate("Field", name, type, typeDeclaredModule(type));
    else
      typchkErrorPrivate("Method", name, type,
                         typeDeclaredMethodModule(type, *name,
                                                  /*isStatic=*/false));

    break;
  case MEMBER_AMBIGUOUS:
  case MEMBER_SEVERAL_IMPLS:
    if (isBound)
      typchkErrorAtTokenFmt(
          name, "Method '%.*s' is in both %.*s and %.*s.", name->length,
          name->start, member->trait.length, internedNameChars(member->trait),
          member->otherTrait.length, internedNameChars(member->otherTrait));
    else
      typchkErrorAmbiguousMethod(env, name, member->trait, member->otherTrait);
    break;
  case MEMBER_BOUND_NOT_MET:
    if (member->primitive != NULL)
      typchkReceiverMeetsBounds(env, member->primitive, type, name);
    else
      typchkErrorBoundNotMet(env, type, member->trait, name);
    break;
  case MEMBER_IS_STATIC: {
    InternedName declared = {0};

    if (owner == NULL)
      declared = typeDeclaredName(type);

    typchkErrorAtTokenFmt(
        name, "'%.*s' is a static method. Access it on '%.*s' instead of %s.",
        name->length, name->start,
        owner != NULL ? (int)strlen(owner) : declared.length,
        owner != NULL ? owner : internedNameChars(declared),
        owner != NULL ? "a value" : "an instance");
    break;
  }
  default:
    if (isBound)
      typchkErrorBoundHasNoMethod(env, type, name);
    else if (typchkErrorTraitNeedsUse(env, type, name, /*hasSelf=*/true))
      break;
    else if (!typeIsDeclared(type))
      typchkErrorAtTokenFmt(name, "Can't access '.%.*s' on a %s.", name->length,
                            name->start, typeToStringUnbound(type));
    else
      typchkErrorAtTokenFmt(name, "%s has no field or method '%.*s'.",
                            typeToStringUnbound(type), name->length,
                            name->start);
    break;
  }
}

// Marks `get` for the compiler, and remembers what a generic type filled in,
// for a member found on a value of type `type`
static void typchkUseMember(TypeEnv *env, GetNode *get, Type *type,
                            const Member *member) {
  const PrimitiveMethod *primitive = member->primitive;

  switch (member->source) {
  case MEMBER_OF_FIELD:
    get->isFieldCall = get->isCalled && member->isNameShared;
    typchkRememberStructMember(
        env, type,
        typeStructFieldLookup(typeStructDeclaration(type), get->name));
    break;
  case MEMBER_OF_IMPL:
    typchkRememberStructMember(
        env, type,
        typeDeclaredInstanceMethodLookup(typeDeclaration(type), get->name));
    break;
  case MEMBER_OF_TRAIT_IMPL:
    if (member->isNameShared)
      typchkMarkViaTrait(get, member->trait);
    break;
  case MEMBER_OF_BOUND:
    typchkMarkViaTrait(get, typchkBoundKey(type, member->trait));
    break;
  case MEMBER_OF_DEFAULT_EQ:
    typchkMarkViaTrait(get, member->trait);
    break;
  case MEMBER_OF_PRIMITIVE:
    if (primitive->isTrait)
      typchkMarkPrimitiveTraitCall(get, typchkPrimitiveOwner(type), primitive);
    else
      get->primitiveOwner = typchkPrimitiveOwner(type);

    typchkRememberPrimitiveMember(env, primitive, type);
    break;
  }

  typchkRecordUseOfDef(env, get->nameSpan, member->def);
}

static Type *typchkInferGet(TypeEnv *env, AstNode *node) {
  GetNode *get = &node->as.get;

  if (get->name.length == 0)
    return typchkInferBeforeNoName(env, get->object);

  if (get->object->kind == NODE_VARIABLE) {
    Token *objIdentifier = &get->object->as.variable.name;

    bool shadowed = typchkTypeEnvLookup(env, *objIdentifier) != NULL ||
                    typchkTypeEnvLookupFunction(env, *objIdentifier) != NULL;

    if (!shadowed &&
        bindingArrayLookup(env->_genericParams, env->_genericParamCount,
                           *objIdentifier) != NULL) {
      typchkErrorAtTokenFmt(
          objIdentifier, "Can't call a static method on type parameter '%.*s'.",
          objIdentifier->length, objIdentifier->start);
      return NULL;
    }

    if (!shadowed && typchkTypeEnvLookupTrait(env, *objIdentifier) != NULL) {
      typchkErrorAtTokenFmt(
          &get->name,
          "'%.*s' is a trait. Call its method as '%.*s.%.*s(value)'.",
          objIdentifier->length, objIdentifier->start, objIdentifier->length,
          objIdentifier->start, get->name.length, get->name.start);
      return NULL;
    }

    if (!shadowed) {
      bool isSelf = tokenTextEquals(objIdentifier, "Self");

      if (isSelf)
        typchkRecordSelfUse(env, get->object->as.variable.nameSpan);

      Type *declaredType =
          isSelf ? typchkTypeEnvGetImplTargetType(env)
                 : typchkTypeEnvLookupDeclared(env, *objIdentifier);

      if (declaredType == NULL) {
        Type *primitive = NULL;

        if (!isSelf) {
          primitive = typchkBuiltinTypeNamed(objIdentifier);

          if (primitive != NULL)
            typchkRecordBuiltinUse(env, get->object->as.variable.nameSpan,
                                   *objIdentifier, primitive);
        } else if (env->_currentPrimitiveOwner != NULL) {
          primitive = env->_currentImplSelfType;
        }

        if (primitive != NULL)
          return typchkInferPrimitiveStaticGet(env, get, primitive);
      }

      if (declaredType == NULL && !isSelf) {
        Type **params;
        int count;
        Type *target =
            typchkAliasedType(env, *objIdentifier, 0, &params, &count);

        if (target != NULL)
          typchkRecordUseOfDef(
              env, get->object->as.variable.nameSpan,
              typchkTypeEnvLookupAliasDef(env, *objIdentifier));

        if (target != NULL && !typeIsDeclared(target)) {
          if (typchkPrimitiveOwner(target) != NULL)
            return typchkInferPrimitiveStaticGet(env, get, target);

          typchkErrorAtTokenFmt(&get->name, "%s has no static method '%.*s'.",
                                typeToStringUnbound(target), get->name.length,
                                get->name.start);
          return NULL;
        }

        if (target != NULL) {
          Type *declaration = typeDeclaration(target);

          // Number a generic alias's parameters after the struct's and the
          // method's own, so they stay apart
          int first = typeDeclaredGenericParamCount(declaration);
          int used = typeGenericParamCount(
              typeDeclaredStaticMethodLookup(declaration, get->name));

          declaredType =
              typchkAliasedType(env, *objIdentifier,
                                used > first ? used : first, &params, &count);
          get->object->as.variable.structName =
              typchkDeclaredNameToken(declaration, objIdentifier->line);
        }
      }

      if (declaredType == NULL && isSelf) {
        typchkErrorSelfIsNotAStruct(env, objIdentifier);
        return NULL;
      }

      if (declaredType != NULL) {
        if (typchkMembersUnreliable(declaredType))
          return NULL;

        Member member = typchkFindStaticMember(env, declaredType, get->name,
                                               typchkInsideImplOf(env));

        if (member.status == MEMBER_PRIVATE && typchkIsInUnknownImpl(env))
          return NULL;

        if (member.status == MEMBER_PRIVATE) {
          typchkErrorPrivate("Method", &get->name, declaredType,
                             typeDeclaredMethodModule(declaredType, get->name,
                                                      /*isStatic=*/true));
          return NULL;
        }

        if (member.status != MEMBER_FOUND &&
            typeEnumHasVariant(declaredType, get->name)) {
          typchkErrorAtTokenFmt(
              &get->name, "'%.*s' is a variant. Write '%.*s::%.*s'.",
              get->name.length, get->name.start, objIdentifier->length,
              objIdentifier->start, get->name.length, get->name.start);
          return NULL;
        }

        if (member.status != MEMBER_FOUND &&
            typchkErrorTraitNeedsUse(env, declaredType, &get->name,
                                     /*hasSelf=*/false))
          return NULL;

        if (member.status != MEMBER_FOUND) {
          typchkErrorAtTokenFmt(&get->name, "%s has no static method '%.*s'.",
                                typeToStringUnbound(declaredType),
                                get->name.length, get->name.start);
          return NULL;
        }

        if (member.isNameShared)
          typchkMarkViaTrait(get, member.trait);

        // An alias such as `type Numbers = Box[i64];` fills the struct's
        // parameters for the method
        if (member.source == MEMBER_OF_IMPL &&
            typeGenericParamCount(declaredType) == 0)
          typchkRememberStructMember(
              env, declaredType,
              typeDeclaredStaticMethodLookup(typeDeclaration(declaredType),
                                             get->name));

        typchkRecordUseOfDef(env, get->nameSpan, member.def);

        if (!isSelf)
          typchkRecordUseOfDef(env, get->object->as.variable.nameSpan,
                               typeDeclaredDef(typchkTypeEnvLookupDeclared(
                                   env, *objIdentifier)));

        return member.type;
      }
    }
  }

  if (get->name.type == TOKEN_NUMBER)
    return typchkInferTupleGet(env, get);

  // Attempt to infer the object's type
  Type *objectType = typchkInfer(env, get->object);
  env->_member = NO_REASON; // only this member counts, not one in `object`

  // No type found, bail
  if (objectType == NULL || objectType->kind == TYPE_UNKNOWN)
    typchkRecordUnknownMember(env, get->nameSpan, get->name);

  if (objectType == NULL)
    return NULL;

  Member member = typchkFindMember(env, objectType, get->name,
                                   get->isCalled ? MEMBER_CALLED : MEMBER_READ,
                                   typchkInsideImplOf(env));

  // A member can be missing because of an error that is already reported
  if (member.status != MEMBER_FOUND && typeIsDeclared(objectType) &&
      typchkMembersUnreliable(objectType))
    return NULL;

  if (member.status != MEMBER_FOUND)
    typchkErrorMember(env, objectType, &get->name, &member);

  // The type of a private field is known, so what uses it is still checked
  if (member.type == NULL ||
      (member.status != MEMBER_FOUND && member.source != MEMBER_OF_FIELD))
    return NULL;

  typchkUseMember(env, get, objectType, &member);
  return member.type;
}

// Infer the type of a set expression
static Type *typchkInferSet(TypeEnv *env, AstNode *node) {
  SetNode *s = &node->as.set;

  if (s->name.length == 0) {
    typchkInferBeforeNoName(env, s->object);
    typchkInfer(env, s->value);
    return typeUnknown();
  }

  if (s->name.type == TOKEN_NUMBER) {
    Type *objectType = typchkInfer(env, s->object);

    if (objectType != NULL && objectType->kind != TYPE_TUPLE) {
      typchkErrorAtTokenFmt(&s->name, "Can't access '.%.*s' on a %s.",
                            s->name.length, s->name.start,
                            typeToStringUnbound(objectType));
    } else {
      typchkErrorAtToken(&s->name, "Tuple items can't be assigned.");
    }

    typchkInfer(env, s->value);
    return NULL;
  }

  if (s->object->kind == NODE_VARIABLE &&
      typchkTypeEnvLookup(env, s->object->as.variable.name) == NULL &&
      typeEnumHasVariant(
          typchkTypeEnvLookupDeclared(env, s->object->as.variable.name),
          s->name)) {
    typchkErrorAtTokenFmt(&s->name,
                          "'%.*s' is a variant and can't be assigned.",
                          s->name.length, s->name.start);
    typchkInfer(env, s->value);
    return NULL;
  }

  Type *objectType = typchkInfer(env, s->object);

  if (objectType == NULL || objectType->kind == TYPE_UNKNOWN)
    typchkRecordUnknownMember(env, s->nameSpan, s->name);

  if (objectType == NULL) {
    typchkInfer(env, s->value); // still walk for internal errors
    return NULL;
  }

  // Check attempts to set fields on a type that isn't a struct or an enum
  if (!typeIsDeclared(objectType)) {
    typchkErrorAtTokenFmt(&s->name, "Can't set '.%.*s' on a %s.",
                          s->name.length, s->name.start,
                          typeToStringUnbound(objectType));
    return NULL;
  }

  // There was an error performing typechecking on object
  if (typchkMembersUnreliable(objectType)) {
    typchkInfer(env, s->value); // still walk for internal errors
    return NULL;
  }

  // Check struct for field
  Type *fieldType = typeStructFieldLookup(objectType, s->name);

  // Struct has no field by name
  if (fieldType == NULL) {
    typchkErrorAtTokenFmt(&s->name, "%s has no field '%.*s'.",
                          typeToStringUnbound(objectType), s->name.length,
                          s->name.start);
    typchkInferWithoutType(env, s->value);
    return NULL;
  }

  typchkCheckFieldAccess(env, objectType, &s->name);
  typchkRecordFieldUse(env, s->nameSpan, objectType, s->name);

  // Type check value being set matches struct field's type
  Reason reason =
      typchkStructFieldReason(NO_REASON, objectType, &s->name, fieldType);

  if (!typchkCheckInto(env, s->value, fieldType, NULL, reason))
    return NULL;

  return fieldType;
}

// Infer the type of the self parameter of a method
static Type *typchkInferSelf(TypeEnv *env, AstNode *node) {
  // Returns null if not inside a method
  Type *selfType = typchkTypeEnvGetSelfType(env);

  if (selfType == NULL) {
    typchkErrorAtNode(node, "'self' isn't valid here.");
    return NULL;
  }

  typchkRecordUseOfDef(env, node->span, env->_selfDef);

  return selfType;
}

// Reports an index that is a number literal past the end of an array.
static bool typchkCheckLiteralIndexInRange(AstNode *index, Type *arrayType) {
  if (arrayType->kind != TYPE_ARRAY ||
      arrayType->as.array.lengthParam != NULL || index->kind != NODE_LITERAL ||
      index->as.literal.kind != LITERAL_NUMBER)
    return true;

  LiteralNode *literal = &index->as.literal;

  if (!literal->as.number.literalIsPlainInteger ||
      !literal->as.number.literalValueFits ||
      literal->as.number.literalValue < (uint64_t)arrayType->as.array.length)
    return true;

  typchkErrorAtNodeFmt(index, "Index %llu is out of range for %s.",
                       (unsigned long long)literal->as.number.literalValue,
                       typeToStringUnbound(arrayType));
  return false;
}

// Whether the expression is a bare name that stands for a type
static bool typchkNamesAType(TypeEnv *env, AstNode *node) {
  if (node->kind != NODE_VARIABLE)
    return false;

  Token name = node->as.variable.name;
  Type **params = NULL;
  int count = 0;

  return typchkBuiltinTypeNamed(&name) != NULL ||
         typchkIsTypeParameter(env, name) ||
         typchkTypeEnvLookupDeclared(env, name) != NULL ||
         typchkAliasedType(env, name, 0, &params, &count) != NULL;
}

// Reports an index into something that isn't a list or an array. A generic
// function indexed with a type, as in `identity[i64](3)`, gets a hint, because
// type arguments can't be written on a call.
static void typchkErrorCantIndex(TypeEnv *env, Token *bracket, Type *type,
                                 AstNode *index) {
  if (type->kind == TYPE_FN && typeGenericParamCount(type) > 0 &&
      typchkNamesAType(env, index)) {
    typchkErrorAtToken(
        bracket, "Can't write type arguments on a call. The type parameters "
                 "are filled from the arguments, or from the type the result "
                 "is used as, such as `let n: i64 = identity(3);`.");
    return;
  }

  typchkErrorAtTokenFmt(bracket, "Can't index into a %s.",
                        typeToStringUnbound(type));
}

// Infer the type of an index access get expression
static Type *typchkInferIndexGet(TypeEnv *env, AstNode *node) {
  IndexGetNode *ig = &node->as.indexGet;
  Type *objectType = typchkInfer(env, ig->object);

  if (objectType == NULL) {
    typchkInfer(env, ig->index);
    return NULL;
  }

  if (objectType->kind == TYPE_TUPLE) {
    typchkErrorAtToken(&ig->bracket, "Tuples can not be indexed.");
    return NULL;
  }

  if (objectType->kind != TYPE_LIST && objectType->kind != TYPE_ARRAY) {
    typchkErrorCantIndex(env, &ig->bracket, objectType, ig->index);
    return NULL;
  }

  if (!typchkCheckIndex(env, ig->index) ||
      !typchkCheckLiteralIndexInRange(ig->index, objectType))
    return NULL;

  return objectType->kind == TYPE_ARRAY ? objectType->as.array.elementType
                                        : objectType->as.list.elementType;
}

// Infer the type of an index access set expression
static Type *typchkInferIndexSet(TypeEnv *env, AstNode *node) {
  IndexSetNode *is = &node->as.indexSet;
  Type *objectType = typchkInfer(env, is->object);

  if (objectType == NULL) {
    typchkInfer(env, is->index);
    typchkInfer(env, is->value);
    return NULL;
  }

  if (objectType->kind == TYPE_TUPLE) {
    typchkErrorAtToken(&is->bracket, "Tuples can not be indexed.");
    typchkInfer(env, is->value);
    return NULL;
  }

  if (objectType->kind != TYPE_LIST && objectType->kind != TYPE_ARRAY) {
    typchkErrorCantIndex(env, &is->bracket, objectType, is->index);
    return NULL;
  }

  if (!typchkCheckIndex(env, is->index) ||
      !typchkCheckLiteralIndexInRange(is->index, objectType))
    return NULL;

  Type *elementType = objectType->kind == TYPE_ARRAY
                          ? objectType->as.array.elementType
                          : objectType->as.list.elementType;
  if (elementType != NULL) {
    if (!typchkCheckInto(env, is->value, elementType, NULL, NO_REASON))
      return NULL;
  } else {
    typchkInfer(env, is->value); // nothing to check against yet (empty-array
                                 // case), still walk for internal errors
  }

  return elementType;
}

// The type that `name` stands for as a type alias, or NULL when it isn't one.
// A generic alias has its parameters replaced by ones for a call or literal to
// fill in, numbered from `firstIndex`. They are written to `params`, and their
// number to `count`.
static Type *typchkAliasedType(TypeEnv *env, Token name, int firstIndex,
                               Type ***params, int *count) {
  *params = NULL;
  *count = 0;

  Type *target = typchkTypeEnvLookupAlias(env, name);
  if (target != NULL)
    return target;

  GenericAlias *alias = genericAliasLookup(env, name);
  if (alias == NULL || alias->target == NULL)
    return NULL;

  Type **fresh =
      (Type **)typesAllocRaw((size_t)alias->paramCount * sizeof(Type *));
  for (int i = 0; i < alias->paramCount; i++) {
    fresh[i] = (Type *)typesAllocRaw(sizeof(Type));
    *fresh[i] = *alias->params[i];
    fresh[i]->as.genericParam.index = firstIndex + i;
  }

  *params = fresh;
  *count = alias->paramCount;
  return typeSubstituteGenericParams(alias->target, fresh, alias->paramCount);
}

// A copy of a struct's or an enum's name for the compiler, which outlives the
// checker's name storage.
static Token typchkDeclaredNameToken(const Type *declaredType, int line) {
  InternedName name = typeDeclaredName(declaredType);
  char *chars = (char *)astAllocRaw((size_t)name.length + 1);
  memcpy(chars, internedNameChars(name), (size_t)name.length);
  chars[name.length] = '\0';

  Token token = tokenFromCString(chars);
  token.line = line;
  return token;
}

static bool typchkIsTypeParameter(TypeEnv *env, Token name) {
  return bindingArrayLookup(env->_genericParams, env->_genericParamCount,
                            name) != NULL;
}

// The struct that a literal expected to be `expected` declares, or NULL when
// the literal's name can't make that type. Reports nothing.
static Type *typchkStructInitDeclaration(TypeEnv *env, StructInitNode *si,
                                         Type *expected) {
  if (tokenTextEquals(&si->name, "Self"))
    return typchkTypeEnvGetImplTargetType(env);

  if (typchkIsTypeParameter(env, si->name))
    return NULL;

  Type *declaration = typchkTypeEnvLookupDeclared(env, si->name);
  if (declaration != NULL)
    return declaration;

  Type **params;
  int count;
  Type *target = typchkAliasedType(env, si->name, 0, &params, &count);
  if (target == NULL || !typeIsDeclared(target))
    return NULL;

  // The arguments the alias fixes have to agree with the expected ones
  Type **bindings = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
  memset(bindings, 0, (size_t)count * sizeof(Type *));
  typeBindGenericParams(target, expected, bindings, count);

  if (!typesEqual(typeSubstituteGenericParams(target, bindings, count),
                  expected))
    return NULL;

  for (int i = 0; i < count; i++) {
    InternedName bound;
    if (typchkFirstUnmetBound(env, params[i], bindings[i], NULL, 0, &bound))
      return NULL;
  }

  si->structName = typchkDeclaredNameToken(expected, si->name.line);
  return typeDeclaration(target);
}

// Reports the use of a private field outside its struct's module
static bool typchkCheckFieldAccess(TypeEnv *env, Type *type, Token *field) {
  if (typeStructFieldIsPublic(type, *field) || typchkIsInUnknownImpl(env) ||
      typchkCanUsePrivate(env, type, typeDeclaredModule(type),
                          typchkTypeEnvGetImplTargetType(env)))
    return true;

  typchkErrorPrivate("Field", field, type, typeDeclaredModule(type));
  return false;
}

// Infers the type arguments of a literal from its fields, such as for
// `Box { value: 5 }`. `pattern` is the generic struct itself, or the instance
// a generic alias stands for, and `params` are the `count` parameters to fill.
// `owner` names whichever declared them.
static Type *typchkInferGenericStructInit(TypeEnv *env, AstNode *node,
                                          Type *pattern, Type **params,
                                          int count, InternedName owner) {
  StructInitNode *si = &node->as.structInit;
  Type **bindings = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
  memset(bindings, 0, (size_t)count * sizeof(Type *));
  bool ok = true;
  bool sawUnknown = false;

  // A field with no values takes its type from another field, so these are
  // checked last
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < si->fieldCount; i++) {
      StructInitFieldNode *field = &si->fields[i];

      if (typchkIsBareVariant(field->value) != (pass == 1))
        continue;

      if (field->name.length == 0) {
        typchkInfer(env, field->value);
        ok = false;
        continue;
      }

      Type *fieldType = typeStructFieldLookup(pattern, field->name);

      if (fieldType == NULL) {
        typchkErrorAtTokenFmt(&field->name, "%s has no field '%.*s'.",
                              typeToStringUnbound(pattern), field->name.length,
                              field->name.start);
        typchkInferWithoutType(env, field->value);
        ok = false;
        continue;
      }

      typchkCheckFieldAccess(env, pattern, &field->name);

      Reason reason = NO_REASON;

      if (typeGenericParamCount(fieldType) == 0)
        reason = (Reason){.subject = SUBJECT_LITERAL_FIELD,
                          .name = &field->name,
                          .owner = pattern,
                          .expected = fieldType};

      if (!typchkUnifyValue(env, field->value, fieldType, bindings, count,
                            &sawUnknown, reason))
        ok = false;
    }
  }

  if (!ok)
    return NULL;

  for (int i = 0; i < count && !sawUnknown; i++) {
    // A generic alias can have a parameter its target doesn't use
    if (bindings[i] == NULL && (typeGenerics(pattern)->typeArgCount == 0 ||
                                typeFindGenericParam(pattern, i) != NULL)) {
      typchkErrorAtTokenFmt(
          &si->name,
          "Can't tell the type arguments of '%.*s' from its fields. Give the "
          "variable a type, such as `Box[i64]`.",
          si->name.length, si->name.start);
      return NULL;
    }
  }

  if (!typchkTypeArgsMeetBounds(env, owner, params, bindings, count,
                                /*token=*/NULL, node))
    return NULL;

  // The declaration has no arguments yet to put the bindings in
  if (typeGenerics(pattern)->typeArgCount == 0)
    return typeStructInstance(pattern, bindings, count);

  return typeSubstituteGenericParams(pattern, bindings, count);
}

// Records the struct a literal names and each field it sets. `declared` is the
// struct's declaration. The name is a use of the struct or of the alias it
// is written as.
static void typchkRecordStructInitUses(TypeEnv *env, AstNode *node,
                                       Type *declared) {
  if (env->_info == NULL)
    return;

  StructInitNode *si = &node->as.structInit;

  if (tokenTextEquals(&si->name, "Self"))
    typchkRecordSelfUse(env, si->nameSpan);
  else
    typchkRecordUseOfDef(env, si->nameSpan, typchkTypeNameDef(env, si->name));

  for (int i = 0; i < si->fieldCount; i++) {
    const StructInitFieldNode *field = &si->fields[i];

    // The name of `Point { x }` is also a use of the variable. It goes first,
    // as it does when the value is checked.
    if (field->value->kind == NODE_VARIABLE &&
        field->value->span.startOffset == field->nameSpan.startOffset)
      typchkRecordUse(env, field->nameSpan, field->name);

    typchkRecordFieldUse(env, field->nameSpan, declared, field->name);
  }
}

// Checks a literal against an instance of its generic struct that the
// program asked for, such as `let b: Box[f64] = Box { value: 1 }`. Each field
// is checked against the instance's field type, so a plain `1` can be an f64.
static bool typchkCheckGenericStructInit(TypeEnv *env, AstNode *node,
                                         Type *expected, Reason reason) {
  StructInitNode *si = &node->as.structInit;
  bool ok = true;

  typchkRecordStructInitUses(env, node, typeStructDeclaration(expected));

  for (int i = 0; i < si->fieldCount; i++) {
    StructInitFieldNode *field = &si->fields[i];
    if (field->name.length == 0) {
      typchkInfer(env, field->value);
      ok = false;
      continue;
    }

    Type *fieldType = typeStructFieldLookup(expected, field->name);

    if (fieldType == NULL) {
      typchkErrorAtTokenFmt(&field->name, "%s has no field '%.*s'.",
                            typeToStringUnbound(expected), field->name.length,
                            field->name.start);
      typchkInferWithoutType(env, field->value);
      ok = false;
      continue;
    }

    typchkCheckFieldAccess(env, expected, &field->name);

    Type *declaredField = typeStructFieldLookup(reason.declared, field->name);
    Reason fieldReason = typchkStructFieldReason(
        typchkReasonPart(reason, declaredField, fieldType), expected,
        &field->name, fieldType);

    if (!typchkCheckInto(env, field->value, fieldType, NULL, fieldReason))
      ok = false;
  }

  return ok;
}

// Infer the type of a struct initialization expression
// A literal of a generic struct whose type argument is never could only be made
// from a value that never finishes, so the literal is never made. This also
// keeps a `Box[never]` from being used as a `Box[i64]`.
static Type *typchkNeverIfBuiltFromNever(Type *type) {
  if (type == NULL || (type->kind != TYPE_STRUCT && type->kind != TYPE_ENUM))
    return type;

  for (int i = 0; i < typeGenerics(type)->typeArgCount; i++) {
    Type *arg = typeGenerics(type)->typeArgs[i];

    if (arg != NULL && arg->kind == TYPE_NEVER)
      return typeNever();
  }

  return type;
}

static Type *typchkInferStructInit(TypeEnv *env, AstNode *node) {
  StructInitNode *si = &node->as.structInit;

  if (si->variant != NULL)
    return typchkInferVariantInit(env, node);

  Type *declaredType;
  // Set when the literal's name is a generic alias
  Type **aliasParams = NULL;
  int aliasParamCount = 0;
  // The instance an alias stands for, such as `Box[i64]`
  Type *aliased = NULL;

  if (tokenTextEquals(&si->name, "Self")) {
    declaredType = typchkTypeEnvGetImplTargetType(env);
    if (declaredType == NULL) {
      typchkErrorSelfIsNotAStruct(env, &si->name);
      return NULL;
    }
  } else {
    // A parameter hides a struct or alias of the same name
    if (typchkIsTypeParameter(env, si->name)) {
      typchkErrorAtTokenFmt(&si->name,
                            "'%.*s' is a type parameter, not a struct.",
                            si->name.length, si->name.start);
      return NULL;
    }

    declaredType = typchkTypeEnvLookupDeclared(env, si->name);

    if (declaredType == NULL) {
      Type *target =
          typchkAliasedType(env, si->name, 0, &aliasParams, &aliasParamCount);

      if (target != NULL && !typeIsDeclared(target)) {
        typchkErrorAtTokenFmt(&si->name, "'%.*s' isn't a struct.",
                              si->name.length, si->name.start);
        return NULL;
      }

      if (target != NULL) {
        declaredType = typeDeclaration(target);
        si->structName = typchkDeclaredNameToken(declaredType, si->name.line);
        if (target->kind == TYPE_STRUCT &&
            typeGenerics(target)->typeArgCount > 0)
          aliased = target;
      }
    }
  }

  if (declaredType == NULL) {
    typchkErrorAtTokenFmt(&si->name, "Unknown struct '%.*s'.", si->name.length,
                          si->name.start);
    for (int i = 0; i < si->fieldCount; i++)
      typchkInferWithoutType(env, si->fields[i].value);
    return NULL;
  }

  if (typeIsEnum(declaredType)) {
    typchkErrorAtTokenFmt(&si->name,
                          "'%.*s' is an enum, so it has no '{ }' literal. "
                          "Write a variant with '::'.",
                          si->name.length, si->name.start);
    return NULL;
  }

  typchkRecordStructInitUses(env, node, declaredType);

  if (typchkMembersUnreliable(declaredType)) {
    for (int i = 0; i < si->fieldCount; i++) {
      typchkInfer(env, si->fields[i].value); // still walk for internal errors
    }
    // A declaration that did not parse in full can't give the literal a type
    return typchkHasBrokenTypeDecl ? typeUnknown() : declaredType;
  }

  if (aliased != NULL) {
    if (typeGenericParamCount(aliased) == 0)
      return typchkCheckGenericStructInit(env, node, aliased, NO_REASON)
                 ? aliased
                 : NULL;

    return typchkNeverIfBuiltFromNever(typchkInferGenericStructInit(
        env, node, aliased, aliasParams, aliasParamCount,
        internTokenName(si->name)));
  }

  if (typeStructIsGeneric(declaredType))
    return typchkNeverIfBuiltFromNever(typchkInferGenericStructInit(
        env, node, declaredType, typeGenerics(declaredType)->genericParams,
        typeGenerics(declaredType)->genericParamCount,
        typeStructData(declaredType)->name));

  // Missing required fields are a separate runtime-level check, not
  // this pass's concern.
  bool ok = true;
  for (int i = 0; i < si->fieldCount; i++) {
    StructInitFieldNode *field = &si->fields[i];
    if (field->name.length == 0) {
      typchkInfer(env, field->value);
      ok = false;
      continue;
    }
    Type *fieldType = typeStructFieldLookup(declaredType, field->name);
    if (fieldType == NULL) {
      typchkErrorAtTokenFmt(&field->name, "%s has no field '%.*s'.",
                            typeToStringUnbound(declaredType),
                            field->name.length, field->name.start);
      typchkInferWithoutType(env, field->value);
      ok = false;
      continue;
    }
    typchkCheckFieldAccess(env, declaredType, &field->name);

    Reason reason = typchkStructFieldReason(NO_REASON, declaredType,
                                            &field->name, fieldType);

    if (!typchkCheckInto(env, field->value, fieldType, NULL, reason))
      ok = false;
  }

  if (!ok)
    return NULL;

  return declaredType;
}

static Type *typchkInferArray(TypeEnv *env, AstNode *node) {
  ArrayNode *a = &node->as.array;
  if (a->count == 0) {
    typchkErrorAtNode(node, "Can't tell the item type of an empty literal. "
                            "Add a type, such as `let xs: [i64] = [];`.");
    return NULL;
  }

  a->isFixedSize = true;

  // Plain integer elements take the type of the first element that has a number
  // type of its own, so `[1, 2.5]` is an array of f64.
  // A variant with no values takes its type from another item, so it can't set
  // the type either.
  int typedIndex = 0;
  for (int i = 0; i < a->count; i++) {
    if (!typchkIsPlainIntegerArithmetic(a->items[i]) &&
        !typchkIsBareVariant(a->items[i])) {
      typedIndex = i;
      break;
    }
  }

  bool plainIntegerBefore = false;
  for (int i = 0; i < typedIndex; i++) {
    if (typchkIsPlainIntegerArithmetic(a->items[i]))
      plainIntegerBefore = true;
  }

  Type *elementType = typchkInfer(env, a->items[typedIndex]);
  bool ok = true;
  int firstTyped = typedIndex;
  // The items from `firstTyped` to here have been inferred
  int inferredEnd = typedIndex;
  // The types of those items, kept to check them against the item type
  Type **early = NULL;

  // An item that never finishes, or a function that never returns, doesn't say
  // what the item type is, so the next item that has a type of its own does
  if (elementType != NULL && typchkIsNeverLike(elementType)) {
    early = (Type **)calloc((size_t)a->count, sizeof(Type *));
    early[typedIndex] = elementType;

    for (int i = typedIndex + 1; i < a->count; i++) {
      if (typchkIsPlainIntegerArithmetic(a->items[i]))
        continue;

      Type *itemType = typchkInfer(env, a->items[i]);
      inferredEnd = i;
      early[i] = itemType;

      if (itemType == NULL || !typchkIsNeverLike(itemType)) {
        elementType = itemType;
        typedIndex = i;
        break;
      }

      if (elementType->kind == TYPE_NEVER)
        elementType = itemType;
    }

    // Plain integers left over are i64
    if (elementType != NULL && elementType->kind == TYPE_NEVER &&
        a->count > inferredEnd - firstTyped + 1)
      elementType = typeNumber(NUMBER_KIND_I64);
  }

  // Plain integers can't take a type that isn't a number, so the first of
  // them sets the type, and the other item is the one that differs
  int mismatched = -1;

  if (elementType != NULL && plainIntegerBefore && !typeIsNumber(elementType)) {
    mismatched = typedIndex;
    Type *i64 = typeNumber(NUMBER_KIND_I64);
    typchkErrorMismatch(a->items[mismatched], NO_REASON, i64, elementType,
                        "Expected %s, got %s.", typchkMismatchName(i64),
                        typchkMismatchName(elementType));
    typedIndex = 0;
    elementType = typchkInfer(env, a->items[typedIndex]);
    ok = false;
  }

  for (int i = 0; i < a->count; i++) {
    if (i == typedIndex || i == mismatched ||
        (i >= firstTyped && i <= inferredEnd))
      continue;
    if (elementType != NULL) {
      if (!typchkCheckInto(env, a->items[i], elementType, NULL, NO_REASON))
        ok = false;
    } else {
      typchkInfer(env, a->items[i]); // still walk for internal errors
    }
  }

  // The functions that never return still have to fit the item type
  for (int i = firstTyped;
       early != NULL && elementType != NULL && ok && i <= inferredEnd; i++) {
    if (early[i] == NULL || early[i]->kind != TYPE_FN ||
        typeJoin(elementType, early[i]) == elementType)
      continue;

    typchkErrorMismatch(a->items[i], NO_REASON, elementType, early[i],
                        "Expected %s, got %s.", typchkMismatchName(elementType),
                        typchkMismatchName(early[i]));
    ok = false;
  }

  free(early);

  if (!ok)
    return NULL;

  // Items that all never finish mean the array is never made
  if (elementType != NULL && elementType->kind == TYPE_NEVER)
    return typeNever();

  return typeArray(elementType, a->count);
}

// Whether a call's callee is declared to return never. Unlike the flag on the
// call, this can be asked before the call has been typed. A callee that can't
// be typed from here is not taken as never, and the call is judged by its flag
// once it has been typed.
static bool typchkCalleeReturnsNever(TypeEnv *env, AstNode *call) {
  AstNode *callee = call->as.call.callee;
  Type *calleeType = NULL;

  if (callee->kind == NODE_VARIABLE) {
    Token *name = &callee->as.variable.name;

    calleeType = typchkTypeEnvLookup(env, *name);

    if (calleeType == NULL)
      calleeType = typchkTypeEnvLookupFunction(env, *name);
  } else if (callee->kind == NODE_GET) {
    Reason member = env->_member;

    calleeType = typchkPeek(env, callee);

    env->_member = member;
  }

  return calleeType != NULL && calleeType->kind == TYPE_FN &&
         calleeType->as.function.returnType != NULL &&
         calleeType->as.function.returnType->kind == TYPE_NEVER;
}

// Whether a statement or expression is a call to a function that never
// finishes
static bool typchkCallNeverFinishes(TypeEnv *env, AstNode *node) {
  if (node != NULL && node->kind == NODE_EXPR_STMT)
    node = node->as.exprStmt.expr;

  if (node == NULL || node->kind != NODE_CALL)
    return false;

  return node->as.call.neverReturns || typchkCalleeReturnsNever(env, node);
}

// Whether a node always jumps e.g. return, break, continue, or calls a function
// that never finishes
//
// This means any statement in a block or it's optional implicit value, both
// branches of if
static bool typchkAlwaysJumps(TypeEnv *env, AstNode *node);

static bool typchkBlockAlwaysJumps(TypeEnv *env, BlockNode *block) {
  for (int i = 0; i < block->count; i++) {
    if (typchkAlwaysJumps(env, block->stmts[i]))
      return true;
  }

  return typchkAlwaysJumps(env, block->value);
}

static bool typchkAlwaysJumps(TypeEnv *env, AstNode *node) {
  if (node == NULL)
    return false;

  switch (node->kind) {
  case NODE_RETURN:
  case NODE_BREAK:
  case NODE_CONTINUE:
    return true;

  case NODE_EXPR_STMT:
  case NODE_CALL:
    return typchkCallNeverFinishes(env, node);

  case NODE_BLOCK:
    return typchkBlockAlwaysJumps(env, &node->as.block);

  case NODE_IF: {
    IfNode *if_ = &node->as.if_;
    return typchkAlwaysJumps(env, if_->thenBranch) &&
           typchkAlwaysJumps(env, if_->elseBranch);
  }

  case NODE_MATCH: {
    for (int i = 0; i < node->as.match_.armCount; i++) {
      if (!typchkAlwaysJumps(env, node->as.match_.arms[i].body))
        return false;
    }
    return true;
  }

  default:
    return false;
  }
}

// Infer the type of an if expression. A diverging branch doesn't affect it.
// An `if` without `else` has type unit, so its branch can't give any other
// value, whether or not the `if` is used
static Type *typchkInferIfWithoutElse(TypeEnv *env, AstNode *node) {
  IfNode *i = &node->as.if_;

  if (typchkAlwaysJumps(env, i->thenBranch)) {
    typchkCheckStmt(env, i->thenBranch);
    return typeUnit();
  }

  Type *thenType = typchkInfer(env, i->thenBranch);

  if (thenType == NULL)
    return NULL;

  // A call in the branch can only be known to never finish once it is typed
  if (typchkAlwaysJumps(env, i->thenBranch) || thenType->kind == TYPE_NEVER ||
      thenType->kind == TYPE_UNIT)
    return typeUnit();

  typchkErrorAtNodeFmt(node,
                       "An 'if' without 'else' is unit, but its branch gives "
                       "%s. Add an 'else', or discard the value with ';'.",
                       typchkMismatchName(thenType));
  return NULL;
}

static Type *typchkInferIf(TypeEnv *env, AstNode *node) {
  IfNode *i = &node->as.if_;
  Type *hint = env->_branchExpected;
  env->_branchExpected = NULL;

  typchkCheck(env, i->condition,
              typeBool()); // reported if wrong; still proceed

  if (i->elseBranch == NULL)
    return typchkInferIfWithoutElse(env, node);

  bool thenIsNeverType = typchkAlwaysJumps(env, i->thenBranch);
  bool elseIsNeverType = typchkAlwaysJumps(env, i->elseBranch);

  Type *thenType = NULL;
  Type *elseType = NULL;

  // With no expected type, a branch that ends in a variant with no values takes
  // its type from the other branch, so it is typed last.
  bool thenIsBare = hint == NULL && !thenIsNeverType &&
                    typchkEndsInBareVariant(i->thenBranch);
  bool elseIsBare = hint == NULL && !elseIsNeverType &&
                    typchkEndsInBareVariant(i->elseBranch);

  if (thenIsNeverType)
    typchkCheckStmt(env, i->thenBranch);
  else if (!thenIsBare)
    thenType = typchkInferHinted(env, i->thenBranch, hint);

  if (elseIsNeverType)
    typchkCheckStmt(env, i->elseBranch);
  else if (!elseIsBare)
    elseType = typchkInferHinted(env, i->elseBranch, hint);

  if (thenIsBare) {
    bool elseGaveType = elseType != NULL && elseType->kind != TYPE_NEVER;
    thenType =
        typchkInferHinted(env, i->thenBranch, elseGaveType ? elseType : NULL);
  }

  if (elseIsBare)
    elseType = typchkInferHinted(
        env, i->elseBranch,
        thenType != NULL && thenType->kind != TYPE_NEVER ? thenType : NULL);

  // A call in a branch can only be known to never finish once it is typed
  thenIsNeverType = thenIsNeverType || typchkAlwaysJumps(env, i->thenBranch);
  elseIsNeverType = elseIsNeverType || typchkAlwaysJumps(env, i->elseBranch);

  if ((!thenIsNeverType && thenType == NULL) ||
      (!elseIsNeverType && elseType == NULL))
    return NULL;

  if (thenIsNeverType && elseIsNeverType)
    return typeNever();
  if (thenIsNeverType)
    return elseType;
  if (elseIsNeverType)
    return thenType;

  // A branch that never finishes has no effect on the type, like one that
  // leaves with a jump
  if (thenType->kind == TYPE_NEVER && elseType->kind == TYPE_NEVER)
    return typeNever();
  if (thenType->kind == TYPE_NEVER)
    return elseType;
  if (elseType->kind == TYPE_NEVER)
    return thenType;

  if (!typchkPairNumberType(env, i->thenBranch, &thenType, elseType) ||
      !typchkPairNumberType(env, i->elseBranch, &elseType, thenType))
    return NULL;

  Type *joined = typeJoin(thenType, elseType);

  if (joined == NULL) {
    typchkErrorAtNodeFmt(node,
                         "if/else branches must produce the same type, got %s "
                         "and %s.",
                         typeToStringUnbound(thenType),
                         typeToStringUnbound(elseType));
    return NULL;
  }

  return joined;
}

static const char *typchkWithArticle(const char *name) {
  bool anArticle = strchr("aeio", name[0]) != NULL ||
                   ((name[0] == 'f') && name[1] >= '0' && name[1] <= '9');

  return typchkFormat("%s %s", anArticle ? "an" : "a", name);
}

// Checks a literal in an arm's pattern against the type of the part it fits. A
// literal of another kind of value says so by what the pattern is.
static void typchkCheckLiteralPattern(TypeEnv *env, AstNode *pattern,
                                      Type *type) {
  AstNode *value = pattern->as.patternLiteral.value;

  if (type == NULL)
    return;

  // A value that never finishes can be matched against any literal
  if (type->kind == TYPE_NEVER) {
    typchkInfer(env, value);
    return;
  }

  AstNode *literal =
      value->kind == NODE_UNARY ? value->as.unary.operand : value;
  const char *kind = NULL;

  if (literal->kind == NODE_LITERAL) {
    LiteralKind literalKind = literal->as.literal.kind;

    if (literalKind == LITERAL_BOOL && type->kind != TYPE_BOOL)
      kind = "bool";
    else if (literalKind == LITERAL_STRING && type->kind != TYPE_STRING)
      kind = "string";
    else if (literalKind == LITERAL_NUMBER && !typeIsNumber(type))
      kind = "number";
  }

  if (kind == NULL) {
    typchkCheck(env, value, type);
    return;
  }

  typchkErrorAtNodeFmt(
      pattern, "This pattern is %s, but the value it is matched against is %s.",
      typchkWithArticle(kind), typchkWithArticle(typeToStringUnbound(type)));
}

// Writes how a pattern for a variant that holds values is written, such as
// `Shape::Color(_, _, _)` or `Shape::Rect { width, height }`
static void typchkWriteVariantPatternShape(StrBuf *sb, Type *enumType,
                                           const Token *name,
                                           const VariantValues *values) {
  sb_appendf(sb, "%s::%.*s%s", typeToStringUnbound(enumType), name->length,
             name->start, values->names != NULL ? " { " : "(");

  for (int i = 0; i < values->count; i++) {
    if (i > 0)
      sb_append(sb, ", ");

    if (values->names != NULL) {
      Token valueName = internedNameToToken(values->names[i]);
      sb_appendf(sb, "%.*s", valueName.length, valueName.start);
    } else {
      sb_append(sb, "_");
    }
  }

  sb_append(sb, values->names != NULL ? " }" : ")");
}

// Reports a pattern that doesn't have the values or brackets of the variant,
// and shows how the pattern is written
static void typchkReportVariantPatternShape(Type *enumType, const Token *name,
                                            const VariantValues *values,
                                            const char *problem) {
  StrBuf shape;
  sb_init(&shape);
  typchkWriteVariantPatternShape(&shape, enumType, name, values);
  typchkErrorAtTokenFmt((Token *)name, "%s Match it as '%s'.", problem,
                        shape.data);
  sb_free(&shape);
}

// Checks the patterns for the values of a variant, and finds which declared
// value each one takes
static void typchkCheckVariantPatternValues(TypeEnv *env, AstNode *pattern,
                                            Type *enumType,
                                            const VariantValues *values) {
  PatternVariantNode *pv = &pattern->as.patternVariant;
  Token *name = &pv->variant->as.variant.name;

  if (pv->itemCount == 0) {
    typchkReportVariantPatternShape(enumType, name, values,
                                    typchkFormat("Variant '%.*s' holds values.",
                                                 name->length, name->start));
    return;
  }

  if (pv->isNamed != (values->names != NULL)) {
    typchkReportVariantPatternShape(
        enumType, name, values,
        typchkFormat("Variant '%.*s' holds %s values.", name->length,
                     name->start, values->names != NULL ? "named" : "unnamed"));
    typchkDeclarePatternUnknown(env, pattern);
    return;
  }

  if (!pv->isNamed && pv->itemCount != values->count) {
    typchkReportVariantPatternShape(
        enumType, name, values,
        typchkFormat("Variant '%.*s' holds %d %s, but this pattern has %d.",
                     name->length, name->start, values->count,
                     values->count == 1 ? "value" : "values", pv->itemCount));
    typchkDeclarePatternUnknown(env, pattern);
    return;
  }

  if (pv->positions == NULL)
    pv->positions = (int *)astAllocRaw((size_t)pv->itemCount * sizeof(int));

  bool *listed = (bool *)calloc((size_t)values->count, sizeof(bool));

  for (int i = 0; i < pv->itemCount; i++) {
    int position = pv->isNamed ? -1 : i;

    for (int j = 0; j < values->count && pv->isNamed && position < 0; j++) {
      if (internedNameEqualsToken(values->names[j], pv->itemNames[i]))
        position = j;
    }

    pv->positions[i] = position;

    if (position < 0) {
      StrBuf names;
      sb_init(&names);
      typchkAppendValueNames(&names, values);
      typchkErrorAtTokenFmt(&pv->itemNames[i],
                            "Variant '%.*s' has no value '%.*s'. Its values "
                            "are %s.",
                            name->length, name->start, pv->itemNames[i].length,
                            pv->itemNames[i].start, names.data);
      sb_free(&names);
      typchkDeclarePatternUnknown(env, pv->items[i]);
      continue;
    }

    listed[position] = true;

    if (pv->isNamed && values->defs != NULL)
      typchkRecordUseOfDef(env, pv->itemNameSpans[i], values->defs[position]);

    typchkCheckPattern(env, pv->items[i], values->types[position]);
  }

  StrBuf missingNames;
  sb_init(&missingNames);
  int missingCount = 0;

  for (int i = 0; pv->isNamed && i < values->count; i++) {
    if (listed[i])
      continue;

    Token valueName = internedNameToToken(values->names[i]);

    if (missingCount > 0)
      sb_append(&missingNames, " and ");

    sb_appendf(&missingNames, "'%.*s'", valueName.length, valueName.start);
    missingCount++;
  }

  if (missingCount > 0 && !pattern->broken)
    typchkErrorAtNodeFmt(
        pattern, "The pattern for %s::%.*s doesn't list the value%s %s.",
        typeToStringUnbound(enumType), name->length, name->start,
        missingCount == 1 ? "" : "s", missingNames.data);

  sb_free(&missingNames);
  free(listed);
}

// Checks a variant pattern. The variant has to be one of the enum that the
// matched part has, and the pattern has to list the values of the variant.
static void typchkCheckVariantPattern(TypeEnv *env, AstNode *pattern,
                                      Type *type) {
  PatternVariantNode *pv = &pattern->as.patternVariant;
  Type *enumType = typchkInferVariant(env, pv->variant);

  if (enumType == NULL) {
    typchkDeclarePatternUnknown(env, pattern);
    return;
  }

  // The matched value may be an instance such as Option[i64] of the enum
  if (type != NULL && type->kind == TYPE_ENUM &&
      typeDeclaration(type) == enumType)
    enumType = type;

  // A value that never finishes can be matched against any variant
  if (type != NULL && type->kind != TYPE_NEVER && !typesEqual(enumType, type)) {
    typchkErrorAtNodeFmt(
        pattern,
        "This pattern is %s, but the value it is matched against is %s.",
        typchkWithArticle(typeToStringUnbound(enumType)),
        typchkWithArticle(typeToStringUnbound(type)));
    typchkDeclarePatternUnknown(env, pattern);
    return;
  }

  Token *name = &pv->variant->as.variant.name;
  const VariantValues *values = typeEnumVariantValues(enumType, *name);

  if (values == NULL) {
    if (pv->itemCount > 0) {
      typchkErrorAtTokenFmt(name,
                            "Variant '%.*s' holds no values, so its pattern "
                            "has no brackets.",
                            name->length, name->start);
      typchkDeclarePatternUnknown(env, pattern);
    }

    return;
  }

  typchkCheckVariantPatternValues(env, pattern, enumType, values);
}

// The pattern for an arm that takes one literal value. Returns false when the
// literal doesn't have the type of the matched value, which is already
// reported.
static bool typchkMatchLiteralPattern(AstNode *pattern, Type *valueType,
                                      MatchPattern *out) {
  AstNode *value = pattern->as.patternLiteral.value;
  bool negated = false;

  if (value->kind == NODE_UNARY) {
    negated = true;
    value = value->as.unary.operand;
  }

  if (value->kind != NODE_LITERAL)
    return false;

  LiteralNode *literal = &value->as.literal;

  switch (literal->kind) {
  case LITERAL_BOOL:
    if (valueType->kind != TYPE_BOOL)
      return false;

    out->kind = MATCH_PATTERN_BOOL;
    out->boolean = literal->as.boolean;
    return true;
  case LITERAL_STRING:
    if (valueType->kind != TYPE_STRING)
      return false;

    out->kind = MATCH_PATTERN_VALUE;
    out->value.kind = MATCH_VALUE_STRING;
    out->value.as.string.chars = literal->as.string.chars;
    out->value.as.string.length = literal->as.string.length;
    return true;
  case LITERAL_NUMBER: {
    if (!typeIsNumber(valueType) || literal->as.number.literalIsPlainInteger ||
        literal->as.number.kind != valueType->as.number.kind)
      return false;

    out->kind = MATCH_PATTERN_VALUE;

    if (numberKindInfo(literal->as.number.kind)->isFloat) {
      out->value.kind = MATCH_VALUE_FLOAT;
      out->value.as.floating =
          negated ? -literal->as.number.as.f64 : literal->as.number.as.f64;
    } else {
      out->value.kind = MATCH_VALUE_INTEGER;
      out->value.as.integer =
          negated ? 0 - literal->as.number.as.u64 : literal->as.number.as.u64;
    }

    return true;
  }
  default:
    return false;
  }
}

// Memory that the check of one match allocates, freed together
#define TYPCHK_MATCH_BUILDING_MAX 16

typedef struct {
  void **blocks;
  int count;
  int capacity;
  // The structs whose shape is being built, so a struct that holds a list of
  // itself refers back to its own shape
  Type *building[TYPCHK_MATCH_BUILDING_MAX];
  MatchShape *buildingShapes[TYPCHK_MATCH_BUILDING_MAX];
  int buildingCount;
} MatchScratch;

static void *typchkScratchAlloc(MatchScratch *scratch, size_t count,
                                size_t size) {
  if (scratch->count == scratch->capacity) {
    scratch->capacity = scratch->capacity == 0 ? 16 : scratch->capacity * 2;
    scratch->blocks = (void **)realloc(
        scratch->blocks, (size_t)scratch->capacity * sizeof(void *));
  }

  void *block = calloc(count == 0 ? 1 : count, size);
  scratch->blocks[scratch->count++] = block;
  return block;
}

static void typchkScratchFree(MatchScratch *scratch) {
  for (int i = 0; i < scratch->count; i++)
    free(scratch->blocks[i]);

  free(scratch->blocks);
}

static Token typchkNameToken(InternedName name) {
  Token token = {0};

  token.type = TOKEN_IDENTIFIER;
  token.start = internedNameChars(name);
  token.length = name.length;
  return token;
}

// Arrays with more items than this are not checked item by item
#define TYPCHK_MATCH_ARRAY_ITEMS_MAX 32

// An array of known length is checked item by item, as a tuple is. A list, or
// an array whose length is only known when the program runs, has too many
// lengths to list.
static bool typchkArrayIsProduct(const Type *type) {
  return type->kind == TYPE_ARRAY && type->as.array.lengthParam == NULL &&
         type->as.array.length <= TYPCHK_MATCH_ARRAY_ITEMS_MAX;
}

// The shape of a value of this type for the check, or NULL when it can't be
// described
static const MatchShape *typchkMatchShape(Type *type, MatchScratch *scratch);

// The shape of an enum whose variants hold values. A variant that holds its
// own enum refers back to the shape being built.
static const MatchShape *typchkMatchEnumShape(Type *type,
                                              MatchScratch *scratch) {
  int count = typeEnumData(type)->variantCount;
  MatchShape *shape =
      (MatchShape *)typchkScratchAlloc(scratch, 1, sizeof(MatchShape));
  int *counts = (int *)typchkScratchAlloc(scratch, (size_t)count, sizeof(int));
  const MatchShape *const **variantFields =
      (const MatchShape *const **)typchkScratchAlloc(
          scratch, (size_t)count, sizeof(const MatchShape *const *));
  bool supported = true;

  scratch->building[scratch->buildingCount] = type;
  scratch->buildingShapes[scratch->buildingCount++] = shape;

  for (int i = 0; i < count && supported; i++) {
    const VariantValues *values = typeEnumVariantValuesAt(type, i);
    const MatchShape **parts = (const MatchShape **)typchkScratchAlloc(
        scratch, (size_t)values->count, sizeof(const MatchShape *));

    counts[i] = values->count;
    variantFields[i] = parts;

    for (int j = 0; j < values->count && supported; j++) {
      parts[j] = values->types[j] == NULL
                     ? NULL
                     : typchkMatchShape(values->types[j], scratch);
      supported = parts[j] != NULL;
    }
  }

  scratch->buildingCount--;

  if (!supported)
    return NULL;

  shape->kind = MATCH_SHAPE_VARIANTS;
  shape->variantCount = count;
  shape->variantFieldCounts = counts;
  shape->variantFields = variantFields;
  return shape;
}

static const MatchShape *typchkMatchShape(Type *type, MatchScratch *scratch) {
  static const MatchShape boolShape = {.kind = MATCH_SHAPE_BOOL};
  static const MatchShape openShape = {.kind = MATCH_SHAPE_OPEN};

  // A part whose type was never worked out
  if (type == NULL)
    return NULL;

  if (type->kind == TYPE_BOOL)
    return &boolShape;

  if (type->kind == TYPE_STRUCT || typeEnumHasValues(type)) {
    for (int i = 0; i < scratch->buildingCount; i++) {
      if (typesEqual(scratch->building[i], type))
        return scratch->buildingShapes[i];
    }

    if (scratch->buildingCount == TYPCHK_MATCH_BUILDING_MAX)
      return NULL;
  }

  if (typeEnumHasValues(type))
    return typchkMatchEnumShape(type, scratch);

  if (typeIsEnum(type)) {
    MatchShape *variants =
        (MatchShape *)typchkScratchAlloc(scratch, 1, sizeof(MatchShape));

    variants->kind = MATCH_SHAPE_VARIANTS;
    variants->variantCount = typeEnumData(type)->variantCount;
    return variants;
  }

  int count = 0;
  Type **partTypes = NULL;

  if (type->kind == TYPE_TUPLE) {
    count = type->as.tuple.count;
    partTypes = type->as.tuple.itemTypes;
  } else if (typchkArrayIsProduct(type)) {
    count = type->as.array.length;
    partTypes =
        (Type **)typchkScratchAlloc(scratch, (size_t)count, sizeof(Type *));

    for (int i = 0; i < count; i++)
      partTypes[i] = type->as.array.elementType;
  } else if (type->kind == TYPE_STRUCT) {
    Type *declaration = typeStructDeclaration(type);

    if (typchkMembersUnreliable(type))
      return NULL;

    count = typeStructData(declaration)->fieldCount;
    partTypes =
        (Type **)typchkScratchAlloc(scratch, (size_t)count, sizeof(Type *));

    for (int i = 0; i < count; i++) {
      Token name = typchkNameToken(typeStructData(declaration)->fields[i].name);

      partTypes[i] = typeStructFieldLookup(type, name);

      if (partTypes[i] == NULL)
        return NULL;
    }
  } else if (type->kind == TYPE_LIST) {
    count = 1;
    partTypes = (Type **)typchkScratchAlloc(scratch, 1, sizeof(Type *));
    partTypes[0] = type->as.list.elementType;
  } else {
    return &openShape;
  }

  MatchShape *shape =
      (MatchShape *)typchkScratchAlloc(scratch, 1, sizeof(MatchShape));
  const MatchShape **fields = (const MatchShape **)typchkScratchAlloc(
      scratch, (size_t)count, sizeof(const MatchShape *));
  bool isStruct = type->kind == TYPE_STRUCT;

  if (isStruct) {
    scratch->building[scratch->buildingCount] = type;
    scratch->buildingShapes[scratch->buildingCount++] = shape;
  }

  for (int i = 0; i < count; i++) {
    fields[i] = typchkMatchShape(partTypes[i], scratch);

    if (fields[i] == NULL) {
      if (isStruct)
        scratch->buildingCount--;

      return NULL;
    }
  }

  if (isStruct)
    scratch->buildingCount--;

  shape->kind =
      type->kind == TYPE_LIST ? MATCH_SHAPE_LIST : MATCH_SHAPE_PRODUCT;
  shape->fieldCount = count;
  shape->fields = fields;
  return shape;
}

// Builds the pattern of the check for `pattern`, which has been checked
// against `type`. False when the check can't describe it.
static bool typchkBuildMatchPattern(AstNode *pattern, Type *type,
                                    MatchScratch *scratch, MatchPattern *out) {
  switch (pattern->kind) {
  case NODE_PATTERN_NAME:
  case NODE_PATTERN_WILDCARD:
    out->kind = MATCH_PATTERN_WILDCARD;
    return true;
  case NODE_PATTERN_LITERAL:
    return typchkMatchLiteralPattern(pattern, type, out);
  case NODE_PATTERN_VARIANT: {
    PatternVariantNode *pv = &pattern->as.patternVariant;
    Token name = pv->variant->as.variant.name;

    if (!typeIsEnum(type))
      return false;

    for (int i = 0; i < typeEnumData(type)->variantCount; i++) {
      if (!internedNameEqualsToken(typeEnumData(type)->variants[i], name))
        continue;

      out->kind = MATCH_PATTERN_VARIANT;
      out->variant = i;

      if (!typeEnumHasValues(type))
        return pv->itemCount == 0;

      const VariantValues *values = typeEnumVariantValuesAt(type, i);

      if (values->count != pv->itemCount || pv->positions == NULL) {
        // A variant that holds no values has no brackets
        return values->count == 0 && pv->itemCount == 0;
      }

      MatchPattern *parts = (MatchPattern *)typchkScratchAlloc(
          scratch, (size_t)values->count, sizeof(MatchPattern));
      const MatchPattern **pointers = (const MatchPattern **)typchkScratchAlloc(
          scratch, (size_t)values->count, sizeof(const MatchPattern *));
      bool *built = (bool *)typchkScratchAlloc(scratch, (size_t)values->count,
                                               sizeof(bool));

      for (int j = 0; j < values->count; j++)
        pointers[j] = &parts[j];

      for (int j = 0; j < pv->itemCount; j++) {
        int position = pv->positions[j];

        if (position < 0 || position >= values->count ||
            values->types[position] == NULL ||
            !typchkBuildMatchPattern(pv->items[j], values->types[position],
                                     scratch, &parts[position]))
          return false;

        built[position] = true;
      }

      for (int j = 0; j < values->count; j++) {
        if (!built[j])
          return false;
      }

      out->fieldCount = values->count;
      out->fields = pointers;
      return true;
    }

    return false;
  }
  case NODE_PATTERN_TUPLE: {
    PatternTupleNode *pt = &pattern->as.patternTuple;

    if (type->kind != TYPE_TUPLE || type->as.tuple.count != pt->count)
      return false;

    MatchPattern *parts = (MatchPattern *)typchkScratchAlloc(
        scratch, (size_t)pt->count, sizeof(MatchPattern));
    const MatchPattern **pointers = (const MatchPattern **)typchkScratchAlloc(
        scratch, (size_t)pt->count, sizeof(const MatchPattern *));

    for (int i = 0; i < pt->count; i++) {
      pointers[i] = &parts[i];

      if (!typchkBuildMatchPattern(pt->items[i], type->as.tuple.itemTypes[i],
                                   scratch, &parts[i]))
        return false;
    }

    out->kind = MATCH_PATTERN_PRODUCT;
    out->fieldCount = pt->count;
    out->fields = pointers;
    return true;
  }
  case NODE_PATTERN_ARRAY: {
    PatternArrayNode *pa = &pattern->as.patternArray;

    if (type->kind != TYPE_LIST && type->kind != TYPE_ARRAY)
      return false;

    // `[..]` fits every list and array
    if (pa->hasRest && pa->count == 0) {
      out->kind = MATCH_PATTERN_WILDCARD;
      return true;
    }

    if (type->kind == TYPE_LIST) {
      MatchPattern *parts = (MatchPattern *)typchkScratchAlloc(
          scratch, (size_t)pa->count, sizeof(MatchPattern));
      const MatchPattern **pointers = (const MatchPattern **)typchkScratchAlloc(
          scratch, (size_t)pa->count, sizeof(const MatchPattern *));

      for (int i = 0; i < pa->count; i++) {
        pointers[i] = &parts[i];

        if (!typchkBuildMatchPattern(pa->items[i], type->as.list.elementType,
                                     scratch, &parts[i]))
          return false;
      }

      out->kind = MATCH_PATTERN_LIST;
      out->fieldCount = pa->count;
      out->hasRest = pa->hasRest;
      out->fields = pointers;
      return true;
    }

    if (!typchkArrayIsProduct(type)) {
      out->kind = MATCH_PATTERN_VALUE;
      out->value.kind = MATCH_VALUE_IDENTITY;
      out->value.as.identity = pattern;
      return true;
    }

    int count = type->as.array.length;

    if (pa->count > count)
      return false;

    MatchPattern *parts = (MatchPattern *)typchkScratchAlloc(
        scratch, (size_t)count, sizeof(MatchPattern));
    const MatchPattern **pointers = (const MatchPattern **)typchkScratchAlloc(
        scratch, (size_t)count, sizeof(const MatchPattern *));

    for (int i = 0; i < count; i++) {
      pointers[i] = &parts[i];
      parts[i].kind = MATCH_PATTERN_WILDCARD;

      if (i < pa->count &&
          !typchkBuildMatchPattern(pa->items[i], type->as.array.elementType,
                                   scratch, &parts[i]))
        return false;
    }

    out->kind = MATCH_PATTERN_PRODUCT;
    out->fieldCount = count;
    out->fields = pointers;
    return true;
  }
  case NODE_PATTERN_STRUCT: {
    PatternStructNode *ps = &pattern->as.patternStruct;

    if (type->kind != TYPE_STRUCT || typchkMembersUnreliable(type))
      return false;

    Type *declaration = typeStructDeclaration(type);
    int count = typeStructData(declaration)->fieldCount;
    MatchPattern *parts = (MatchPattern *)typchkScratchAlloc(
        scratch, (size_t)count, sizeof(MatchPattern));
    const MatchPattern **pointers = (const MatchPattern **)typchkScratchAlloc(
        scratch, (size_t)count, sizeof(const MatchPattern *));

    for (int i = 0; i < count; i++) {
      InternedName field = typeStructData(declaration)->fields[i].name;
      AstNode *fieldPattern = NULL;

      for (int j = 0; j < ps->fieldCount; j++) {
        if (ps->fields[j].name.length == field.length &&
            memcmp(ps->fields[j].name.start, internedNameChars(field),
                   (size_t)field.length) == 0)
          fieldPattern = ps->fields[j].pattern;
      }

      Type *fieldType = typeStructFieldLookup(type, typchkNameToken(field));

      if (fieldPattern == NULL || fieldType == NULL)
        return false;

      pointers[i] = &parts[i];

      if (!typchkBuildMatchPattern(fieldPattern, fieldType, scratch, &parts[i]))
        return false;
    }

    out->kind = MATCH_PATTERN_PRODUCT;
    out->fieldCount = count;
    out->fields = pointers;
    return true;
  }
  default:
    return false;
  }
}

// True when every part of a missing value is one that the arms don't name
static bool typchkWitnessNamesNothing(const MatchWitness *witness) {
  if (witness->kind == MATCH_WITNESS_ANY)
    return true;

  // A list is always missing a length
  if (witness->kind == MATCH_WITNESS_BOOL ||
      witness->kind == MATCH_WITNESS_VARIANT ||
      witness->kind == MATCH_WITNESS_LIST)
    return false;

  for (int i = 0; i < witness->fieldCount; i++) {
    if (!typchkWitnessNamesNothing(witness->fields[i]))
      return false;
  }

  return true;
}

// Writes a missing value as a pattern would, with `_` for a part that no arm
// names. A message names the type of a variant in full, as in
// `Option[i64]::None`, which is not how a pattern is written.
static void typchkWriteWitness(StrBuf *sb, Type *type,
                               const MatchWitness *witness, bool isPattern) {
  if (witness->kind == MATCH_WITNESS_ANY) {
    sb_append(sb, "_");
  } else if (witness->kind == MATCH_WITNESS_BOOL) {
    sb_append(sb, witness->boolean ? "true" : "false");
  } else if (witness->kind == MATCH_WITNESS_VARIANT) {
    InternedName variant = typeEnumData(type)->variants[witness->variant];

    InternedName name = typeDeclaredName(type);

    if (isPattern)
      sb_appendf(sb, "%.*s", name.length, internedNameChars(name));
    else
      sb_append(sb, typeToStringUnbound(type));

    sb_appendf(sb, "::%.*s", variant.length, internedNameChars(variant));

    if (witness->fieldCount > 0) {
      const VariantValues *values =
          typeEnumVariantValuesAt(type, witness->variant);

      sb_append(sb, values->names != NULL ? " { " : "(");

      for (int i = 0; i < witness->fieldCount; i++) {
        if (i > 0)
          sb_append(sb, ", ");

        if (values->names != NULL) {
          Token valueName = internedNameToToken(values->names[i]);
          sb_appendf(sb, "%.*s: ", valueName.length, valueName.start);
        }

        typchkWriteWitness(sb, values->types[i], witness->fields[i], isPattern);
      }

      sb_append(sb, values->names != NULL ? " }" : ")");
    }
  } else if (type->kind == TYPE_TUPLE) {
    sb_append(sb, "(");

    for (int i = 0; i < witness->fieldCount; i++) {
      if (i > 0)
        sb_append(sb, ", ");

      typchkWriteWitness(sb, type->as.tuple.itemTypes[i], witness->fields[i],
                         isPattern);
    }

    sb_append(sb, witness->fieldCount == 1 ? ",)" : ")");
  } else if (type->kind == TYPE_ARRAY || type->kind == TYPE_LIST) {
    Type *elementType = type->kind == TYPE_LIST ? type->as.list.elementType
                                                : type->as.array.elementType;

    sb_append(sb, "[");

    for (int i = 0; i < witness->fieldCount; i++) {
      if (i > 0)
        sb_append(sb, ", ");

      typchkWriteWitness(sb, elementType, witness->fields[i], isPattern);
    }

    if (witness->open)
      sb_append(sb, witness->fieldCount > 0 ? ", .." : "..");

    sb_append(sb, "]");
  } else {
    Type *declaration = typeStructDeclaration(type);

    sb_appendf(sb, "%.*s {", typeStructData(declaration)->name.length,
               internedNameChars(typeStructData(declaration)->name));

    for (int i = 0; i < witness->fieldCount; i++) {
      InternedName field = typeStructData(declaration)->fields[i].name;

      sb_appendf(sb, "%s %.*s: ", i > 0 ? "," : "", field.length,
                 internedNameChars(field));
      typchkWriteWitness(sb,
                         typeStructFieldLookup(type, typchkNameToken(field)),
                         witness->fields[i], isPattern);
    }

    sb_append(sb, " }");
  }
}

// The most missing cases that are recorded for a match
#define MAX_RECORDED_CASES 256

typedef struct {
  Type *valueType;
  InfoMatch match;
} MissingCases;

static void typchkAddMissingCase(const MatchWitness *witness, void *context) {
  MissingCases *cases = (MissingCases *)context;
  InfoMatch *match = &cases->match;
  StrBuf text;

  sb_init(&text);

  if (typchkWitnessNamesNothing(witness))
    sb_append(&text, "_");
  else
    typchkWriteWitness(&text, cases->valueType, witness, /*isPattern=*/true);

  match->missing[match->missingCount++] = text.data;
}

// Records what the match leaves out, for a tool that writes the missing arms
static void typchkRecordMissingCases(TypeEnv *env, AstNode *node,
                                     Type *valueType, const MatchShape *shape,
                                     const MatchPattern *const *patterns) {
  MissingCases cases = {.valueType = valueType, .match = {.span = node->span}};

  cases.match.missing = (char **)calloc(MAX_RECORDED_CASES, sizeof(char *));

  if (matchForEachMissing(shape, patterns, node->as.match_.armCount,
                          MAX_RECORDED_CASES, typchkAddMissingCase, &cases) &&
      cases.match.missingCount > 0)
    typeInfoAddMatch(env->_info, cases.match);
  else
    free(cases.match.missing);
}

// Reports the arms that can never run and a value that no arm takes. Nothing
// is checked when a pattern is unsupported or has the wrong type, since that
// is reported on its own. `patternOk` says which arm patterns had no error.
static void typchkCheckMatchCoverage(TypeEnv *env, AstNode *node,
                                     Type *valueType, const bool *patternOk) {
  MatchNode *m = &node->as.match_;
  // The parser reports a match with no arms, which is still recorded
  bool isEmpty = m->armCount == 0;

  if (valueType == NULL || (node->broken && !isEmpty))
    return;

  MatchScratch scratch = {0};
  const MatchShape *shape = typchkMatchShape(valueType, &scratch);
  MatchPattern *patterns = (MatchPattern *)typchkScratchAlloc(
      &scratch, (size_t)m->armCount, sizeof(MatchPattern));
  const MatchPattern **pointers = (const MatchPattern **)typchkScratchAlloc(
      &scratch, (size_t)m->armCount, sizeof(const MatchPattern *));
  bool supported = shape != NULL;

  for (int i = 0; i < m->armCount && supported; i++) {
    pointers[i] = &patterns[i];
    supported =
        patternOk[i] && typchkBuildMatchPattern(m->arms[i].pattern, valueType,
                                                &scratch, &patterns[i]);
  }

  if (supported && env->_info != NULL)
    typchkRecordMissingCases(env, node, valueType, shape, pointers);

  if (supported && !isEmpty) {
    for (int i = 0; i < m->armCount; i++) {
      if (matchArmIsUseless(shape, pointers, i))
        typchkErrorAtNode(m->arms[i].pattern,
                          "This arm can never run, because earlier arms "
                          "already cover every value it fits.");
    }

    MatchWitness *witness = matchFindMissing(shape, pointers, m->armCount);

    if (witness != NULL && typchkWitnessNamesNothing(witness)) {
      typchkErrorAtNodeFmt(node,
                           "This match doesn't cover every %s value. Add a "
                           "'_' arm.",
                           typeToStringUnbound(valueType));
    } else if (witness != NULL) {
      StrBuf missing;

      sb_init(&missing);
      typchkWriteWitness(&missing, valueType, witness, /*isPattern=*/false);
      typchkErrorAtNodeFmt(node,
                           "This match doesn't cover %s. Add an arm for it or "
                           "a '_' arm.",
                           missing.data);
      sb_free(&missing);
    }

    matchWitnessFree(witness);
  }

  typchkScratchFree(&scratch);
}

// Infer the type of a match. Each arm sees the names of its own pattern. Arms
// that leave the function or loop don't affect the type.
static Type *typchkInferMatch(TypeEnv *env, AstNode *node) {
  MatchNode *m = &node->as.match_;
  Type *hint = env->_branchExpected;
  env->_branchExpected = NULL;

  Type *valueType = typchkInfer(env, m->value);

  Type **armTypes = (Type **)calloc((size_t)m->armCount, sizeof(Type *));
  bool *patternOk = (bool *)calloc((size_t)m->armCount, sizeof(bool));
  bool known = true;
  bool anyNever = false;
  int anchor = -1;

  // With no expected type, an arm that ends in a variant with no values takes
  // its type from another arm, so those arms are typed last.
  for (int pass = 0; pass < 2; pass++) {
    for (int i = 0; i < m->armCount; i++) {
      AstNode *body = m->arms[i].body;
      bool isBare = hint == NULL && typchkEndsInBareVariant(body);

      if (isBare != (pass == 1))
        continue;

      Type *armHint = hint;

      for (int j = 0; pass == 1 && j < m->armCount; j++) {
        if (armTypes[j] != NULL) {
          armHint = armTypes[j];
          break;
        }
      }

      bool hadErrorBefore = hadError;

      Span armSpan = m->arms[i].pattern->span;
      env->_patternVisibleFrom = armSpan.endOffset;
      armSpan.endOffset = body->span.endOffset;
      armSpan.endLine = body->span.endLine;
      armSpan.endColumn = body->span.endColumn;

      typchkBeginScopeAt(env, armSpan);
      hadError = false;
      typchkCheckPattern(env, m->arms[i].pattern, valueType);
      patternOk[i] = !hadError;
      hadError = hadErrorBefore || hadError;

      if (typchkAlwaysJumps(env, body)) {
        typchkCheckStmt(env, body);
        anyNever = true;
      } else {
        armTypes[i] = typchkInferHinted(env, body, armHint);

        if (typchkAlwaysJumps(env, body)) {
          // A call in the arm can only be known to never finish once it is
          // typed
          armTypes[i] = NULL;
          anyNever = true;
        } else if (armTypes[i] == NULL) {
          known = false;
        } else if (armTypes[i]->kind == TYPE_NEVER) {
          // An arm that never finishes has no effect on the type
          armTypes[i] = NULL;
          anyNever = true;
        } else if (anchor < 0 ||
                   (typchkHasPlainIntegerSource(m->arms[anchor].body) &&
                    !typchkHasPlainIntegerSource(body)))
          anchor = i;
      }

      typchkTypeEnvEndScope(env);
    }
  }

  typchkCheckMatchCoverage(env, node, valueType, patternOk);

  Type *result = NULL;

  if (known && anchor >= 0)
    result = armTypes[anchor];
  else if (known)
    result = anyNever ? typeNever() : typeUnit();

  // A plain integer takes the type of the other arms, as in an if/else
  for (int i = 0; result != NULL && i < m->armCount; i++) {
    if (armTypes[i] == NULL || i == anchor)
      continue;

    if (!typchkPairNumberType(env, m->arms[i].body, &armTypes[i], result)) {
      result = NULL;
      break;
    }

    Type *joined = typeJoin(result, armTypes[i]);

    if (joined == NULL) {
      typchkErrorAtNodeFmt(m->arms[i].body,
                           "match arms must produce the same type, got %s "
                           "and %s.",
                           typeToStringUnbound(result),
                           typeToStringUnbound(armTypes[i]));
      result = NULL;
    } else {
      result = joined;
    }
  }

  free(patternOk);
  free(armTypes);
  return result;
}

static Type *typchkCheckBlockContents(TypeEnv *env, BlockNode *block,
                                      Type *expectedValueType, Reason reason,
                                      Type *valueHint) {
  typchkBeginScopeAt(env, block->span);

  for (int i = 0; i < block->count; i++) {
    typchkCheckStmt(env, block->stmts[i]);
  }

  Type *result;
  if (block->value != NULL && typchkAlwaysJumps(env, block->value)) {
    typchkCheckStmt(env, block->value);
    result = expectedValueType != NULL ? expectedValueType : typeUnit();
  } else if (block->value != NULL && expectedValueType != NULL &&
             (block->value->kind == NODE_IF ||
              block->value->kind == NODE_MATCH ||
              block->value->kind == NODE_BLOCK) &&
             !typchkAlwaysYields(env, block->value)) {
    // Missing paths are reported by the function's return path check.
    int errorsBefore = typchkErrorCount;

    typchkCheckStmt(env, block->value);
    result = expectedValueType;

    // The paths were judged before the calls in them were typed. If those calls
    // show that every path yields after all, the value has not been checked
    // yet. It is left alone when the first pass reported errors, to not report
    // them twice.
    if (errorsBefore == typchkErrorCount &&
        typchkAlwaysYields(env, block->value))
      typchkCheckInto(env, block->value, expectedValueType, NULL, reason);
  } else if (block->value != NULL) {
    if (expectedValueType != NULL) {
      // A partly unknown expected type, such as `Box[?]`, is filled in by
      // the value's own type
      Type *actual = NULL;
      if (!typchkCheckInto(env, block->value, expectedValueType, &actual,
                           reason))
        result = NULL;
      else
        result = actual != NULL && !typeIsFullyKnown(expectedValueType)
                     ? actual
                     : expectedValueType;
    } else {
      result = typchkInferHinted(env, block->value, valueHint);
    }
  } else {
    // No trailing value -- always unit. A declared return type can
    // still be satisfied via explicit `return`s; verifying every path
    // does so isn't attempted here.
    result = typeUnit();
  }

  typchkTypeEnvEndScope(env);
  return result;
}

// Infer the type of a block expression
static Type *typchkInferBlock(TypeEnv *env, AstNode *node) {
  Type *hint = env->_branchExpected;
  env->_branchExpected = NULL;

  return typchkCheckBlockContents(env, &node->as.block,
                                  /*expectedValueType=*/NULL, NO_REASON, hint);
}

// Infers `node` after telling it the type it is expected to have. A variant
// takes its type arguments from it, and the branches of an if or match pass it
// on. The type is not enforced here.
static Type *typchkInferHinted(TypeEnv *env, AstNode *node, Type *hint) {
  if (hint != NULL) {
    switch (node->kind) {
    case NODE_IF:
    case NODE_MATCH:
    case NODE_BLOCK:
      env->_branchExpected = hint;
      break;
    case NODE_CALL:
      env->_callExpected = hint;
      break;
    case NODE_VARIANT:
      env->_variantExpected = hint;
      break;
    case NODE_STRUCT_INIT:
      if (node->as.structInit.variant != NULL)
        env->_variantExpected = hint;
      break;
    default:
      break;
    }
  }

  return typchkInfer(env, node);
}

static bool typchkCheckIfBlockAlwaysReturns(TypeEnv *env, BlockNode *block);

// Whether a block's final value is produced on every path, or the path
// returns.
static bool typchkAlwaysYields(TypeEnv *env, AstNode *node) {
  switch (node->kind) {
  case NODE_RETURN:
    return true;

  case NODE_BLOCK:
    return typchkCheckIfBlockAlwaysReturns(env, &node->as.block);

  case NODE_IF: {
    IfNode *if_ = &node->as.if_;
    return if_->elseBranch != NULL &&
           typchkAlwaysYields(env, if_->thenBranch) &&
           typchkAlwaysYields(env, if_->elseBranch);
  }

  case NODE_MATCH: {
    for (int i = 0; i < node->as.match_.armCount; i++) {
      if (!typchkAlwaysYields(env, node->as.match_.arms[i].body))
        return false;
    }
    return true;
  }

  case NODE_WHILE:
  case NODE_FOR:
  case NODE_BREAK:
  case NODE_CONTINUE:
    return false;

  default:
    return true;
  }
}

// Check if the statement (AstNode) exits it's enclosing function
static bool typchkCheckIfAlwaysReturns(TypeEnv *env, AstNode *node) {
  if (node == NULL)
    return false;

  switch (node->kind) {
  case NODE_RETURN:
    return true;

  case NODE_EXPR_STMT:
    return typchkCallNeverFinishes(env, node);

  case NODE_BLOCK:
    return typchkCheckIfBlockAlwaysReturns(env, &node->as.block);

  case NODE_IF: {
    IfNode *if_ = &node->as.if_;
    return if_->elseBranch != NULL &&
           typchkCheckIfAlwaysReturns(env, if_->thenBranch) &&
           typchkCheckIfAlwaysReturns(env, if_->elseBranch);
  }

  case NODE_MATCH: {
    for (int i = 0; i < node->as.match_.armCount; i++) {
      if (!typchkCheckIfAlwaysReturns(env, node->as.match_.arms[i].body))
        return false;
    }
    return true;
  }

  default:
    return false;
  }
}

static bool typchkCheckIfBlockAlwaysReturns(TypeEnv *env, BlockNode *block) {
  // Implicit return
  if (block->value != NULL)
    return typchkAlwaysYields(env, block->value);

  for (int i = 0; i < block->count; i++) {
    if (typchkCheckIfAlwaysReturns(env, block->stmts[i]))
      return true;
  }

  return false;
}

static bool typchkCheckIfBodyProducesDeclaredValue(TypeEnv *env,
                                                   FunctionNode *fn,
                                                   Type *returnType) {
  if (returnType == NULL || returnType->kind == TYPE_UNKNOWN ||
      typesEqual(returnType, typeUnit()) || fn->broken)
    return true;

  if (fn->exprBody != NULL)
    return true;

  return typchkCheckIfBlockAlwaysReturns(env, &fn->body);
}

static Type *typchkCheckOrInferLambda(
    TypeEnv *env, AstNode *node,
    Type *expected, // expected is NULL in typchkInfer() context (every param
                    // needs an explicit type) or a TYPE_FN in typchkCheck()
                    // context (untyped params take their type from the matching
                    // position). Shared by typchkInfer()'s NODE_FUNCTION case
                    // and typchkCheck()'s lambda special case.
    Reason reason   // why `expected` is expected
) {
  FunctionNode *fn = &node->as.function;

  if (expected != NULL && expected->kind != TYPE_FN) {
    typchkErrorMismatch(node, reason, expected, NULL,
                        "Expected %s here, not a function.",
                        typchkMismatchName(expected));
    return NULL;
  }

  if (expected != NULL && expected->as.function.paramCount != fn->arity) {
    typchkErrorMismatch(node, reason, expected, NULL,
                        "Expected a function taking %d argument(s), this one "
                        "takes %d.",
                        expected->as.function.paramCount, fn->arity);
    return NULL;
  }

  Type **paramTypes =
      fn->arity > 0 ? (Type **)typesAllocRaw(fn->arity * sizeof(Type *)) : NULL;

  bool ok = true;

  for (int i = 0; i < fn->arity; i++) {
    if (fn->paramTypes != NULL && fn->paramTypes[i] != NULL) {
      paramTypes[i] = typchkResolveType(env, fn->paramTypes[i]);
      if (paramTypes[i] == NULL) {
        paramTypes[i] = typeUnknown();
        ok = false;
      }
    } else if (expected != NULL) {
      paramTypes[i] = expected->as.function.paramTypes[i];
    } else {
      typchkErrorAtNode(
          node, "Can't infer this lambda's parameter types without more "
                "context -- add explicit types, or use it somewhere "
                "its type is already known.");
      paramTypes[i] = typeUnknown();
      ok = false;
    }
  }

  // Such a lambda has no type, so its call can check it again. The type errors
  // in its body are reported the first time only.
  int muted = !ok && fn->isReported ? 1 : 0;

  typchkMuteDepth += muted;
  typchkNoTypeDepth += ok ? 0 : 1;
  Type *type = typchkCheckLambdaBody(env, node, expected, reason, paramTypes);
  typchkNoTypeDepth -= ok ? 0 : 1;
  typchkMuteDepth -= muted;
  fn->isReported = fn->isReported || (!ok && typchkMuteDepth == 0);

  return ok ? type : NULL;
}

// Checks the rest of a lambda whose parameters have the types `paramTypes`
static Type *typchkCheckLambdaBody(TypeEnv *env, AstNode *node, Type *expected,
                                   Reason reason, Type **paramTypes) {
  FunctionNode *fn = &node->as.function;

  Type *declaredReturnType =
      fn->returnType != NULL ? typchkResolveTypeIn(env, fn->returnType, true)
                             : NULL;
  Type *targetReturnType =
      declaredReturnType != NULL
          ? declaredReturnType
          : (expected != NULL ? expected->as.function.returnType : NULL);

  // The types the lambda writes have to match the ones expected of it
  if (expected != NULL) {
    Type *written = typeFunction(paramTypes, fn->arity, targetReturnType);

    if (!typeAccepts(expected, written)) {
      typchkErrorMismatch(node, reason, expected, written,
                          "Expected %s, got %s.", typchkMismatchName(expected),
                          typchkMismatchName(written));
      return NULL;
    }
  }

  // A written return type is its own reason
  Reason bodyReason = NO_REASON;

  if (declaredReturnType == NULL && expected != NULL) {
    Type *declared = reason.declared;
    Type *declaredResult = declared != NULL && declared->kind == TYPE_FN
                               ? declared->as.function.returnType
                               : NULL;
    bodyReason = typchkReasonPart(reason, declaredResult, targetReturnType);
  }

  typchkBeginScopeAt(env, node->span);

  for (int i = 0; i < fn->arity; i++) {
    typchkDeclareLocal(env, fn->params[i], paramTypes[i], DEF_PARAMETER,
                       fn->paramNameSpans[i], fn->paramSpans[i],
                       typchkBodyStart(fn));
  }

  Type *previousReturnType = typchkTypeEnvGetCurrentReturnType(env);
  typchkTypeEnvSetCurrentReturnType(env, targetReturnType);
  Reason previousReturnReason = env->_returnReason;
  env->_returnReason = bodyReason;

  Type *bodyResultType;
  if (fn->exprBody != NULL) {
    bodyResultType = targetReturnType != NULL
                         ? (typchkCheckInto(env, fn->exprBody, targetReturnType,
                                            NULL, bodyReason)
                                ? targetReturnType
                                : NULL)
                         : typchkInfer(env, fn->exprBody);
  } else {
    int entry = typchkEnterSpan(env, fn->body.span, /*isBlock=*/true);
    bodyResultType =
        typchkCheckBlockContents(env, &fn->body, targetReturnType, bodyReason,
                                 /*valueHint=*/NULL);
    typchkLeaveExpr(env, entry, bodyResultType);
  }

  typchkTypeEnvSetCurrentReturnType(env, previousReturnType);
  env->_returnReason = previousReturnReason;
  typchkTypeEnvEndScope(env);

  if (!typchkCheckIfBodyProducesDeclaredValue(env, fn, targetReturnType)) {
    typchkErrorAtNodeFmt(node, "This lambda must return %s on every path.",
                         typeToStringUnbound(targetReturnType));
    return NULL;
  }

  if (bodyResultType == NULL)
    return NULL;

  Type *actualReturnType =
      declaredReturnType != NULL ? declaredReturnType : bodyResultType;

  return typeFunction(paramTypes, fn->arity, actualReturnType);
}

static void typchkCheckVarDecl(TypeEnv *env, AstNode *node) {
  VarDeclNode *varDecl = &node->as.varDecl;
  Type *declaredType = varDecl->declaredType != NULL
                           ? typchkResolveType(env, varDecl->declaredType)
                           : NULL;

  typchkCheckVarDeclWithType(env, node, declaredType);
}

// Checks a declaration whose annotation was already resolved, or is missing.
// `declaredType` is NULL when there is no annotation or it didn't resolve.
static void typchkCheckVarDeclWithType(TypeEnv *env, AstNode *node,
                                       Type *declaredType) {
  VarDeclNode *varDecl = &node->as.varDecl;
  bool hasExpectedType = varDecl->declaredType != NULL;

  if (hasExpectedType && varDecl->declaredType->kind == NODE_TYPE) {
    Token declaredTypeIdentifier = varDecl->declaredType->as.type_.name;
    bool isSelf = tokenTextEquals(&declaredTypeIdentifier, "Self");

    if (isSelf && typchkTypeEnvGetImplTargetType(env) == NULL &&
        env->_currentImplSelfType == NULL) {
      typchkErrorAtTokenFmt(&declaredTypeIdentifier,
                            "'Self' can only be used inside an impl block.");
      return;
    }
  }

  if (varDecl->initializer != NULL) {
    if (declaredType != NULL) {
      typchkCheck(env, varDecl->initializer, declaredType);
      typchkDeclareLocal(env, varDecl->name, declaredType, DEF_VARIABLE,
                         varDecl->nameSpan, node->span, node->span.endOffset);
    } else if (hasExpectedType && varDecl->initializer->kind == NODE_ARRAY &&
               varDecl->initializer->as.array.count == 0) {
      // The declared type was already reported as wrong. An empty literal
      // would only add a second error, about a type that was never given.
      typchkDeclareLocal(env, varDecl->name, NULL, DEF_VARIABLE,
                         varDecl->nameSpan, node->span, node->span.endOffset);
    } else {
      env->_annotationFailed = hasExpectedType;
      Type *inferred = typchkInfer(env, varDecl->initializer);
      env->_annotationFailed = false;
      typchkDeclareLocal(env, varDecl->name, inferred, DEF_VARIABLE,
                         varDecl->nameSpan, node->span, node->span.endOffset);
    }
  } else {
    if (declaredType == NULL && !node->broken) {
      typchkErrorAtTokenFmt(&varDecl->name,
                            "'%.*s' needs a type -- it has no initializer to "
                            "infer one from.",
                            varDecl->name.length, varDecl->name.start);
    }

    typchkDeclareLocal(env, varDecl->name, declaredType, DEF_VARIABLE,
                       varDecl->nameSpan, node->span, node->span.endOffset);
  }
}

// Whether a type error in a signature left a part of it unknown
static bool typchkHasUnknownPart(Type **paramTypes, int count,
                                 const Type *returnType) {
  for (int i = 0; i < count; i++) {
    if (paramTypes[i] != NULL && paramTypes[i]->kind == TYPE_UNKNOWN)
      return true;
  }

  return returnType != NULL && returnType->kind == TYPE_UNKNOWN;
}

// Checks a function/method body against an already-resolved signature.
// Callers handle registration differently (local fn vs. hoisted
// top-level/impl method), so that's not redone here.
static void typchkCheckFunctionBody(TypeEnv *env, FunctionNode *fn,
                                    Type **paramTypes, Type *returnType,
                                    Type *selfType) {
  int unknown = typchkHasUnknownPart(paramTypes, fn->arity, returnType) ||
                        typchkIsInUnknownImpl(env)
                    ? 1
                    : 0;

  typchkNoTypeDepth += unknown;
  typchkBeginScopeAt(env, astFunctionSpan(fn));
  for (int i = 0; i < fn->arity; i++) {
    typchkDeclareLocal(env, fn->params[i], paramTypes[i], DEF_PARAMETER,
                       fn->paramNameSpans[i], fn->paramSpans[i],
                       typchkBodyStart(fn));
  }

  Type *previousSelfType = typchkTypeEnvGetSelfType(env);
  typchkTypeEnvSetSelfType(env, selfType);

  // A closure has no `self` of its own, so it keeps the method's
  int previousSelfDef = env->_selfDef;
  if (fn->hasSelf)
    env->_selfDef =
        selfType != NULL
            ? typchkAddDef(env, tokenFromCString("self"), selfType,
                           DEF_PARAMETER, fn->selfSpan, fn->selfSpan)
            : -1;

  if (fn->hasSelf)
    typchkAddScopeName(env, env->scopes[env->scopeCount - 1].infoScope,
                       env->_selfDef, typchkBodyStart(fn));

  Type *previousReturnType = typchkTypeEnvGetCurrentReturnType(env);
  typchkTypeEnvSetCurrentReturnType(env, returnType);
  Reason previousReturnReason = env->_returnReason;
  Reason returns = NO_REASON;

  if (returnType != NULL)
    returns = (Reason){
        .subject = SUBJECT_RETURN, .name = &fn->name, .expected = returnType};

  env->_returnReason = returns;

  bool previousSignatureBroken = env->_signatureBroken;
  bool returnsUnknown = returnType != NULL && returnType->kind == TYPE_UNKNOWN;
  env->_signatureBroken = fn->broken || returnsUnknown;

  // A function that returns never has no value to check. Its body has to stop
  // the program on every path instead.
  bool returnsNever = returnType != NULL && returnType->kind == TYPE_NEVER;

  if (fn->exprBody != NULL) {
    env->_annotationFailed = env->_signatureBroken;
    if (returnType != NULL && !returnsNever)
      typchkCheckInto(env, fn->exprBody, returnType, NULL, returns);
    else
      typchkInfer(env, fn->exprBody);
    env->_annotationFailed = false;
  } else {
    int entry = typchkEnterSpan(env, fn->body.span, /*isBlock=*/true);
    Type *bodyType = typchkCheckBlockContents(
        env, &fn->body, returnsNever ? NULL : returnType, returns,
        /*valueHint=*/NULL);
    typchkLeaveExpr(env, entry, bodyType);
  }

  if (returnsNever) {
    if (!fn->broken && fn->exprBody == NULL &&
        !typchkBlockAlwaysJumps(env, &fn->body)) {
      typchkErrorAtTokenFmt(&fn->name,
                            "'%.*s' returns never, so every path has to stop "
                            "the program.",
                            fn->name.length, fn->name.start);
    }
  } else if (!typchkCheckIfBodyProducesDeclaredValue(env, fn, returnType)) {
    typchkErrorAtTokenFmt(&fn->name, "'%.*s' must return %s on every path.",
                          fn->name.length, fn->name.start,
                          typeToStringUnbound(returnType));
  }

  typchkTypeEnvSetCurrentReturnType(env, previousReturnType);
  env->_returnReason = previousReturnReason;
  env->_signatureBroken = previousSignatureBroken;
  typchkTypeEnvSetSelfType(env, previousSelfType);
  env->_selfDef = previousSelfDef;
  typchkTypeEnvEndScope(env);
  typchkNoTypeDepth -= unknown;
}

// Checks the body of a function whose signature is `fnType`. Inside the body,
// each of the function's generic parameters is one fixed type that only equals
// itself, so the signature's parameters are swapped for those first. A body
// can then do only what works for every type.
static void typchkCheckGenericFunctionBody(TypeEnv *env, FunctionNode *fn,
                                           Type *fnType, Type *selfType) {
  int count = fn->genericParamCount;
  int implCount = env->_implGenericCount;

  if (count == 0 && implCount == 0) {
    typchkCheckFunctionBody(env, fn, fnType->as.function.paramTypes,
                            fnType->as.function.returnType, selfType);
    return;
  }

  // The impl's parameters come first, then the method's own
  Type **fixed =
      (Type **)typesAllocRaw((size_t)(implCount + count) * sizeof(Type *));
  for (int i = 0; i < implCount; i++)
    fixed[i] = env->_implGenericTypes[i];

  int ownerDef =
      env->_infoParent.table == INFO_DEF ? env->_infoParent.index : -1;
  int previousCount = typchkEnterGenericParams(
      env, fn->genericParams, fn->genericParamSpans, ownerDef,
      astFunctionSpan(fn), fn->genericBounds, fn->genericIsConst, count,
      implCount, true, fixed + implCount, true);

  Type **paramTypes =
      fn->arity > 0 ? (Type **)typesAllocRaw(fn->arity * sizeof(Type *)) : NULL;
  for (int i = 0; i < fn->arity; i++) {
    paramTypes[i] = typeSubstituteGenericParams(
        fnType->as.function.paramTypes[i], fixed, implCount + count);
  }
  Type *returnType = typeSubstituteGenericParams(fnType->as.function.returnType,
                                                 fixed, implCount + count);

  typchkCheckFunctionBody(env, fn, paramTypes, returnType, selfType);

  typchkLeaveGenericParams(env, previousCount);
}

static void typchkCheckFunctionDecl(TypeEnv *env, AstNode *node) {
  FunctionNode *fn = &node->as.function;
  bool hasArity = fn->arity > 0;
  int genericCount = fn->genericParamCount;

  Type **paramTypes =
      hasArity ? (Type **)typesAllocRaw(fn->arity * sizeof(Type *)) : NULL;

  Type **placeholders =
      genericCount > 0
          ? (Type **)typesAllocRaw((size_t)genericCount * sizeof(Type *))
          : NULL;
  int previousCount = typchkEnterGenericParams(
      env, fn->genericParams, fn->genericParamSpans, /*ownerDef=*/-1,
      astFunctionSpan(fn), fn->genericBounds, fn->genericIsConst, genericCount,
      env->_implGenericCount, false, placeholders, true);

  for (int i = 0; i < fn->arity; i++) {
    paramTypes[i] = (fn->paramTypes != NULL && fn->paramTypes[i] != NULL)
                        ? typchkResolveType(env, fn->paramTypes[i])
                        : NULL;
  }

  Type *returnType = fn->returnType != NULL
                         ? typchkResolveTypeIn(env, fn->returnType, true)
                     : fn->broken ? typeUnknown()
                                  : NULL;

  typchkLeaveGenericParams(env, previousCount);

  Type *fnType = typeFunction(paramTypes, fn->arity, returnType);
  typchkDeclareLocal(env, fn->name, fnType, DEF_FUNCTION, fn->nameSpan,
                     node->span, node->span.startOffset);

  Type *selfType = typchkTypeEnvGetSelfType(env);

  TypeEnvScope *scope = &env->scopes[env->scopeCount - 1];
  InfoRef outer = typchkEnterDef(env, scope->bindings[scope->count - 1].def);
  typchkCheckGenericFunctionBody(env, fn, fnType, selfType);
  env->_infoParent = outer;
}

// Declares every name in a pattern without a type, so one error in the pattern
// doesn't cause more errors where the names are used.
static void typchkDeclarePatternUnknown(TypeEnv *env, AstNode *pattern) {
  int entry;
  InfoRef outer = typchkEnterPattern(env, pattern, &entry);

  switch (pattern->kind) {
  case NODE_PATTERN_NAME:
    typchkDeclareLocal(env, pattern->as.patternName.name, NULL, DEF_VARIABLE,
                       pattern->span, pattern->span, env->_patternVisibleFrom);
    break;
  case NODE_PATTERN_STRUCT:
    for (int i = 0; i < pattern->as.patternStruct.fieldCount; i++)
      typchkDeclarePatternUnknown(env,
                                  pattern->as.patternStruct.fields[i].pattern);
    break;
  case NODE_PATTERN_TUPLE:
    for (int i = 0; i < pattern->as.patternTuple.count; i++)
      typchkDeclarePatternUnknown(env, pattern->as.patternTuple.items[i]);
    break;
  case NODE_PATTERN_ARRAY:
    for (int i = 0; i < pattern->as.patternArray.count; i++)
      typchkDeclarePatternUnknown(env, pattern->as.patternArray.items[i]);
    break;
  case NODE_PATTERN_VARIANT:
    for (int i = 0; i < pattern->as.patternVariant.itemCount; i++)
      typchkDeclarePatternUnknown(env, pattern->as.patternVariant.items[i]);
    break;
  default:
    break;
  }

  env->_infoParent = outer;
}

// The declaration of the struct a pattern names, or NULL after reporting why
// there isn't one.
static Type *typchkPatternStructDeclaration(TypeEnv *env,
                                            PatternStructNode *ps) {
  Type *declaredType;

  if (tokenTextEquals(&ps->name, "Self")) {
    declaredType = typchkTypeEnvGetImplTargetType(env);
    if (declaredType == NULL) {
      typchkErrorSelfIsNotAStruct(env, &ps->name);
      return NULL;
    }
  } else {
    // A parameter hides a struct or alias of the same name
    if (typchkIsTypeParameter(env, ps->name)) {
      typchkErrorAtTokenFmt(&ps->name,
                            "'%.*s' is a type parameter, not a struct.",
                            ps->name.length, ps->name.start);
      return NULL;
    }

    declaredType = typchkTypeEnvLookupDeclared(env, ps->name);

    if (declaredType == NULL) {
      Type **params;
      int count;
      Type *target = typchkAliasedType(env, ps->name, 0, &params, &count);

      if (target != NULL && !typeIsDeclared(target)) {
        typchkErrorAtTokenFmt(&ps->name, "'%.*s' isn't a struct.",
                              ps->name.length, ps->name.start);
        return NULL;
      }

      if (target != NULL)
        declaredType = typeDeclaration(target);
    }
  }

  if (declaredType == NULL) {
    typchkErrorAtTokenFmt(&ps->name, "Unknown struct '%.*s'.", ps->name.length,
                          ps->name.start);
    return NULL;
  }

  if (typeIsEnum(declaredType)) {
    typchkErrorAtTokenFmt(&ps->name,
                          "'%.*s' is an enum, so a pattern can't "
                          "destructure it.",
                          ps->name.length, ps->name.start);
    return NULL;
  }

  return declaredType;
}

// Reports the fields of the struct that the pattern doesn't list
static void typchkCheckPatternListsEveryField(AstNode *node,
                                              Type *declaration) {
  PatternStructNode *ps = &node->as.patternStruct;
  InternedName missing[256];
  int missingCount = 0;

  for (int i = 0; i < typeStructData(declaration)->fieldCount; i++) {
    InternedName field = typeStructData(declaration)->fields[i].name;
    bool listed = false;

    for (int j = 0; j < ps->fieldCount; j++) {
      if (ps->fields[j].name.length == field.length &&
          memcmp(ps->fields[j].name.start, internedNameChars(field),
                 (size_t)field.length) == 0) {
        listed = true;
        break;
      }
    }

    if (!listed && missingCount < 256)
      missing[missingCount++] = field;
  }

  if (missingCount == 0 || node->broken)
    return;

  // `'a'`, `'a' and 'b'` or `'a', 'b' and 'c'`
  StrBuf names;
  sb_init(&names);

  for (int i = 0; i < missingCount; i++) {
    if (i > 0)
      sb_append(&names, i == missingCount - 1 ? " and " : ", ");

    sb_appendf(&names, "'%.*s'", missing[i].length,
               internedNameChars(missing[i]));
  }

  typchkErrorAtNodeFmt(node,
                       "The pattern for %.*s doesn't list the field%s %s.",
                       ps->name.length, ps->name.start,
                       missingCount == 1 ? "" : "s", names.data);
  sb_free(&names);
}

static void typchkCheckStructPattern(TypeEnv *env, AstNode *node,
                                     Type *valueType) {
  PatternStructNode *ps = &node->as.patternStruct;
  Type *declaration = typchkPatternStructDeclaration(env, ps);

  if (declaration != NULL)
    typchkRecordTypeUse(env, ps->nameSpan, ps->name);

  // A NULL value type means the value's own error was reported already
  if (declaration == NULL || valueType == NULL) {
    typchkDeclarePatternUnknown(env, node);
    return;
  }

  if (valueType->kind != TYPE_STRUCT ||
      typeStructDeclaration(valueType) != declaration) {
    typchkErrorAtNodeFmt(node, "Expected %.*s, got %s.", ps->name.length,
                         ps->name.start, typeToStringUnbound(valueType));
    typchkDeclarePatternUnknown(env, node);
    return;
  }

  if (typchkMembersUnreliable(valueType)) {
    typchkDeclarePatternUnknown(env, node);
    return;
  }

  for (int i = 0; i < ps->fieldCount; i++) {
    PatternFieldNode *field = &ps->fields[i];

    if (field->name.length == 0) {
      typchkDeclarePatternUnknown(env, field->pattern);
      continue;
    }

    Type *fieldType = typeStructFieldLookup(valueType, field->name);

    if (fieldType == NULL) {
      typchkErrorAtTokenFmt(&field->name, "%s has no field '%.*s'.",
                            typeToStringUnbound(valueType), field->name.length,
                            field->name.start);
      typchkDeclarePatternUnknown(env, field->pattern);
      continue;
    }

    typchkCheckFieldAccess(env, valueType, &field->name);
    typchkRecordUseOfDef(env, field->nameSpan,
                         typeStructFieldDef(valueType, field->name));
    typchkCheckPattern(env, field->pattern, fieldType);
  }

  typchkCheckPatternListsEveryField(node, declaration);
}

static void typchkCheckTuplePattern(TypeEnv *env, AstNode *node,
                                    Type *valueType) {
  PatternTupleNode *pt = &node->as.patternTuple;

  // A NULL value type means the value's own error was reported already
  if (valueType == NULL) {
    typchkDeclarePatternUnknown(env, node);
    return;
  }

  if (valueType->kind != TYPE_TUPLE || valueType->as.tuple.count != pt->count) {
    typchkErrorAtNodeFmt(node, "Expected a tuple with %d %s, got %s.",
                         pt->count, pt->count == 1 ? "item" : "items",
                         typeToStringUnbound(valueType));
    typchkDeclarePatternUnknown(env, node);
    return;
  }

  for (int i = 0; i < pt->count; i++)
    typchkCheckPattern(env, pt->items[i], valueType->as.tuple.itemTypes[i]);
}

static void typchkCheckArrayPattern(TypeEnv *env, AstNode *node,
                                    Type *valueType) {
  PatternArrayNode *pa = &node->as.patternArray;
  Type *itemType;

  // A NULL value type means the value's own error was reported already
  if (valueType == NULL) {
    typchkDeclarePatternUnknown(env, node);
    return;
  }

  if (valueType->kind == TYPE_LIST) {
    itemType = valueType->as.list.elementType;
    pa->checkLength = true;
  } else if (valueType->kind == TYPE_ARRAY) {
    itemType = valueType->as.array.elementType;

    // An array's length is part of its type, unless a parameter stands for it
    pa->checkLength = valueType->as.array.lengthParam != NULL;

    if (!pa->checkLength &&
        (pa->hasRest ? valueType->as.array.length < pa->count
                     : valueType->as.array.length != pa->count)) {
      typchkErrorAtNodeFmt(node, "Expected an array with %s%d %s, got %s.",
                           pa->hasRest ? "at least " : "", pa->count,
                           pa->count == 1 ? "item" : "items",
                           typeToStringUnbound(valueType));
      typchkDeclarePatternUnknown(env, node);
      return;
    }
  } else {
    typchkErrorAtNodeFmt(
        node, "Expected a list or an array with %s%d %s, got %s.",
        pa->hasRest ? "at least " : "", pa->count,
        pa->count == 1 ? "item" : "items", typeToStringUnbound(valueType));
    typchkDeclarePatternUnknown(env, node);
    return;
  }

  for (int i = 0; i < pa->count; i++)
    typchkCheckPattern(env, pa->items[i], itemType);
}

// Starts the entry for a pattern and makes it the parent of what is recorded
// inside it, except for a name, which has nothing inside it. Returns the parent
// to put back, with the entry's position in `entry`, or -1 when nothing is
// recorded.
static InfoRef typchkEnterPattern(TypeEnv *env, const AstNode *pattern,
                                  int *entry) {
  InfoRef outer = env->_infoParent;
  *entry = -1;

  if (env->_info == NULL)
    return outer;

  *entry = typeInfoAddPat(env->_info, pattern->span, outer);

  if (pattern->kind != NODE_PATTERN_NAME)
    env->_infoParent = (InfoRef){.table = INFO_PAT, .index = *entry};

  return outer;
}

// Declares the names in `pattern`, each with the type of the part of the value
// it takes. `type` is NULL when the value's type isn't known.
static void typchkCheckPattern(TypeEnv *env, AstNode *pattern, Type *type) {
  int entry;
  InfoRef outer = typchkEnterPattern(env, pattern, &entry);

  if (entry >= 0)
    env->_info->pats[entry].type = type;

  switch (pattern->kind) {
  case NODE_PATTERN_NAME:
    typchkDeclareLocal(env, pattern->as.patternName.name, type, DEF_VARIABLE,
                       pattern->span, pattern->span, env->_patternVisibleFrom);
    break;
  case NODE_PATTERN_STRUCT:
    typchkCheckStructPattern(env, pattern, type);
    break;
  case NODE_PATTERN_TUPLE:
    typchkCheckTuplePattern(env, pattern, type);
    break;
  case NODE_PATTERN_ARRAY:
    typchkCheckArrayPattern(env, pattern, type);
    break;
  case NODE_PATTERN_WILDCARD:
    // Takes any type and declares nothing
    break;
  case NODE_PATTERN_LITERAL:
    typchkCheckLiteralPattern(env, pattern, type);
    break;
  case NODE_PATTERN_VARIANT:
    typchkCheckVariantPattern(env, pattern, type);
    break;
  default:
    break;
  }

  env->_infoParent = outer;
}

static void typchkCheckPatternDecl(TypeEnv *env, AstNode *node) {
  PatternDeclNode *decl = &node->as.patternDecl;
  Type *valueType = typchkInfer(env, decl->initializer);

  env->_patternVisibleFrom = node->span.endOffset;
  typchkCheckPattern(env, decl->pattern, valueType);
}

void typchkCheckStmt(TypeEnv *env, AstNode *node) {
  switch (node->kind) {
  case NODE_EXPR_STMT:
    typchkInfer(env, node->as.exprStmt.expr);
    break;
  case NODE_VAR_DECL:
    typchkCheckVarDecl(env, node);
    break;
  case NODE_PATTERN_DECL:
    typchkCheckPatternDecl(env, node);
    break;
  case NODE_WHILE: {
    WhileNode *w = &node->as.while_;
    typchkCheck(env, w->condition, typeBool());
    typchkCheckStmt(env, w->body);
    break;
  }
  case NODE_FOR: {
    ForNode *f = &node->as.for_;
    typchkBeginScopeAt(env, node->span);

    if (f->init != NULL)
      typchkCheckStmt(env, f->init);

    if (f->condition != NULL)
      typchkCheck(env, f->condition, typeBool());

    typchkCheckStmt(env, f->body);

    if (f->increment != NULL)
      typchkInfer(env, f->increment);

    typchkTypeEnvEndScope(env);
    break;
  }
  case NODE_IF: {
    IfNode *if_ = &node->as.if_;

    // A block has a value, which without an `else` has to be unit. A branch
    // without braces is a statement of its own, ended by its ';'.
    if (if_->elseBranch == NULL && if_->thenBranch->kind == NODE_BLOCK) {
      typchkInfer(env, node);
      break;
    }

    int entry = typchkEnterExpr(env, node);
    typchkCheck(env, if_->condition, typeBool());
    typchkCheckStmt(env, if_->thenBranch);

    if (if_->elseBranch != NULL)
      typchkCheckStmt(env, if_->elseBranch);

    typchkLeaveExpr(env, entry, typeUnit());
    break;
  }
  case NODE_RETURN: {
    ReturnNode *r = &node->as.return_;
    Type *expectedReturn = typchkTypeEnvGetCurrentReturnType(env);

    if (expectedReturn != NULL && expectedReturn->kind == TYPE_NEVER) {
      typchkErrorAtNode(node,
                        "'return' can't be used in a function that returns "
                        "never.");

      if (r->value != NULL)
        typchkInfer(env, r->value);
    } else if (r->value != NULL) {
      env->_annotationFailed = env->_signatureBroken;
      if (expectedReturn != NULL)
        typchkCheckInto(env, r->value, expectedReturn, NULL,
                        env->_returnReason);
      else
        typchkInfer(env, r->value);
      env->_annotationFailed = false;
    } else if (expectedReturn != NULL &&
               !typesEqual(expectedReturn, typeUnit())) {
      typchkErrorAtNodeFmt(node, "Expected a return value of type %s.",
                           typeToStringUnbound(expectedReturn));
    }

    break;
  }
  case NODE_BREAK:
  case NODE_CONTINUE:
    break;
  case NODE_FUNCTION:
    typchkCheckFunctionDecl(env, node);
    break;
  case NODE_ENUM:
  case NODE_STRUCT:
  case NODE_IMPL:
  case NODE_TRAIT:
  case NODE_TYPE_ALIAS:
    break;
  default:
    typchkInfer(env, node);
    break;
  }
}

// A method can't declare a parameter its impl already declared.
static void typchkCheckImplNamesNotReused(TypeEnv *env, FunctionNode *fn) {
  for (int i = 0; i < fn->genericParamCount; i++) {
    InternedName name = internTokenName(fn->genericParams[i]);

    for (int j = 0; j < env->_implGenericCount; j++) {
      if (internedNamesEqual(env->_implGenericTypes[j]->as.genericParam.name,
                             name)) {
        typchkErrorAtTokenFmt(&fn->genericParams[i],
                              "Generic parameter '%.*s' is already declared.",
                              fn->genericParams[i].length,
                              fn->genericParams[i].start);
        break;
      }
    }
  }
}

// Resolves a function/method signature, requiring every param + the
// return type to have an annotation. self is excluded -- its type is
// always just "this struct," bound separately via selfType. After a type
// error it gives NULL, or with `fillsUnknown` the unknown type for each part
// that has one.
static Type *typchkResolveSignature(TypeEnv *env, FunctionNode *fn,
                                    bool fillsUnknown) {
  Type **paramTypes =
      fn->arity > 0 ? (Type **)typesAllocRaw(fn->arity * sizeof(Type *)) : NULL;
  bool ok = true;

  Type **placeholders =
      fn->genericParamCount > 0
          ? (Type **)typesAllocRaw((size_t)fn->genericParamCount *
                                   sizeof(Type *))
          : NULL;
  typchkCheckImplNamesNotReused(env, fn);

  int previousCount = typchkEnterGenericParams(
      env, fn->genericParams, fn->genericParamSpans, /*ownerDef=*/-1,
      astFunctionSpan(fn), fn->genericBounds, fn->genericIsConst,
      fn->genericParamCount, env->_implGenericCount, false, placeholders, true);

  for (int i = 0; i < fn->arity; i++) {
    if (fn->paramTypes == NULL || fn->paramTypes[i] == NULL) {
      if (fn->broken || fn->params[i].length == 0) {
        paramTypes[i] = typeUnknown();
        continue;
      }

      typchkErrorAtTokenFmt(&fn->params[i], "Parameter '%.*s' needs a type.",
                            fn->params[i].length, fn->params[i].start);
      paramTypes[i] = typeUnknown();
      ok = false;
      continue;
    }
    Type *paramType = typchkResolveType(env, fn->paramTypes[i]);
    if (paramType == NULL)
      ok = false;
    paramTypes[i] =
        paramType == NULL && fillsUnknown ? typeUnknown() : paramType;
  }

  if (fn->returnType == NULL && !fn->broken) {
    typchkErrorAtTokenFmt(&fn->name, "'%.*s' needs a return type.",
                          fn->name.length, fn->name.start);
    ok = false;
  }
  Type *returnType = fn->returnType != NULL
                         ? typchkResolveTypeIn(env, fn->returnType, true)
                     : fn->broken ? typeUnknown()
                                  : NULL;

  typchkLeaveGenericParams(env, previousCount);

  fn->isReported = fn->isReported || typchkMuteDepth == 0;

  if (fillsUnknown)
    return typeFunction(paramTypes, fn->arity,
                        returnType != NULL ? returnType : typeUnknown());

  if (!ok)
    return NULL;
  return typeFunction(paramTypes, fn->arity, returnType);
}

static Type *typchkResolveFunctionSignature(TypeEnv *env, FunctionNode *fn) {
  return typchkResolveSignature(env, fn, /*fillsUnknown=*/false);
}

// The signature to check a body against when the function has none because of a
// type error, with the unknown type for what is missing. A type error in the
// signature is reported here when nothing did before.
static Type *typchkSignatureForBody(TypeEnv *env, FunctionNode *fn) {
  int muted = fn->isReported ? 1 : 0;

  typchkMuteDepth += muted;
  Type *type = typchkResolveSignature(env, fn, /*fillsUnknown=*/true);
  typchkMuteDepth -= muted;
  return type;
}

// A type alias declaration waiting to be resolved. Aliases may reference
// each other in any order, so they're collected first and resolved
// on demand, depth first.
typedef struct {
  AstNode *node;
  bool resolving;
  bool resolved;
} UnresolvedTypeAlias;

static void typchkResolvePendingAlias(TypeEnv *env,
                                      UnresolvedTypeAlias *unresolvedAlias,
                                      int count, int index);

static void typchkRegisterGenericAlias(TypeEnv *env, Token name, int paramCount,
                                       Type **params, Type *target, int def) {
  if (env->genericAliasCount == env->genericAliasCapacity) {
    env->genericAliasCapacity =
        env->genericAliasCapacity < 8 ? 8 : env->genericAliasCapacity * 2;
    env->genericAliases = (GenericAlias *)realloc(
        env->genericAliases,
        sizeof(GenericAlias) * (size_t)env->genericAliasCapacity);

    if (env->genericAliases == NULL) {
      fprintf(stderr, "realloc failed in typchkRegisterGenericAlias\n");
      exit(1);
    }
  }

  GenericAlias *alias = &env->genericAliases[env->genericAliasCount++];
  alias->name = internTokenName(name);
  alias->paramCount = paramCount;
  alias->params = params;
  alias->target = target;
  alias->def = def;
}

// Resolves any alias `typeAnnotation` names before it is itself resolved,
// so an alias declared later in the file still works.
static void typchkResolveAliasDependencies(TypeEnv *env,
                                           UnresolvedTypeAlias *unresolvedAlias,
                                           int count, AstNode *typeAnnotation) {
  if (typeAnnotation == NULL)
    return;

  if (typeAnnotation->kind == NODE_TYPE_FUNCTION) {
    TypeFunctionNode *fn = &typeAnnotation->as.typeFunction;
    for (int i = 0; i < fn->paramCount; i++) {
      typchkResolveAliasDependencies(env, unresolvedAlias, count,
                                     fn->paramTypes[i]);
    }
    typchkResolveAliasDependencies(env, unresolvedAlias, count, fn->returnType);
    return;
  }

  if (typeAnnotation->kind == NODE_TYPE_LIST) {
    typchkResolveAliasDependencies(env, unresolvedAlias, count,
                                   typeAnnotation->as.typeList.elementType);
    return;
  }

  if (typeAnnotation->kind == NODE_TYPE_ARRAY) {
    typchkResolveAliasDependencies(env, unresolvedAlias, count,
                                   typeAnnotation->as.typeArray.elementType);
    return;
  }

  if (typeAnnotation->kind == NODE_TYPE_TUPLE) {
    TypeTupleNode *tuple = &typeAnnotation->as.typeTuple;
    for (int i = 0; i < tuple->count; i++) {
      typchkResolveAliasDependencies(env, unresolvedAlias, count,
                                     tuple->itemTypes[i]);
    }
    return;
  }

  TypeNode *t = &typeAnnotation->as.type_;

  for (int i = 0; i < t->genericArgCount; i++) {
    typchkResolveAliasDependencies(env, unresolvedAlias, count,
                                   t->genericArgs[i]);
  }

  for (int i = 0; i < count; i++) {
    Token alias = declFullName(unresolvedAlias[i].node->as.typeAlias.name);
    Token used = declFullName(t->name);

    if (tokensEqual(&alias, &used)) {
      typchkResolvePendingAlias(env, unresolvedAlias, count, i);
      return;
    }
  }
}

static void typchkResolvePendingAlias(TypeEnv *env,
                                      UnresolvedTypeAlias *unresolvedAlias,
                                      int count, int index) {
  UnresolvedTypeAlias *alias = &unresolvedAlias[index];
  TypeAliasNode *decl = &alias->node->as.typeAlias;

  if (alias->resolved)
    return;

  if (alias->resolving) {
    typchkErrorAtTokenFmt(&decl->name, "Type alias '%.*s' is circular.",
                          decl->name.length, decl->name.start);
    alias->resolved = true;
    return;
  }

  alias->resolving = true;
  typchkResolveAliasDependencies(env, unresolvedAlias, count, decl->target);
  alias->resolving = false;
  alias->resolved = true;

  // The declaration is recorded before its target, so the names in the target
  // are inside it. It gets the target as its type afterwards.
  int def = typchkAddTopLevelDef(env, decl->name, NULL, DEF_TYPE_ALIAS,
                                 decl->nameSpan, alias->node->span);
  InfoRef outer = typchkEnterDef(env, def);

  if (decl->genericParamCount > 0) {
    Type **placeholders = (Type **)typesAllocRaw(
        (size_t)decl->genericParamCount * sizeof(Type *));
    int previousCount = typchkEnterGenericParams(
        env, decl->genericParams, decl->genericParamSpans, def,
        alias->node->span, decl->genericBounds, /*isLength=*/NULL,
        decl->genericParamCount, 0, false, placeholders, false);
    Type *target = typchkResolveType(env, decl->target);
    typchkLeaveGenericParams(env, previousCount);

    env->_infoParent = outer;
    typchkAddDef(env, decl->name, target, DEF_TYPE_ALIAS, decl->nameSpan,
                 alias->node->span);
    typchkRegisterGenericAlias(env, decl->name, decl->genericParamCount,
                               placeholders, target, def);
    return;
  }

  Type *target = typchkResolveType(env, decl->target);

  env->_infoParent = outer;
  typchkAddDef(env, decl->name, target, DEF_TYPE_ALIAS, decl->nameSpan,
               alias->node->span);

  if (target != NULL) {
    typchkTypeEnvRegisterAlias(env, decl->name, target);
    env->aliases[env->aliasCount - 1].def = def;
  }
}

static void typchkResolveStructFields(TypeEnv *env, AstNode *node) {
  StructNode *struct_ = &node->as.struct_;
  Type *structType = typchkTypeEnvLookupStruct(env, struct_->name);

  if (structType == NULL)
    return;

  // A generic struct's fields are written with its parameters in scope
  int previousCount = env->_genericParamCount;

  if (struct_->genericParamCount > 0) {
    Type **params = typeGenerics(structType)->genericParams;

    if (params == NULL) {
      params = (Type **)typesAllocRaw((size_t)struct_->genericParamCount *
                                      sizeof(Type *));
      typchkEnterGenericParams(
          env, struct_->genericParams, struct_->genericParamSpans,
          typeStructDef(structType), node->span, /*bounds=*/NULL,
          /*isLength=*/NULL, struct_->genericParamCount, 0, false, params,
          false);
    } else {
      for (int i = 0; i < struct_->genericParamCount; i++) {
        typchkBindGenericParam(env, struct_->genericParams[i],
                               &struct_->genericParamSpans[i], params[i],
                               typeStructDef(structType), node->span);
      }
    }
  }

  UninternedTypeMember *fields =
      struct_->fieldCount > 0
          ? (UninternedTypeMember *)typesAllocRaw(struct_->fieldCount *
                                                  sizeof(UninternedTypeMember))
          : NULL;
  // Where each field is declared. Nothing is recorded when `env` records
  // nothing.
  int *fieldDefs =
      struct_->fieldCount > 0 && env->_info != NULL
          ? (int *)typesAllocRaw((size_t)struct_->fieldCount * sizeof(int))
          : NULL;
  InfoRef outer = typchkEnterDef(env, typeStructDef(structType));

  bool ok = true;
  for (int i = 0; i < struct_->fieldCount; i++) {
    VarDeclNode *field = &struct_->fields[i];

    if (field->declaredType == NULL && node->broken) {
      ok = false;
      continue;
    }

    if (field->declaredType == NULL) {
      typchkErrorAtTokenFmt(&field->name, "Field '%.*s' needs a type.",
                            field->name.length, field->name.start);
      ok = false;
      continue;
    }

    Type *fieldType = typchkResolveType(env, field->declaredType);

    if (fieldDefs != NULL)
      fieldDefs[i] = typchkAddDef(env, field->name, fieldType, DEF_FIELD,
                                  field->nameSpan, field->span);

    if (fieldType == NULL) {
      ok = false;
      continue;
    }

    fields[i].name = field->name;
    fields[i].type = fieldType;
  }

  env->_infoParent = outer;
  typchkLeaveGenericParams(env, previousCount);

  if (ok) {
    typeStructSetFields(structType, fields, struct_->fieldCount);

    for (int i = 0; i < struct_->fieldCount; i++)
      typeStructSetFieldPublic(structType, i, struct_->fields[i].isPublic);

    for (int i = 0; fieldDefs != NULL && i < struct_->fieldCount; i++)
      typeStructSetFieldDef(structType, i, fieldDefs[i]);
  } else {
    typeDeclaredMarkUnresolvedMembers(structType);
  }

  if (node->broken)
    typeDeclaredMarkUnresolvedMembers(structType);
}

// Resolves the types of the values each variant holds
static const TupleComparison *
typchkTupleComparison(TypeEnv *env, Token *op, Type *compared, Type *tuple);

// Decides whether the enum gets a generated `equals`, and records how it
// compares each value. After every impl is registered, since a value can have
// an `impl Eq`.
static void typchkPlanEnumEquals(TypeEnv *env, EnumNode *enum_) {
  Type *type = typchkTypeEnvLookupDeclared(env, enum_->name);

  if (!typeIsEnum(type) ||
      typeEnumData(type)->variantCount != enum_->variantCount)
    return;

  if (!typeEnumHasValues(type)) {
    enum_->generateEquals = true;
    return;
  }

  InternedName eq = internTokenName(tokenFromCString("Eq"));

  if (!typchkEnumHasDefaultEq(type) || typeDeclaredImplementsTrait(type, eq))
    return;

  enum_->generateEquals = true;

  for (int i = 0; i < enum_->variantCount; i++) {
    EnumVariantNode *variant = &enum_->variants[i];
    const VariantValues *values = &typeEnumData(type)->variantValues[i];

    if (values->count == 0)
      continue;

    variant->valueEquals = (TupleItemComparison *)astAllocRaw(
        (size_t)values->count * sizeof(TupleItemComparison));

    for (int j = 0; j < values->count; j++) {
      Type *valueType = values->types[j];
      TupleItemComparison *item = &variant->valueEquals[j];
      item->tuple = NULL;
      item->traitDispatch = NULL;

      if (valueType->kind == TYPE_TUPLE)
        item->tuple = typchkTupleComparison(env, &enum_->name, type, valueType);
      else if (typchkIsTraitOperand(valueType) &&
               !typchkEnumComparesByIdentity(valueType))
        item->traitDispatch =
            operatorTraitFor(TOKEN_EQUAL_EQUAL, /*isUnary=*/false);
    }
  }
}

static void typchkResolveEnumValues(TypeEnv *env, AstNode *node) {
  EnumNode *enum_ = &node->as.enum_;
  Type *type = typchkTypeEnvLookupDeclared(env, enum_->name);

  // A repeated variant or a taken name was already reported
  if (!typeIsEnum(type) ||
      typeEnumData(type)->variantCount != enum_->variantCount)
    return;

  bool hasValues = false;
  for (int i = 0; i < enum_->variantCount; i++)
    hasValues = hasValues || enum_->variants[i].valueCount > 0;

  if (!hasValues)
    return;

  // A generic enum's values are written with its parameters in scope
  int previousCount = env->_genericParamCount;
  Type **params = typeGenerics(type)->genericParams;

  for (int i = 0; params != NULL && i < enum_->genericParamCount; i++) {
    typchkBindGenericParam(env, enum_->genericParams[i],
                           &enum_->genericParamSpans[i], params[i],
                           typeEnumDef(type), node->span);
  }

  VariantValues *values = (VariantValues *)typesAllocRaw(
      (size_t)enum_->variantCount * sizeof(VariantValues));

  for (int i = 0; i < enum_->variantCount; i++) {
    EnumVariantNode *variant = &enum_->variants[i];
    values[i].count = variant->valueCount;
    values[i].names = NULL;
    values[i].types = NULL;
    values[i].defs = NULL;

    if (variant->valueCount == 0)
      continue;

    values[i].types =
        (Type **)typesAllocRaw((size_t)variant->valueCount * sizeof(Type *));

    if (variant->isNamed) {
      values[i].names = (InternedName *)typesAllocRaw(
          (size_t)variant->valueCount * sizeof(InternedName));
      values[i].defs =
          (int *)typesAllocRaw((size_t)variant->valueCount * sizeof(int));
    }

    InfoRef outer = typchkEnterDef(env, typeEnumVariantDef(type, i));

    for (int j = 0; j < variant->valueCount; j++) {
      values[i].types[j] = typchkResolveType(env, variant->valueTypes[j]);

      if (variant->isNamed) {
        values[i].names[j] = internTokenName(variant->valueNames[j]);

        Span whole = variant->valueNameSpans[j];
        whole.endOffset = variant->valueTypes[j]->span.endOffset;
        whole.endLine = variant->valueTypes[j]->span.endLine;
        whole.endColumn = variant->valueTypes[j]->span.endColumn;
        values[i].defs[j] =
            typchkAddDef(env, variant->valueNames[j], values[i].types[j],
                         DEF_FIELD, variant->valueNameSpans[j], whole);
      }
    }

    env->_infoParent = outer;
  }

  typchkLeaveGenericParams(env, previousCount);
  typeEnumSetVariantValues(type, values);
}

// Records the parameters of a signature that has no body to declare them
static void typchkAddSignatureParamDefs(TypeEnv *env,
                                        const FunctionNode *method,
                                        Type *methodType, int methodDef) {
  if (!method->isTraitSignature && !method->isNative)
    return;

  InfoRef outer = typchkEnterDef(env, methodDef);

  for (int i = 0; i < method->arity; i++)
    typchkAddDef(env, method->params[i], methodType->as.function.paramTypes[i],
                 DEF_PARAMETER, method->paramNameSpans[i],
                 method->paramSpans[i]);

  env->_infoParent = outer;
}

static void typchkResolveTraitMethods(TypeEnv *env, AstNode *node) {
  TraitNode *trait_ = &node->as.trait_;

  for (int i = 0; i < trait_->methodCount; i++) {
    FunctionNode *method = trait_->methods[i];

    if (!method->broken)
      continue;

    typchkHasBrokenTraitMethod = true;
    typchkAssumeInstanceMethod(method);
  }
  Type *traitType = typchkTypeEnvLookupTrait(env, trait_->name);

  if (traitType == NULL)
    return;

  bool ok = true;

  if (trait_->hasSupertrait) {
    Type *supertraitType = typchkTypeEnvLookupTrait(env, trait_->supertrait);

    if (supertraitType == NULL) {
      typchkErrorAtTokenFmt(&trait_->supertrait, "Unknown trait '%.*s'.",
                            trait_->supertrait.length,
                            trait_->supertrait.start);
      ok = false;
    } else if (typeTraitGenericParamCount(supertraitType) > 0) {
      typchkErrorAtTokenFmt(&trait_->supertrait,
                            "A supertrait with type parameters isn't "
                            "supported yet.");
      ok = false;
    } else {
      typeTraitSetSupertrait(traitType, supertraitType->as.trait_.name);
    }

    if (supertraitType != NULL)
      typchkRecordUseOfDef(env, trait_->supertraitSpan,
                           typeTraitDef(supertraitType));
  }

  int staticCount = 0, instanceCount = 0;
  for (int i = 0; i < trait_->methodCount; i++) {
    if (trait_->methods[i]->hasSelf)
      instanceCount++;
    else
      staticCount++;
  }

  UninternedTypeMember *staticMethods =
      staticCount > 0 ? (UninternedTypeMember *)typesAllocRaw(
                            staticCount * sizeof(UninternedTypeMember))
                      : NULL;
  UninternedTypeMember *instanceMethods =
      instanceCount > 0 ? (UninternedTypeMember *)typesAllocRaw(
                              instanceCount * sizeof(UninternedTypeMember))
                        : NULL;

  // The trait's parameters stand for the impl's arguments, so a method's own
  // parameters are numbered after them
  int paramCount = trait_->genericParamCount;
  Type **params =
      paramCount > 0
          ? (Type **)typesAllocRaw((size_t)paramCount * sizeof(Type *))
          : NULL;
  int previousParamCount = typchkEnterGenericParams(
      env, trait_->genericParams, trait_->genericParamSpans,
      typeTraitDef(traitType), node->span, /*bounds=*/NULL,
      /*isLength=*/NULL, paramCount, 0, false, params, false);
  Type **previousImplTypes = env->_implGenericTypes;
  int previousImplCount = env->_implGenericCount;
  env->_implGenericTypes = params;
  env->_implGenericCount = paramCount;

  int *staticDefs =
      staticCount > 0 ? (int *)typesAllocRaw(staticCount * sizeof(int)) : NULL;
  int *instanceDefs = instanceCount > 0
                          ? (int *)typesAllocRaw(instanceCount * sizeof(int))
                          : NULL;

  InfoRef outerDef = typchkEnterDef(env, typeTraitDef(traitType));

  int staticIndex = 0, instanceIndex = 0;
  for (int i = 0; i < trait_->methodCount; i++) {
    FunctionNode *method = trait_->methods[i];
    Type *methodType = typchkResolveFunctionSignature(env, method);

    if (methodType == NULL) {
      ok = false;
      continue;
    }

    int def = typchkAddDef(env, method->name, methodType, DEF_METHOD,
                           method->nameSpan, astFunctionSpan(method));
    typchkAddSignatureParamDefs(env, method, methodType, def);

    if (method->hasSelf) {
      instanceMethods[instanceIndex].name = method->name;
      instanceMethods[instanceIndex].type = methodType;
      instanceDefs[instanceIndex] = def;
      instanceIndex++;
    } else {
      staticMethods[staticIndex].name = method->name;
      staticMethods[staticIndex].type = methodType;
      staticDefs[staticIndex] = def;
      staticIndex++;
    }
  }

  env->_infoParent = outerDef;

  env->_implGenericTypes = previousImplTypes;
  env->_implGenericCount = previousImplCount;
  typchkLeaveGenericParams(env, previousParamCount);

  if (ok) {
    typeTraitSetMethods(traitType, staticMethods, staticIndex, instanceMethods,
                        instanceIndex);
    typeTraitSetMethodDefs(traitType, staticDefs, staticIndex, instanceDefs,
                           instanceIndex);
  } else {
    typeTraitMarkUnresolvedMembers(traitType);
  }
}

// Walks the supertrait chain to identify circular references
static bool typchkTraitSupertraitChainCycles(TypeEnv *env,
                                             InternedName startName) {
  InternedName current = startName;
  int maxSteps = env->traitCount + 1;

  for (int step = 0; step < maxSteps; step++) {
    Type *currentTrait =
        typchkTypeEnvLookupTrait(env, internedNameToToken(current));

    if (currentTrait == NULL || !currentTrait->as.trait_.hasSupertrait)
      return false; // chain ends cleanly, no repeat

    InternedName next = currentTrait->as.trait_.supertraitName;

    if (internedNamesEqual(next, startName))
      return true; // back to where the walk started

    current = next;
  }

  return true; // walked further than there are traits -- must have repeated
}

// Checked once per trait after every trait's own supertrait field has
// been resolved, so a cycle of any length is caught regardless of which
// trait in it happens to be declared first (or checked first).
static void typchkCheckTraitSupertraitCycle(TypeEnv *env, AstNode *node) {
  TraitNode *trait_ = &node->as.trait_;
  if (!trait_->hasSupertrait)
    return;

  Type *traitType = typchkTypeEnvLookupTrait(env, trait_->name);

  // NULL or no supertrait recorded means it already failed to resolve
  // (e.g. "Unknown trait") and was reported there -- nothing to walk.
  if (traitType == NULL || !traitType->as.trait_.hasSupertrait)
    return;

  if (typchkTraitSupertraitChainCycles(env, traitType->as.trait_.name)) {
    typchkErrorAtTokenFmt(&trait_->name,
                          "Trait '%.*s' has a circular supertrait chain.",
                          trait_->name.length, trait_->name.start);
  }
}

// Resolves an impl block's target name to the struct or enum directly, or
// through a type alias. NULL if the name doesn't name either
static Type *typchkResolveImplTarget(TypeEnv *env, Token name) {
  Type *type = typchkTypeEnvLookupDeclared(env, name);
  if (type != NULL)
    return type;

  type = typchkTypeEnvLookupAlias(env, name);

  // An alias of `Box[i64]` names the declaration, not the instance
  return typeIsDeclared(type) ? typeDeclaration(type) : NULL;
}

// Whether the type has the method `name` from a trait, when some code can use
// both that trait and the one `trait` declares
static bool typchkTraitMethodClashes(Type *type, Token name, bool hasSelf,
                                     const Decl *trait) {
  const TypeMethods *methods = typchkMethodsOf(type);
  const TypeMember *members =
      hasSelf ? methods->traitInstanceMethods : methods->traitStaticMethods;
  int count = hasSelf ? methods->traitInstanceMethodCount
                      : methods->traitStaticMethodCount;

  for (int i = 0; i < count; i++) {
    if (internedNameEqualsToken(members[i].name, name) &&
        moduleCanUseBoth(members[i].traitDecl, trait))
      return true;
  }

  return false;
}

// True if the struct or enum has a method of this name, from any impl that
// code using `trait` can use, in the category opposite to `hasSelf`. An
// instance method and a static method share one namespace at run time, so a
// name can't be both
static bool typchkHasOtherCategory(Type *declaredType, Token name, bool hasSelf,
                                   const Decl *trait) {
  Type *own = hasSelf ? typeDeclaredStaticMethodLookup(declaredType, name)
                      : typeDeclaredInstanceMethodLookup(declaredType, name);

  return own != NULL ||
         typchkTraitMethodClashes(declaredType, name, !hasSelf, trait);
}

static void typchkErrorInstanceAndStatic(Token *name, Token *typeName) {
  typchkErrorAtTokenFmt(name,
                        "'%.*s' can't be both an instance method and a static "
                        "method on '%.*s'.",
                        name->length, name->start, typeName->length,
                        typeName->start);
}

// `Name.method()` and `Name::Variant` would read too much alike
static bool typchkRejectVariantName(Type *type, FunctionNode *method) {
  if (method->hasSelf || !typeEnumHasVariant(type, method->name))
    return false;

  typchkErrorAtTokenFmt(&method->name,
                        "'%.*s' is a variant of '%s', so a static method "
                        "can't have that name.",
                        method->name.length, method->name.start,
                        typeToStringUnbound(type));
  return true;
}

// Checks one method of `impl Trait for X` against the trait. Returns the
// method's type with `Self` replaced by the target, or NULL after reporting
// why the method doesn't fit.
static Type *typchkCheckTraitImplMethod(TypeEnv *env, ImplNode *impl,
                                        Type *traitType, Type **traitArgs,
                                        FunctionNode *method,
                                        Type *targetType) {
  Type *requiredType =
      method->hasSelf ? typeTraitInstanceMethodLookup(traitType, method->name)
                      : typeTraitStaticMethodLookup(traitType, method->name);

  if (requiredType == NULL) {
    Type *otherCategory =
        method->hasSelf
            ? typeTraitStaticMethodLookup(traitType, method->name)
            : typeTraitInstanceMethodLookup(traitType, method->name);

    if (otherCategory != NULL) {
      typchkErrorAtTokenFmt(
          &method->name,
          method->hasSelf
              ? "'%.*s' is a static method on trait '%.*s' -- drop 'self'."
              : "'%.*s' is an instance method on trait '%.*s' -- add 'self'.",
          method->name.length, method->name.start, impl->traitName.length,
          impl->traitName.start);
    } else {
      typchkErrorAtTokenFmt(&method->name,
                            "'%.*s' isn't a method defined by trait '%.*s'.",
                            method->name.length, method->name.start,
                            impl->traitName.length, impl->traitName.start);
    }
    return NULL;
  }

  Type *methodType = typchkResolveFunctionSignature(env, method);
  if (methodType == NULL)
    return NULL;

  Type *concreteMethodType = typeSubstituteSelf(methodType, targetType);
  Type *concreteRequiredType = typeSubstituteSelf(
      typeSubstituteGenericParams(requiredType, traitArgs, impl->traitArgCount),
      targetType);

  if (!typeMethodFitsTrait(concreteRequiredType, concreteMethodType)) {
    typchkErrorAtTokenFmt(
        &method->name,
        "'%.*s' doesn't match trait '%.*s': expected %s, got %s.",
        method->name.length, method->name.start, impl->traitName.length,
        impl->traitName.start, typeToStringUnbound(concreteRequiredType),
        typeToStringUnbound(concreteMethodType));
    return NULL;
  }

  return concreteMethodType;
}

// Resolves the arguments after a trait's name in an impl, such as `i64` in
// `impl Source[i64] for Counter`, into `args`. Returns false after reporting
// a wrong number of arguments or an argument that isn't a type.
static bool typchkResolveTraitArgs(TypeEnv *env, ImplNode *impl,
                                   Type *traitType, Type ***args) {
  int expected = typeTraitGenericParamCount(traitType);
  *args = NULL;

  if (impl->traitArgCount != expected) {
    if (expected == 0) {
      typchkErrorAtTokenFmt(&impl->traitName,
                            "'%.*s' has no type parameters, so it takes no "
                            "arguments.",
                            impl->traitName.length, impl->traitName.start);
    } else {
      typchkErrorAtTokenFmt(
          &impl->traitName,
          "'%.*s' takes %d type argument(s), but this impl gives %d.",
          impl->traitName.length, impl->traitName.start, expected,
          impl->traitArgCount);
    }

    return false;
  }

  if (expected == 0)
    return true;

  Type **resolved = (Type **)typesAllocRaw((size_t)expected * sizeof(Type *));
  bool ok = true;

  for (int i = 0; i < expected; i++) {
    resolved[i] = typchkResolveType(env, impl->traitArgs[i]);

    if (resolved[i] == NULL)
      ok = false;
  }

  *args = resolved;
  return ok;
}

// Reports each method the trait requires that the impl block leaves out.
// Returns false if any is missing.
static bool typchkTraitImplHasAllMethods(ImplNode *impl, Type *traitType) {
  bool ok = true;

  // A method that did not parse can be one the trait asks for
  if (typchkHasBrokenTraitMethod)
    return true;

  for (int j = 0; j < impl->methodCount; j++) {
    if (impl->methods[j]->broken)
      return true;
  }

  for (int i = 0; i < typeTraitInstanceMethodCount(traitType); i++) {
    TypeMember required = typeTraitInstanceMethodAt(traitType, i);
    bool found = false;
    for (int j = 0; j < impl->methodCount && !found; j++) {
      found = impl->methods[j]->hasSelf &&
              internedNameEqualsToken(required.name, impl->methods[j]->name);
    }
    if (!found) {
      typchkErrorAtTokenFmt(&impl->traitName,
                            "'%.*s' is missing '%.*s', required by trait "
                            "'%.*s'.",
                            impl->targetName.length, impl->targetName.start,
                            required.name.length,
                            internedNameChars(required.name),
                            impl->traitName.length, impl->traitName.start);
      ok = false;
    }
  }
  for (int i = 0; i < typeTraitStaticMethodCount(traitType); i++) {
    TypeMember required = typeTraitStaticMethodAt(traitType, i);
    bool found = false;
    for (int j = 0; j < impl->methodCount && !found; j++) {
      found = !impl->methods[j]->hasSelf &&
              internedNameEqualsToken(required.name, impl->methods[j]->name);
    }
    if (!found) {
      typchkErrorAtTokenFmt(&impl->traitName,
                            "'%.*s' is missing '%.*s', required by trait "
                            "'%.*s'.",
                            impl->targetName.length, impl->targetName.start,
                            required.name.length,
                            internedNameChars(required.name),
                            impl->traitName.length, impl->traitName.start);
      ok = false;
    }
  }

  return ok;
}

static void typchkRegisterListOrArrayImpl(TypeEnv *env, AstNode *node,
                                          Type *traitType);

// The method `name` that a built-in type has from a trait, when some code can
// use both that trait and the one `trait` declares
static const PrimitiveMethod *
typchkPrimitiveTraitMethodClash(TypeEnv *env, const char *owner, Token name,
                                const Decl *trait) {
  for (int i = 0; i < env->primitiveMethodCount; i++) {
    const PrimitiveMethod *method = &env->primitiveMethods[i];

    if (method->isTrait && strcmp(method->owner, owner) == 0 &&
        internedNameEqualsToken(method->name, name) &&
        moduleCanUseBoth(method->traitDecl, trait))
      return method;
  }

  return NULL;
}

// Whether a program is being checked, and the struct or enum `type` belongs to
// the standard library. A program can give it its own traits and nothing else,
// so that two projects never add the same thing.
static bool typchkIsStandardForProgram(TypeEnv *env, Type *type) {
  const struct Module *module = typeDeclaredModule(type);
  return !env->_isStdlib && module != NULL && moduleIsStandard(module);
}

// `impl Trait for string { ... }`. Only the standard library can write one.
static void typchkRegisterPrimitiveTraitImpl(TypeEnv *env, AstNode *node,
                                             Type *traitType, Type *primitive) {
  ImplNode *impl = &node->as.impl;
  Token target = impl->targetName;

  // A program can implement the traits it declares, and no others
  if (!env->_isStdlib && typeTraitIsBuiltin(traitType)) {
    typchkErrorAtTokenFmt(
        &impl->traitName,
        "Only the standard library can implement '%.*s' for '%.*s'.",
        impl->traitName.length, impl->traitName.start, target.length,
        target.start);
    return;
  }

  const char *owner = typchkPrimitiveOwner(primitive);
  assert(owner != NULL);

  InternedName traitName = internTokenName(impl->traitName);

  Type **traitArgs;

  if (!typchkResolveTraitArgs(env, impl, traitType, &traitArgs))
    return;

  if (typchkPrimitiveImplements(env, owner, traitName)) {
    typchkErrorAtTokenFmt(&impl->traitName, "'%.*s' already implements '%.*s'.",
                          target.length, target.start, impl->traitName.length,
                          impl->traitName.start);
    return;
  }

  impl->primitiveOwner = owner;

  typchkRecordImplTargetUse(env, impl);

  bool ok = true;
  int methodCountBefore = env->primitiveMethodCount;

  env->_currentPrimitiveOwner = owner;
  env->_currentImplSelfType = primitive;

  for (int i = 0; i < impl->methodCount; i++) {
    FunctionNode *method = impl->methods[i];

    Type *concreteMethodType = typchkCheckTraitImplMethod(
        env, impl, traitType, traitArgs, method, primitive);

    if (concreteMethodType == NULL) {
      // A signature that did not parse doesn't count against the block
      ok = ok && (method->broken || typchkHasBrokenTraitMethod);
      continue;
    }

    const PrimitiveMethod *provided = typchkPrimitiveTraitMethodClash(
        env, owner, method->name, impl->traitName.decl);

    if (typchkPrimitiveTraitMethodLookup(env, owner, method->name,
                                         &traitName) != NULL) {
      typchkErrorAtTokenFmt(&method->name,
                            "'%.*s' is already declared in this impl.",
                            method->name.length, method->name.start);
      ok = false;
      continue;
    }

    if (provided != NULL && !provided->hasSelf && !method->hasSelf) {
      typchkErrorAtTokenFmt(&method->name,
                            "'%.*s' is already provided to '%.*s' by another "
                            "trait.",
                            method->name.length, method->name.start,
                            target.length, target.start);
      ok = false;
      continue;
    }

    if (provided != NULL && provided->hasSelf != method->hasSelf) {
      typchkErrorInstanceAndStatic(&method->name, &target);
      ok = false;
      continue;
    }

    // Inherent methods on a primitive are all instance methods
    if (!method->hasSelf &&
        typchkPrimitiveMethodLookup(env, owner, method->name) != NULL) {
      typchkErrorInstanceAndStatic(&method->name, &target);
      ok = false;
      continue;
    }

    int def = typchkAddPrimitiveMethodDef(env, impl, primitive, method,
                                          concreteMethodType);
    typchkLinkTraitMethod(env, def, traitType, method);
    typchkPrimitiveTraitMethodAdd(env, owner, method->name, concreteMethodType,
                                  method->hasSelf, traitName,
                                  impl->traitName.decl, def);
  }

  env->_currentImplSelfType = NULL;
  env->_currentPrimitiveOwner = NULL;

  if (!typchkTraitImplHasAllMethods(impl, traitType))
    ok = false;

  // A block that fails registers nothing
  if (ok)
    typchkPrimitiveImplementsAdd(env, owner, traitName, traitArgs);
  else {
    env->primitiveMethodCount = methodCountBefore;
  }
}

static void typchkRegisterTraitImpl(TypeEnv *env, AstNode *node) {
  ImplNode *impl = &node->as.impl;

  Type *traitType = typchkTypeEnvLookupTrait(env, impl->traitName);

  if (traitType == NULL) {
    typchkErrorAtTokenFmt(&impl->traitName, "Unknown trait '%.*s'.",
                          impl->traitName.length, impl->traitName.start);
    return;
  }

  typchkRecordUseOfDef(env, impl->traitNameSpan, typeTraitDef(traitType));

  if (typeTraitHasUnresolvedMembers(traitType))
    return; // already reported once, at the trait's own declaration

  if (impl->targetKind != IMPL_TARGET_NAME) {
    typchkRegisterListOrArrayImpl(env, node, traitType);
    return;
  }

  Type *targetType = typchkResolveImplTarget(env, impl->targetName);

  if (targetType == NULL) {
    Type *primitive = typchkBuiltinTypeNamed(&impl->targetName);

    if (primitive != NULL) {
      typchkRegisterPrimitiveTraitImpl(env, node, traitType, primitive);
    } else {
      typchkErrorAtTokenFmt(&impl->targetName, "Unknown type '%.*s'.",
                            impl->targetName.length, impl->targetName.start);
    }

    return;
  }

  if (typeTraitIsBuiltin(traitType) &&
      typchkIsStandardForProgram(env, targetType)) {
    typchkErrorAtTokenFmt(
        &impl->traitName,
        "Only the standard library can implement '%.*s' for '%.*s'.",
        impl->traitName.length, impl->traitName.start, impl->targetName.length,
        impl->targetName.start);
    impl->isRejected = true;
    return;
  }

  impl->targetType = targetType;

  int declaredCount = typeDeclaredGenericParamCount(targetType);

  if (declaredCount > 0 && !impl->hasHeader) {
    typchkErrorAtTokenFmt(
        &impl->targetName,
        "'%.*s' takes %d type parameter(s), so list them after 'impl', as in "
        "'impl[T] %.*s for %.*s[T]'.",
        impl->targetName.length, impl->targetName.start, declaredCount,
        impl->traitName.length, impl->traitName.start, impl->targetName.length,
        impl->targetName.start);
    return;
  }

  if (declaredCount != impl->genericParamCount) {
    typchkErrorAtTokenFmt(&impl->targetName,
                          "'%.*s' takes %d type parameter(s), but this impl "
                          "declares %d.",
                          impl->targetName.length, impl->targetName.start,
                          declaredCount, impl->genericParamCount);
    return;
  }

  InternedName traitName = internTokenName(impl->traitName);

  // The impl's own parameters stand for the struct's, in order. The bounds
  // are the impl's, plus any the struct declares.
  Type **implParams =
      declaredCount > 0
          ? (Type **)typesAllocRaw((size_t)declaredCount * sizeof(Type *))
          : NULL;
  int previousGenericCount = typchkEnterGenericParams(
      env, impl->genericParams, impl->genericParamSpans, /*ownerDef=*/-1,
      node->span, impl->genericBounds, /*isLength=*/NULL, declaredCount, 0,
      false, implParams, false);
  typchkInheritStructBounds(targetType, implParams, declaredCount);

  // The parameters written again after the struct's name
  for (int i = 0; impl->targetParamSpans != NULL && i < declaredCount; i++)
    typchkRecordUseOfDef(
        env, impl->targetParamSpans[i],
        typchkTypeEnvLookupGenericParamDef(env, impl->genericParams[i]));

  Type **previousImplTypes = env->_implGenericTypes;
  int previousImplCount = env->_implGenericCount;
  env->_implGenericTypes = implParams;
  env->_implGenericCount = declaredCount;

  Type *selfType =
      declaredCount > 0
          ? typeDeclaredInstance(targetType, implParams, declaredCount)
          : targetType;

  Type **traitArgs;

  env->_traitArgsSelfType = targetType;
  bool argsOk = typchkResolveTraitArgs(env, impl, traitType, &traitArgs);
  env->_traitArgsSelfType = NULL;

  if (!argsOk) {
    env->_implGenericTypes = previousImplTypes;
    env->_implGenericCount = previousImplCount;
    typchkLeaveGenericParams(env, previousGenericCount);
    return;
  }

  int traitParamCount = typeTraitGenericParamCount(traitType);
  InternedName key = typchkImplKey(traitName, traitArgs, traitParamCount);
  bool repeated = false;

  if (typeDeclaredTraitImplCount(targetType, traitName) > 0)
    env->hasSeveralImpls = true;

  // A trait with type parameters can be implemented again with other arguments
  for (int i = 0; i < typeDeclaredTraitImplCount(targetType, traitName); i++) {
    Type **other =
        typeDeclaredTraitImplArgsAt(targetType, traitName, i, traitParamCount);
    bool same = declaredCount == 0 && traitParamCount > 0 && other != NULL;

    for (int k = 0; same && k < traitParamCount; k++)
      same = typesEqual(other[k], traitArgs[k]);

    repeated = repeated || same || traitParamCount == 0 || declaredCount > 0;
  }

  if (repeated) {
    InternedName shown = declaredCount > 0 ? traitName : key;

    impl->isRejected = true;
    typchkErrorAtTokenFmt(&impl->traitName, "'%.*s' already implements '%.*s'.",
                          impl->targetName.length, impl->targetName.start,
                          shown.length, internedNameChars(shown));
    env->_implGenericTypes = previousImplTypes;
    env->_implGenericCount = previousImplCount;
    typchkLeaveGenericParams(env, previousGenericCount);
    return;
  }

  bool ok = true;

  typchkRecordImplTargetUse(env, impl);

  // Register the impl's target type e.g. struct for `Self`
  typchkTypeEnvSetImplTargetType(env, targetType);
  env->_currentImplSelfType = declaredCount > 0 ? selfType : NULL;

  for (int i = 0; i < impl->methodCount; i++) {
    FunctionNode *method = impl->methods[i];

    Type *concreteMethodType = typchkCheckTraitImplMethod(
        env, impl, traitType, traitArgs, method, selfType);

    if (concreteMethodType == NULL) {
      // A signature that did not parse doesn't count against the block
      ok = ok && (method->broken || typchkHasBrokenTraitMethod);
      continue;
    }

    if (typchkRejectVariantName(targetType, method)) {
      ok = false;
      continue;
    }

    // Two traits can share an instance method's name. A static method has no
    // value to pick the trait by, so its name has to be one trait's alone
    if (!method->hasSelf &&
        typchkTraitMethodClashes(targetType, method->name, /*hasSelf=*/false,
                                 impl->traitName.decl)) {
      typchkErrorAtTokenFmt(&method->name,
                            "'%.*s' is already provided to '%.*s' by another "
                            "trait.",
                            method->name.length, method->name.start,
                            impl->targetName.length, impl->targetName.start);
      ok = false;
      continue;
    }

    if (typeDeclaredTraitMethodOf(targetType, key, method->name,
                                  method->hasSelf) != NULL) {
      typchkErrorAtTokenFmt(&method->name,
                            "'%.*s' is already declared in this impl.",
                            method->name.length, method->name.start);
      ok = false;
      continue;
    }

    if (typchkHasOtherCategory(targetType, method->name, method->hasSelf,
                               impl->traitName.decl)) {
      typchkErrorInstanceAndStatic(&method->name, &impl->targetName);
      ok = false;
      continue;
    }

    int def = typchkAddMethodDef(env, targetType, method, concreteMethodType);
    typchkLinkTraitMethod(env, def, traitType, method);
    TypeMember *member = typeDeclaredAddTraitMethod(
        targetType, key, method->name, concreteMethodType, method->hasSelf);
    member->def = def;
    member->traitDecl = impl->traitName.decl;
  }

  typchkTypeEnvSetImplTargetType(env, NULL);
  env->_currentImplSelfType = NULL;
  env->_implGenericTypes = previousImplTypes;
  env->_implGenericCount = previousImplCount;
  typchkLeaveGenericParams(env, previousGenericCount);

  if (!typchkTraitImplHasAllMethods(impl, traitType))
    ok = false;

  if (!ok)
    return;

  typeDeclaredMarkTraitImplementedGeneric(targetType, traitName, traitArgs,
                                          implParams);

  // The compiler names the impl's methods by the key when it isn't the trait
  if (!internedNamesEqual(key, traitName)) {
    char *text = (char *)astAllocRaw((size_t)key.length + 1);
    memcpy(text, internedNameChars(key), (size_t)key.length);
    text[key.length] = '\0';
    impl->traitKey = text;
  }
}

static void typchkCheckTraitSupertraitSatisfied(TypeEnv *env, AstNode *node) {
  ImplNode *impl = &node->as.impl;
  if (!impl->hasTraitName)
    return;

  Type *traitType = typchkTypeEnvLookupTrait(env, impl->traitName);
  if (traitType == NULL || !traitType->as.trait_.hasSupertrait)
    return;

  Type *targetType = typchkResolveImplTarget(env, impl->targetName);
  InternedName traitName = internTokenName(impl->traitName);
  InternedName supertraitName = traitType->as.trait_.supertraitName;
  bool implementsSupertrait;

  if (targetType == NULL) {
    Type *primitive = typchkBuiltinTypeNamed(&impl->targetName);
    const char *owner =
        primitive != NULL ? typchkPrimitiveOwner(primitive) : NULL;

    if (impl->targetKind == IMPL_TARGET_LIST)
      owner = "list";
    else if (impl->targetKind == IMPL_TARGET_ARRAY)
      owner = "array";
    else if (impl->targetKind == IMPL_TARGET_TUPLE)
      owner = tupleOwnerName(impl->tupleItemCount);

    // Anything else was already reported
    if (owner == NULL || !typchkPrimitiveImplements(env, owner, traitName))
      return;

    PrimitiveTraitImpl *registered =
        typchkFindPrimitiveTraitImpl(env, owner, traitName);

    // A list or array impl is judged with its own parameters, so
    // `impl[T: Ord] Ord for [T]` is met by `impl[T: Eq] Eq for [T]`
    implementsSupertrait =
        registered->receiver != NULL
            ? typchkListFillsTrait(env, registered->receiver, supertraitName)
            : typchkPrimitiveImplements(env, owner, supertraitName);
  } else {
    if (!typeDeclaredImplementsTrait(targetType, traitName))
      return;

    implementsSupertrait =
        typchkTypeImplementsTrait(env, targetType, supertraitName);
  }

  if (!implementsSupertrait) {
    typchkErrorAtTokenFmt(
        &impl->traitName,
        "'%.*s' also needs 'impl %.*s for %.*s' -- '%.*s' requires it.",
        impl->targetName.length, impl->targetName.start,
        traitType->as.trait_.supertraitName.length,
        internedNameChars(traitType->as.trait_.supertraitName),
        impl->targetName.length, impl->targetName.start, impl->traitName.length,
        impl->traitName.start);
  }
}

// Registers the methods of an impl block on a primitive type, such as
// `impl string { ... }`. Only the standard library can add methods to one.
static void typchkRegisterPrimitiveImplMethods(TypeEnv *env, AstNode *node,
                                               Type *primitive) {
  ImplNode *impl = &node->as.impl;
  Token target = impl->targetName;

  if (!env->_isStdlib) {
    typchkErrorAtTokenFmt(
        &target, "Only the standard library can add methods to '%.*s'.",
        target.length, target.start);
    return;
  }

  const char *owner = typchkPrimitiveOwner(primitive);
  assert(owner != NULL);

  impl->primitiveOwner = owner;

  typchkRecordImplTargetUse(env, impl);

  env->_currentPrimitiveOwner = owner;
  env->_currentImplSelfType = primitive;

  for (int i = 0; i < impl->methodCount; i++) {
    FunctionNode *method = impl->methods[i];

    if (!method->hasSelf) {
      typchkErrorAtTokenFmt(
          &method->name, "Static methods on '%s' aren't supported yet.", owner);
      continue;
    }

    Type *methodType = typchkResolveFunctionSignature(env, method);

    if (methodType == NULL)
      continue; // already reported

    if (typchkPrimitiveMethodLookup(env, owner, method->name) != NULL) {
      typchkErrorAtTokenFmt(&method->name,
                            "'%.*s' is already declared on '%s'.",
                            method->name.length, method->name.start, owner);
      continue;
    }

    // A trait's instance method of this name is shadowed, which is fine. A
    // static one would share the name at run time
    PrimitiveMethod *traitMethod =
        typchkPrimitiveTraitMethodLookup(env, owner, method->name, NULL);

    if (traitMethod != NULL && !traitMethod->hasSelf) {
      typchkErrorInstanceAndStatic(&method->name, &target);
      continue;
    }

    typchkPrimitiveMethodAdd(
        env, owner, method->name, methodType, method->isPublic,
        typchkAddPrimitiveMethodDef(env, impl, primitive, method, methodType));
  }

  env->_currentImplSelfType = NULL;
  env->_currentPrimitiveOwner = NULL;
}

// The index of `name` among the parameters a list or array impl declares, or
// -1.
static int typchkImplParamNamed(const ImplNode *impl, const Token *name) {
  for (int i = 0; i < impl->genericParamCount; i++) {
    if (impl->genericParams[i].length == name->length &&
        memcmp(impl->genericParams[i].start, name->start,
               (size_t)name->length) == 0)
      return i;
  }

  return -1;
}

// How the impl would be written with its parameters declared
static const char *typchkImplExample(const ImplNode *impl) {
  if (impl->targetKind == IMPL_TARGET_TUPLE)
    return "impl[A, B] (A, B)";

  return impl->targetKind == IMPL_TARGET_LIST ? "impl[T] [T]"
                                              : "impl[T, const N] [T; N]";
}

// Checks that a tuple impl gives each item its own declared type parameter,
// and declares nothing else.
static bool typchkCheckTupleImplNames(ImplNode *impl) {
  if (impl->tupleItemCount > MAX_TUPLE_IMPL_ITEMS) {
    typchkErrorAtTokenFmt(&impl->targetName,
                          "An impl can be for a tuple of up to %d items.",
                          MAX_TUPLE_IMPL_ITEMS);
    return false;
  }

  for (int i = 0; i < impl->tupleItemCount; i++) {
    Token *item = &impl->tupleItems[i];
    int index = typchkImplParamNamed(impl, item);

    if (index < 0 && typchkBuiltinTypeNamed(item) != NULL) {
      typchkErrorAtTokenFmt(item,
                            "'%.*s' is a type. An impl names the item type "
                            "with a type parameter, as in '%s'.",
                            item->length, item->start, typchkImplExample(impl));
      return false;
    }

    if (index < 0) {
      typchkErrorAtTokenFmt(item,
                            "'%.*s' isn't declared. Declare it after 'impl', "
                            "as in '%s'.",
                            item->length, item->start, typchkImplExample(impl));
      return false;
    }

    if (impl->genericIsConst[index]) {
      typchkErrorAtTokenFmt(item, "'%.*s' is a length, not a type.",
                            item->length, item->start);
      return false;
    }

    for (int j = 0; j < i; j++) {
      if (typchkImplParamNamed(impl, &impl->tupleItems[j]) == index) {
        typchkErrorAtTokenFmt(item,
                              "Each item of the tuple needs its own type "
                              "parameter. '%.*s' is used twice.",
                              item->length, item->start);
        return false;
      }
    }
  }

  for (int i = 0; i < impl->genericParamCount; i++) {
    Token *name = &impl->genericParams[i];

    if (typchkImplParamNamed(impl, name) != i)
      continue; // declared twice, reported as that

    bool used = false;

    for (int j = 0; j < impl->tupleItemCount; j++)
      used = used || typchkImplParamNamed(impl, &impl->tupleItems[j]) == i;

    if (!used) {
      typchkErrorAtTokenFmt(name,
                            "'%.*s' isn't used by the type the impl is for.",
                            name->length, name->start);
      return false;
    }
  }

  return true;
}

// Checks that a list or array impl declares the names its target uses, as the
// right kind of parameter, and uses every name it declares.
static bool typchkCheckListOrArrayImplNames(ImplNode *impl) {
  if (impl->targetKind == IMPL_TARGET_TUPLE)
    return typchkCheckTupleImplNames(impl);

  Token *item = &impl->itemName;
  int itemIndex = typchkImplParamNamed(impl, item);

  if (itemIndex < 0 && typchkBuiltinTypeNamed(item) != NULL) {
    typchkErrorAtTokenFmt(item,
                          "'%.*s' is a type. An impl names the item type "
                          "with a type parameter, as in 'impl[T] [T]'.",
                          item->length, item->start);
    return false;
  }

  if (itemIndex < 0) {
    typchkErrorAtTokenFmt(item,
                          "'%.*s' isn't declared. Declare it after 'impl', as "
                          "in '%s'.",
                          item->length, item->start, typchkImplExample(impl));
    return false;
  }

  if (impl->genericIsConst[itemIndex]) {
    typchkErrorAtTokenFmt(item, "'%.*s' is a length, not a type.", item->length,
                          item->start);
    return false;
  }

  int lengthIndex = -1;
  Token *length = &impl->lengthName;

  if (impl->targetKind == IMPL_TARGET_ARRAY && !tokenTextEquals(length, "_")) {
    if (length->type == TOKEN_NUMBER) {
      typchkErrorAtToken(length,
                         "An array impl can't be for one length yet. Declare "
                         "it, as in 'impl[T, const N] [T; N]'.");
      return false;
    }

    lengthIndex = typchkImplParamNamed(impl, length);

    if (lengthIndex < 0) {
      typchkErrorAtTokenFmt(length,
                            "'%.*s' isn't declared. Declare it after 'impl', "
                            "as in '%s'.",
                            length->length, length->start,
                            typchkImplExample(impl));
      return false;
    }

    if (!impl->genericIsConst[lengthIndex]) {
      typchkErrorAtTokenFmt(length,
                            "'%.*s' is a type parameter, not a length. Declare "
                            "it as 'const %.*s'.",
                            length->length, length->start, length->length,
                            length->start);
      return false;
    }
  }

  for (int i = 0; i < impl->genericParamCount; i++) {
    Token *name = &impl->genericParams[i];
    int first = typchkImplParamNamed(impl, name);

    // A name declared twice is reported as that
    if (first != i || i == itemIndex || i == lengthIndex)
      continue;

    typchkErrorAtTokenFmt(name,
                          "'%.*s' isn't used by the type the impl is for.",
                          name->length, name->start);
    return false;
  }

  return true;
}

// Puts the parameters of a list or array impl, such as `impl[T] [T]` or
// `impl[T, const N] [T; N]`, in scope and returns the receiver type, or NULL
// after an error. A length written `_` is a parameter with no name in scope.
static Type *typchkEnterListOrArrayImpl(TypeEnv *env, AstNode *node,
                                        bool isOpaque, int *previousCount) {
  ImplNode *impl = &node->as.impl;
  *previousCount = env->_genericParamCount;

  if (!isOpaque && !typchkCheckListOrArrayImplNames(impl))
    return NULL;

  int declared = impl->genericParamCount;
  bool unnamedLength = impl->targetKind == IMPL_TARGET_ARRAY &&
                       tokenTextEquals(&impl->lengthName, "_");
  int count = declared + (unnamedLength ? 1 : 0);

  Type **params = (Type **)typesAllocRaw((size_t)count * sizeof(Type *));
  typchkEnterGenericParams(env, impl->genericParams, impl->genericParamSpans,
                           /*ownerDef=*/-1, node->span, impl->genericBounds,
                           impl->genericIsConst, declared, 0, isOpaque, params,
                           false);

  if (unnamedLength) {
    params[declared] = typeGenericParam(impl->lengthName, declared, isOpaque);
    params[declared]->as.genericParam.isLength = true;
  }

  // Each name the target writes is a use of the parameter it names
  if (impl->targetKind == IMPL_TARGET_TUPLE) {
    for (int i = 0; i < impl->tupleItemCount; i++)
      typchkRecordUseOfDef(
          env, impl->tupleItemSpans[i],
          typchkTypeEnvLookupGenericParamDef(env, impl->tupleItems[i]));
  } else {
    typchkRecordUseOfDef(
        env, impl->itemNameSpan,
        typchkTypeEnvLookupGenericParamDef(env, impl->itemName));

    if (impl->targetKind == IMPL_TARGET_ARRAY)
      typchkRecordUseOfDef(
          env, impl->lengthNameSpan,
          typchkTypeEnvLookupGenericParamDef(env, impl->lengthName));
  }

  if (impl->targetKind == IMPL_TARGET_TUPLE) {
    Type **items =
        (Type **)typesAllocRaw((size_t)impl->tupleItemCount * sizeof(Type *));

    for (int i = 0; i < impl->tupleItemCount; i++)
      items[i] = params[typchkImplParamNamed(impl, &impl->tupleItems[i])];

    Type *tuple = typeTuple(items, impl->tupleItemCount);

    env->_implGenericTypes = params;
    env->_implGenericCount = count;
    env->_currentImplReceiver = tuple;
    return tuple;
  }

  Type *item = params[typchkImplParamNamed(impl, &impl->itemName)];
  Type *receiver =
      impl->targetKind == IMPL_TARGET_LIST
          ? typeList(item)
          : typeArrayOfParam(
                item,
                unnamedLength
                    ? params[declared]
                    : params[typchkImplParamNamed(impl, &impl->lengthName)]);

  env->_implGenericTypes = params;
  env->_implGenericCount = count;
  env->_currentImplReceiver = receiver;
  return receiver;
}

static void typchkLeaveListOrArrayImpl(TypeEnv *env, int previousCount) {
  env->_implGenericTypes = NULL;
  env->_implGenericCount = 0;
  env->_currentImplReceiver = NULL;
  typchkLeaveGenericParams(env, previousCount);
}

// Registers `impl [T] { ... }`, `impl [T; N] { ... }`, or the same with a
// trait when `traitType` isn't NULL.
static void typchkRegisterListOrArrayImpl(TypeEnv *env, AstNode *node,
                                          Type *traitType) {
  int previousCount;
  Type *receiver = typchkEnterListOrArrayImpl(env, node, false, &previousCount);

  if (receiver == NULL)
    return;

  if (traitType != NULL)
    typchkRegisterPrimitiveTraitImpl(env, node, traitType, receiver);
  else
    typchkRegisterPrimitiveImplMethods(env, node, receiver);

  typchkLeaveListOrArrayImpl(env, previousCount);
}

static void typchkRegisterImplMethods(TypeEnv *env, AstNode *node) {
  ImplNode *impl = &node->as.impl;

  if (impl->hasTraitName) {
    typchkRegisterTraitImpl(env, node);
    return;
  }

  if (impl->targetKind != IMPL_TARGET_NAME) {
    typchkRegisterListOrArrayImpl(env, node, NULL);
    return;
  }

  Type *declaredType = typchkResolveImplTarget(env, impl->targetName);

  if (declaredType == NULL) {
    Type *primitive = typchkBuiltinTypeNamed(&impl->targetName);

    if (primitive != NULL) {
      typchkRegisterPrimitiveImplMethods(env, node, primitive);
    } else if (!node->broken) {
      typchkErrorAtTokenFmt(&impl->targetName, "Unknown type '%.*s'.",
                            impl->targetName.length, impl->targetName.start);
    }
    return;
  }

  if (typchkIsStandardForProgram(env, declaredType)) {
    typchkErrorAtTokenFmt(&impl->targetName,
                          "Only the standard library can add methods to "
                          "'%.*s'.",
                          impl->targetName.length, impl->targetName.start);
    impl->isRejected = true;
    return;
  }

  impl->targetType = declaredType;

  int declaredCount = typeDeclaredGenericParamCount(declaredType);

  if (impl->genericParamCount != declaredCount) {
    typchkErrorAtTokenFmt(&impl->targetName,
                          "'%.*s' takes %d type parameter(s), but this impl "
                          "declares %d.",
                          impl->targetName.length, impl->targetName.start,
                          declaredCount, impl->genericParamCount);
    typeDeclaredMarkUnresolvedMembers(declaredType);
    return;
  }

  // The impl's own parameters, such as the `T` in `impl Box[T]`, stand for
  // the struct's parameters in order
  Type **implParams =
      declaredCount > 0
          ? (Type **)typesAllocRaw((size_t)declaredCount * sizeof(Type *))
          : NULL;
  int previousGenericCount = typchkEnterGenericParams(
      env, impl->genericParams, impl->genericParamSpans, /*ownerDef=*/-1,
      node->span, /*bounds=*/NULL, /*isLength=*/NULL, declaredCount, 0, false,
      implParams, false);
  typchkInheritStructBounds(declaredType, implParams, declaredCount);

  typchkRecordImplTargetUse(env, impl);
  typchkTypeEnvSetImplTargetType(env, declaredType);
  env->_implGenericTypes = implParams;
  env->_implGenericCount = declaredCount;
  env->_currentImplSelfType =
      declaredCount > 0
          ? typeDeclaredInstance(declaredType, implParams, declaredCount)
          : NULL;

  for (int i = 0; i < impl->methodCount; i++) {
    FunctionNode *method = impl->methods[i];
    Type *methodType = typchkResolveFunctionSignature(env, method);

    if (methodType == NULL) {
      typeDeclaredMarkUnresolvedMembers(declaredType); // error already reported
      continue;
    }

    if (typchkRejectVariantName(declaredType, method))
      continue;

    Type *existing =
        method->hasSelf
            ? typeDeclaredInstanceMethodLookup(declaredType, method->name)
            : typeDeclaredStaticMethodLookup(declaredType, method->name);
    if (existing != NULL) {
      typchkErrorAtTokenFmt(&method->name,
                            "'%.*s' is already declared on '%.*s'.",
                            method->name.length, method->name.start,
                            impl->targetName.length, impl->targetName.start);
      continue;
    }

    if (typchkHasOtherCategory(declaredType, method->name, method->hasSelf,
                               /*trait=*/NULL)) {
      typchkErrorInstanceAndStatic(&method->name, &impl->targetName);
      continue;
    }

    int def = typchkAddMethodDef(env, declaredType, method, methodType);

    TypeMember *member =
        method->hasSelf
            ? typeDeclaredAddInstanceMethod(declaredType, method->name,
                                            methodType, method->isPublic)
            : typeDeclaredAddStaticMethod(declaredType, method->name,
                                          methodType, method->isPublic);
    member->def = def;
    member->module = node->module;
  }

  typchkTypeEnvSetImplTargetType(env, NULL);
  env->_implGenericTypes = NULL;
  env->_implGenericCount = 0;
  env->_currentImplSelfType = NULL;
  typchkLeaveGenericParams(env, previousGenericCount);
}

static void typchkRegisterTopLevelFunctionSignature(TypeEnv *env,
                                                    AstNode *node) {
  FunctionNode *fn = &node->as.function;

  env->_resolvingNative = fn->isNative;
  Type *fnType = typchkResolveFunctionSignature(env, fn);
  env->_resolvingNative = false;

  int def = typchkAddTopLevelDef(env, fn->name, fnType, DEF_FUNCTION,
                                 fn->nameSpan, node->span);

  if (fnType != NULL) {
    typchkAddSignatureParamDefs(env, fn, fnType, def);
    fnType->as.function.isNative = fn->isNative;
    typchkTypeEnvRegisterFunction(env, fn->name, fnType);
    env->functions[env->functionCount - 1].def = def;
  }
}

static void typchkCheckTopLevelFunctionBody(TypeEnv *env, AstNode *node) {
  FunctionNode *fn = &node->as.function;
  if (fn->isNative)
    return; // no body

  Type *fnType = typchkTypeEnvLookupFunction(env, fn->name);
  if (fnType == NULL)
    fnType = typchkSignatureForBody(env, fn);

  InfoRef outer =
      typchkEnterDef(env, typchkTypeEnvLookupFunctionDef(env, fn->name));
  typchkCheckGenericFunctionBody(env, fn, fnType, NULL);
  env->_infoParent = outer;
}

// Whether the bodies of an impl for a built-in type are checked. One that
// failed to register was already reported and has no owner. Its bodies are
// checked when only the trait's name is wrong.
static bool typchkChecksPrimitiveImpl(TypeEnv *env, const ImplNode *impl) {
  return impl->primitiveOwner != NULL ||
         (impl->hasTraitName &&
          typchkTypeEnvLookupTrait(env, impl->traitName) == NULL);
}

// Checks the bodies of a primitive type's methods
static void checkPrimitiveImplMethodBodies(TypeEnv *env, AstNode *node,
                                           Type *primitive) {
  ImplNode *impl = &node->as.impl;
  const char *owner = typchkPrimitiveOwner(primitive);

  if (!typchkChecksPrimitiveImpl(env, impl))
    return;

  env->_currentPrimitiveOwner = owner;
  env->_currentImplSelfType = primitive;

  for (int i = 0; i < impl->methodCount; i++) {
    FunctionNode *method = impl->methods[i];
    InternedName trait = {0};
    PrimitiveMethod *registered;

    if (impl->hasTraitName) {
      trait = internTokenName(impl->traitName);
      registered =
          typchkPrimitiveTraitMethodLookup(env, owner, method->name, &trait);
    } else {
      registered = typchkPrimitiveMethodLookup(env, owner, method->name);
    }

    if (!impl->hasTraitName && !method->hasSelf)
      continue;

    Type *methodType = registered != NULL ? registered->type
                                          : typchkSignatureForBody(env, method);
    InfoRef outer =
        typchkEnterDef(env, registered != NULL ? registered->def : -1);
    typchkCheckGenericFunctionBody(env, method, methodType,
                                   method->hasSelf ? primitive : NULL);
    env->_infoParent = outer;
  }

  env->_currentImplSelfType = NULL;
  env->_currentPrimitiveOwner = NULL;
}

// An impl with no target, or an unknown one, has no type to hold its methods,
// so each is checked on its own, with `self` unknown
static void typchkCheckUnknownImpl(TypeEnv *env, AstNode *node) {
  ImplNode *impl = &node->as.impl;
  int previousCount = env->_genericParamCount;
  Type **params = (Type **)typesAllocRaw((size_t)(impl->genericParamCount + 1) *
                                         sizeof(Type *));
  typchkEnterGenericParams(env, impl->genericParams, impl->genericParamSpans,
                           /*ownerDef=*/-1, node->span, impl->genericBounds,
                           /*isLength=*/NULL, impl->genericParamCount, 0, true,
                           params, false);
  env->_currentImplSelfType = typeUnknown();

  for (int i = 0; i < impl->methodCount; i++) {
    FunctionNode *method = impl->methods[i];

    typchkCheckGenericFunctionBody(env, method,
                                   typchkSignatureForBody(env, method),
                                   method->hasSelf ? typeUnknown() : NULL);
  }

  env->_currentImplSelfType = NULL;
  env->_genericParamCount = previousCount;
}

static void checkImplMethodBodies(TypeEnv *env, AstNode *node) {
  ImplNode *impl = &node->as.impl;

  if (impl->targetKind == IMPL_TARGET_NAME && impl->targetName.length == 0) {
    typchkCheckUnknownImpl(env, node);
    return;
  }

  // An impl that failed to register has not recorded it yet
  typchkRecordImplTargetUse(env, impl);

  if (impl->targetKind != IMPL_TARGET_NAME) {
    if (!typchkChecksPrimitiveImpl(env, impl) ||
        (impl->primitiveOwner == NULL &&
         !typchkCheckListOrArrayImplNames(impl)))
      return;

    int previousCount;
    Type *receiver = typchkEnterListOrArrayImpl(env, node, /*isOpaque=*/true,
                                                &previousCount);
    checkPrimitiveImplMethodBodies(env, node, receiver);
    typchkLeaveListOrArrayImpl(env, previousCount);
    return;
  }

  // An impl rejected as a repeat has no methods of its own to check
  if (impl->isRejected)
    return;

  Type *declaredType = typchkResolveImplTarget(env, impl->targetName);

  if (declaredType == NULL &&
      typchkBuiltinTypeNamed(&impl->targetName) != NULL) {
    checkPrimitiveImplMethodBodies(env, node,
                                   typchkBuiltinTypeNamed(&impl->targetName));
    return;
  }

  int declaredCount = typeDeclaredGenericParamCount(declaredType);

  // Also when the impl has the wrong number of type parameters
  if (declaredType == NULL || declaredCount != impl->genericParamCount) {
    typchkCheckUnknownImpl(env, node);
    return;
  }

  // Inside a generic impl, each parameter is one fixed type
  bool isGenericImpl = declaredCount > 0;
  Type **fixedParams = NULL;
  int previousGenericCount = env->_genericParamCount;

  if (isGenericImpl) {
    fixedParams =
        (Type **)typesAllocRaw((size_t)declaredCount * sizeof(Type *));
    typchkEnterGenericParams(env, impl->genericParams, impl->genericParamSpans,
                             /*ownerDef=*/-1, node->span, impl->genericBounds,
                             /*isLength=*/NULL, declaredCount, 0, true,
                             fixedParams, false);
    typchkInheritStructBounds(declaredType, fixedParams, declaredCount);
    env->_implGenericTypes = fixedParams;
    env->_implGenericCount = declaredCount;
    env->_currentImplSelfType =
        typeDeclaredInstance(declaredType, fixedParams, declaredCount);
  }

  typchkTypeEnvSetImplTargetType(env, declaredType);

  for (int i = 0; i < impl->methodCount; i++) {
    FunctionNode *method = impl->methods[i];
    Type *methodType = NULL;
    int methodDef = -1;

    if (declaredType != NULL) {
      if (impl->hasTraitName) {
        InternedName implName =
            impl->traitKey != NULL
                ? internTokenName(tokenFromCString(impl->traitKey))
                : internTokenName(impl->traitName);
        methodType = typeDeclaredTraitMethodOf(declaredType, implName,
                                               method->name, method->hasSelf);
        methodDef = typeDeclaredTraitMethodDefOf(declaredType, implName,
                                                 method->name, method->hasSelf);
      } else if (method->hasSelf) {
        methodType =
            typeDeclaredInstanceMethodLookup(declaredType, method->name);
        methodDef = typeDeclaredInstanceMethodDef(declaredType, method->name);
      } else {
        methodType = typeDeclaredStaticMethodLookup(declaredType, method->name);
        methodDef = typeDeclaredStaticMethodDef(declaredType, method->name);
      }
    }

    if (methodType == NULL)
      methodType = typchkSignatureForBody(env, method);

    Type *selfType = !method->hasSelf ? NULL
                     : isGenericImpl  ? env->_currentImplSelfType
                                      : declaredType;
    InfoRef outer = typchkEnterDef(env, methodDef);
    typchkCheckGenericFunctionBody(env, method, methodType, selfType);
    env->_infoParent = outer;
  }

  typchkTypeEnvSetImplTargetType(env, NULL);
  env->_implGenericTypes = NULL;
  env->_implGenericCount = 0;
  env->_currentImplSelfType = NULL;
  typchkLeaveGenericParams(env, previousGenericCount);
}

// Reports a declaration that takes a built-in type's name. The caller doesn't
// register it, so the name keeps meaning the built-in type.
bool typchkIsBuiltinTypeName(const Token *name) {
  return typchkBuiltinTypeNamed(name) != NULL || tokenTextEquals(name, "never");
}

static bool typchkRejectBuiltinTypeName(Token *name, const char *kind) {
  if (!typchkIsBuiltinTypeName(name))
    return false;

  typchkErrorAtTokenFmt(
      name, "'%.*s' is a built-in type and can't be the name of %s.",
      name->length, name->start, kind);
  return true;
}

// An enum shares the structs' namespace, and takes impls the same way
static void typchkRegisterEnum(TypeEnv *env, AstNode *node) {
  EnumNode *enum_ = &node->as.enum_;

  if (typchkRejectBuiltinTypeName(&enum_->name, "an enum"))
    return;

  Token *names =
      (Token *)typesAllocRaw((size_t)enum_->variantCount * sizeof(Token));
  int *sourcePositions =
      (int *)typesAllocRaw((size_t)enum_->variantCount * sizeof(int));
  int count = 0;

  for (int i = 0; i < enum_->variantCount; i++) {
    Token name = enum_->variants[i].name;
    bool repeated = false;

    for (int j = 0; j < count && !repeated; j++)
      repeated = names[j].length == name.length &&
                 memcmp(names[j].start, name.start, (size_t)name.length) == 0;

    if (repeated) {
      typchkErrorAtTokenFmt(
          &name, "Variant '%.*s' is already declared in '%.*s'.", name.length,
          name.start, enum_->name.length, enum_->name.start);
    } else {
      sourcePositions[count] = i;
      names[count++] = name;
    }
  }

  Type *type = typeEnum(enum_->name, names, count);
  typeDeclaredSetGenericParamCount(type, enum_->genericParamCount);
  typeEnumSetDef(type, typchkAddTopLevelDef(env, enum_->name, type, DEF_ENUM,
                                            enum_->nameSpan, node->span));

  InfoRef outer = typchkEnterDef(env, typeEnumDef(type));

  for (int i = 0; i < count; i++) {
    const EnumVariantNode *variant = &enum_->variants[sourcePositions[i]];
    typeEnumSetVariantDef(type, i,
                          typchkAddDef(env, variant->name, type, DEF_VARIANT,
                                       variant->nameSpan, variant->span));
  }

  env->_infoParent = outer;
  typchkTypeEnvRegisterDeclared(env, enum_->name, type);
}

// Reads the whole number written after a variant's `=`
static bool typchkReadEnumNumber(const EnumVariantNode *variant,
                                 EnumNumber *number) {
  const LiteralNode *literal = &variant->value->as.literal;
  NumberKind kind = literal->as.number.kind;
  bool isPlain = literal->as.number.literalIsPlainInteger;

  if (!isPlain && numberKindInfo(kind)->isFloat) {
    Token name = variant->name;
    typchkErrorAtToken(&name, "A variant's number must be a whole number.");
    return false;
  }

  if (isPlain && !literal->as.number.literalValueFits) {
    Token name = variant->name;
    typchkErrorAtToken(&name,
                       "Integer literal is too large for any number type.");
    return false;
  }

  number->magnitude =
      isPlain ? literal->as.number.literalValue : literal->as.number.as.u64;
  number->isNegative = variant->isNegative && number->magnitude != 0;
  return true;
}

// The type an enum's numbers have: the one written after `enum`, else that of
// the first value with a suffix, else i64
static bool typchkEnumNumberKind(TypeEnv *env, EnumNode *enum_,
                                 NumberKind *kind) {
  Token name = enum_->name;
  *kind = NUMBER_KIND_I64;
  bool isFixed = false;

  if (enum_->numberType != NULL) {
    Type *type = typchkResolveType(env, enum_->numberType);

    if (type == NULL)
      return false;

    if (!typeIsNumber(type) || numberKindInfo(type->as.number.kind)->isFloat) {
      typchkErrorAtTokenFmt(
          &name, "An enum's number type must be a whole number type, got %s.",
          typeToStringUnbound(type));
      return false;
    }

    *kind = type->as.number.kind;
    isFixed = true;
  }

  for (int i = 0; i < enum_->variantCount; i++) {
    EnumVariantNode *variant = &enum_->variants[i];

    if (variant->value == NULL ||
        variant->value->as.literal.as.number.literalIsPlainInteger)
      continue;

    NumberKind suffix = variant->value->as.literal.as.number.kind;

    if (numberKindInfo(suffix)->isFloat)
      continue; // reported with the variant's number

    if (isFixed && suffix != *kind) {
      typchkErrorAtTokenFmt(&variant->name,
                            "'%.*s' is %s, but the numbers of '%.*s' are %s.",
                            variant->name.length, variant->name.start,
                            numberKindInfo(suffix)->name, name.length,
                            name.start, numberKindInfo(*kind)->name);
      return false;
    }

    *kind = suffix;
    isFixed = true;
  }

  return true;
}

// Works out the number of each variant. Stops at the first mistake, as the
// numbers after it depend on it
static bool typchkEnumNumbers(TypeEnv *env, EnumNode *enum_,
                              EnumNumber *numbers) {
  NumberKind kind;

  if (!typchkEnumNumberKind(env, enum_, &kind))
    return false;

  const char *kindName = numberKindInfo(kind)->name;

  for (int i = 0; i < enum_->variantCount; i++) {
    EnumVariantNode *variant = &enum_->variants[i];
    Token *name = &variant->name;
    EnumNumber number = {false, 0};

    if (variant->value != NULL) {
      if (!typchkReadEnumNumber(variant, &number))
        return false;

      if (!typchkEnumNumberFits(number, kind)) {
        typchkErrorAtTokenFmt(name, "%s%llu doesn't fit in %s.",
                              number.isNegative ? "-" : "",
                              (unsigned long long)number.magnitude, kindName);
        return false;
      }
    } else if (i > 0) {
      // One more than the number before it
      number = numbers[i - 1];

      if (number.isNegative) {
        number.magnitude--;
        number.isNegative = number.magnitude != 0;
      } else if (number.magnitude < numberKindMax(kind)) {
        number.magnitude++;
      } else {
        typchkErrorAtTokenFmt(name,
                              "The number after %llu doesn't fit in %s. Give "
                              "'%.*s' a value.",
                              (unsigned long long)number.magnitude, kindName,
                              name->length, name->start);
        return false;
      }
    }

    for (int j = 0; j < i; j++) {
      if (numbers[j].isNegative == number.isNegative &&
          numbers[j].magnitude == number.magnitude) {
        Token other = enum_->variants[j].name;
        typchkErrorAtTokenFmt(
            name, "'%.*s' has the number %s%llu, which '%.*s' already has.",
            name->length, name->start, number.isNegative ? "-" : "",
            (unsigned long long)number.magnitude, other.length, other.start);
        return false;
      }
    }

    numbers[i] = number;
    variant->hasNumber = true;
    variant->numberKind = kind;

    if (numberKindInfo(kind)->isSigned) {
      uint64_t bits =
          number.isNegative ? 0 - number.magnitude : number.magnitude;
      variant->number.i64 = (int64_t)bits;
    } else {
      variant->number.u64 = number.magnitude;
    }
  }

  return true;
}

// Reports an enum that writes numbers and has variants with values, as a cast
// to a number has no meaning for the variants with values. Returns true if it
// reported.
static bool typchkEnumNumbersWithValues(EnumNode *enum_) {
  bool hasValues = false;
  Token *firstNumber = NULL;

  for (int i = 0; i < enum_->variantCount; i++) {
    hasValues = hasValues || enum_->variants[i].valueCount > 0;

    if (firstNumber == NULL && enum_->variants[i].value != NULL)
      firstNumber = &enum_->variants[i].name;
  }

  if (!hasValues)
    return false;

  if (firstNumber == NULL && enum_->numberType != NULL)
    firstNumber = &enum_->name;

  if (firstNumber == NULL)
    return false;

  typchkErrorAtToken(firstNumber,
                     "Enums with values can't have explicit numbers.");
  return true;
}

// An enum has numbers if it writes a number type or any variant's value
static void typchkResolveEnumNumbers(TypeEnv *env, EnumNode *enum_) {
  if (typchkEnumNumbersWithValues(enum_))
    return;

  bool hasNumbers = enum_->numberType != NULL;

  for (int i = 0; i < enum_->variantCount; i++)
    hasNumbers = hasNumbers || enum_->variants[i].value != NULL;

  Type *type = typchkTypeEnvLookupDeclared(env, enum_->name);

  // A repeated variant or a taken name was already reported
  if (!hasNumbers || !typeIsEnum(type) ||
      typeEnumData(type)->variantCount != enum_->variantCount)
    return;

  typeEnumData(type)->hasNumbers = true;

  EnumNumber *numbers = (EnumNumber *)typesAllocRaw(
      (size_t)enum_->variantCount * sizeof(EnumNumber));

  if (typchkEnumNumbers(env, enum_, numbers))
    typeEnumData(type)->numbers = numbers;
}

static void typchkAddLambdaGlobal(const Token *name, void *context) {
  Token full = declFullName(*name);
  stringSetAdd((StringSet *)context, full.start, full.length);
}

// Whether a global's initializer may hold a lambda, directly or through one of
// `lambdaGlobals`. Shapes not listed here count as holding one.
static bool typchkMayHoldLambda(const AstNode *node, StringSet *lambdaGlobals) {
  if (node == NULL)
    return false;

  switch (node->kind) {
  case NODE_LITERAL:
  case NODE_VARIANT:
  case NODE_ERROR:
    return false;
  case NODE_VARIABLE: {
    Token full = declFullName(node->as.variable.name);
    return stringSetContains(lambdaGlobals, full.start, full.length);
  }
  case NODE_UNARY:
    return typchkMayHoldLambda(node->as.unary.operand, lambdaGlobals);
  case NODE_BINARY:
    return typchkMayHoldLambda(node->as.binary.left, lambdaGlobals) ||
           typchkMayHoldLambda(node->as.binary.right, lambdaGlobals);
  case NODE_GROUPING:
    return typchkMayHoldLambda(node->as.grouping.inner, lambdaGlobals);
  case NODE_AND:
  case NODE_OR:
  case NODE_OR_ELSE:
    return typchkMayHoldLambda(node->as.logical.left, lambdaGlobals) ||
           typchkMayHoldLambda(node->as.logical.right, lambdaGlobals);
  case NODE_TUPLE:
    for (int i = 0; i < node->as.tuple.count; i++) {
      if (typchkMayHoldLambda(node->as.tuple.items[i], lambdaGlobals))
        return true;
    }
    return false;
  case NODE_ARRAY:
    for (int i = 0; i < node->as.array.count; i++) {
      if (typchkMayHoldLambda(node->as.array.items[i], lambdaGlobals))
        return true;
    }
    return false;
  case NODE_CALL:
    if (typchkMayHoldLambda(node->as.call.callee, lambdaGlobals))
      return true;
    for (int i = 0; i < node->as.call.argCount; i++) {
      if (typchkMayHoldLambda(node->as.call.args[i], lambdaGlobals))
        return true;
    }
    return false;
  case NODE_STRUCT_INIT:
    for (int i = 0; i < node->as.structInit.fieldCount; i++) {
      if (typchkMayHoldLambda(node->as.structInit.fields[i].value,
                              lambdaGlobals))
        return true;
    }
    return false;
  default:
    return true;
  }
}

// The type of a lambda whose parameter and return types are all written, or
// NULL when one is missing. Reports and records nothing, as the lambda is
// checked again afterwards.
static Type *typchkWrittenLambdaType(TypeEnv *env, const AstNode *node) {
  if (node == NULL || node->kind != NODE_FUNCTION)
    return NULL;

  const FunctionNode *fn = &node->as.function;

  if (!fn->isLambda || fn->returnType == NULL || fn->genericParamCount > 0)
    return NULL;

  for (int i = 0; i < fn->arity; i++) {
    if (fn->paramTypes == NULL || fn->paramTypes[i] == NULL)
      return NULL;
  }

  Type **paramTypes =
      fn->arity > 0 ? (Type **)typesAllocRaw(fn->arity * sizeof(Type *)) : NULL;

  for (int i = 0; i < fn->arity; i++) {
    paramTypes[i] = typchkResolveType(env, fn->paramTypes[i]);

    if (paramTypes[i] == NULL)
      return NULL;
  }

  Type *returnType = typchkResolveTypeIn(env, fn->returnType, true);

  if (returnType == NULL)
    return NULL;

  return typeFunction(paramTypes, fn->arity, returnType);
}

// Checks every global before any function body, so a body sees the type of a
// global declared below it. Globals that hold a lambda go last, because a
// lambda's body can use any other global. Their written types are declared
// first, so they can use each other.
static void typchkCheckGlobals(TypeEnv *env, AstNode **program, int count) {
  if (count == 0)
    return;

  StringSet lambdaGlobals;
  stringSetInit(&lambdaGlobals);

  bool *holdsLambda = (bool *)calloc((size_t)count, sizeof(bool));
  bool *declared = (bool *)calloc((size_t)count, sizeof(bool));
  Type **written = (Type **)calloc((size_t)count, sizeof(Type *));

  for (int i = 0; i < count; i++) {
    AstNode *node = program[i];

    if (node->kind == NODE_VAR_DECL) {
      VarDeclNode *varDecl = &node->as.varDecl;

      holdsLambda[i] =
          typchkMayHoldLambda(varDecl->initializer, &lambdaGlobals);
      if (holdsLambda[i])
        typchkAddLambdaGlobal(&varDecl->name, &lambdaGlobals);
    } else if (node->kind == NODE_PATTERN_DECL) {
      holdsLambda[i] =
          typchkMayHoldLambda(node->as.patternDecl.initializer, &lambdaGlobals);
      if (holdsLambda[i])
        astPatternForEachName(node->as.patternDecl.pattern,
                              typchkAddLambdaGlobal, &lambdaGlobals);
    }
  }

  for (int i = 0; i < count; i++) {
    if (program[i]->kind != NODE_VAR_DECL)
      continue;

    VarDeclNode *varDecl = &program[i]->as.varDecl;
    Type *type = NULL;

    if (varDecl->declaredType != NULL) {
      // `Self` means nothing here, and checking the declaration says so
      if (varDecl->declaredType->kind == NODE_TYPE &&
          tokenTextEquals(&varDecl->declaredType->as.type_.name, "Self"))
        continue;

      written[i] = typchkResolveType(env, varDecl->declaredType);
      type = written[i];
    } else if (holdsLambda[i]) {
      TypeInfo *info = env->_info;
      env->_info = NULL;
      typchkMuteDepth++;
      type = typchkWrittenLambdaType(env, varDecl->initializer);
      typchkMuteDepth--;
      env->_info = info;
    }

    if (type != NULL) {
      typchkDeclareLocal(env, varDecl->name, type, DEF_VARIABLE,
                         varDecl->nameSpan, program[i]->span, 0);
      declared[i] = true;
    }
  }

  for (int phase = 0; phase < 2; phase++) {
    env->_lambdaGlobals = phase == 1 ? &lambdaGlobals : NULL;

    for (int i = 0; i < count; i++) {
      AstNode *node = program[i];

      if ((node->kind != NODE_VAR_DECL && node->kind != NODE_PATTERN_DECL) ||
          holdsLambda[i] != (phase == 1))
        continue;

      env->_implModule = node->module;

      if (node->kind == NODE_PATTERN_DECL) {
        typchkCheckStmt(env, node);
        continue;
      }

      VarDeclNode *varDecl = &node->as.varDecl;

      if (declared[i] && varDecl->initializer != NULL)
        typchkCheck(env, varDecl->initializer,
                    typchkTypeEnvLookup(env, varDecl->name));
      else if (!declared[i] && varDecl->declaredType != NULL)
        typchkCheckVarDeclWithType(env, node, written[i]);
      else if (!declared[i])
        typchkCheckStmt(env, node);
    }
  }

  env->_lambdaGlobals = NULL;

  free(holdsLambda);
  free(declared);
  free(written);
  stringSetFree(&lambdaGlobals);
}

// Records what each name of a `use` line refers to
static void typchkRecordUseItem(TypeEnv *env, const Token *name, Span span) {
  if (name->decl->kind == DECL_VALUE) {
    typchkRecordUse(env, span, *name);
    return;
  }

  Type *trait = typchkTypeEnvLookupTrait(env, *name);
  typchkRecordUseOfDef(env, span,
                       trait != NULL ? typeTraitDef(trait)
                                     : typchkTypeNameDef(env, *name));
}

static void typchkRecordUseLine(TypeEnv *env, const UseNode *use) {
  if (env->_info == NULL)
    return;

  for (int i = 0; i < use->itemCount; i++) {
    const UseItem *item = &use->items[i];

    // The name of a module, or one that is not known
    if (item->name.decl == NULL)
      continue;

    typchkRecordUseItem(env, &item->name, item->nameSpan);

    if (item->alias.start != item->name.start)
      typchkRecordUseItem(env, &item->name, item->aliasSpan);
  }
}

// Checks one unit. The traits the standard library declares are builtin, so a
// later unit can't declare one with the same name.
static bool typchkCheckUnit(AstNode **program, int count, bool isStdlib,
                            TypeInfo *info) {
  // Diagnostics are per-unit/program
  typchkResetError();
  typchkEqKeepAnswers = false;

  bool ownsEnv = sessionEnv == NULL;
  TypeEnv *env = ownsEnv ? typchkTypeEnvCreate() : sessionEnv;
  env->_isStdlib = isStdlib;
  env->_info = info;
  env->_infoParent = INFO_NO_REF;
  env->_filledCallee = NULL;

  if (ownsEnv)
    typchkTypeEnvBeginScope(env);

  env->scopes[0].infoScope = info != NULL ? typeInfoTopLevelScope(info) : -1;

  // Structs

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_STRUCT) {
      StructNode *sn = &program[i]->as.struct_;

      if (typchkRejectBuiltinTypeName(&sn->name, "a struct"))
        continue;

      Type *placeholder = typeStruct(sn->name, NULL, 0);

      typeDeclaredSetGenericParamCount(placeholder, sn->genericParamCount);
      typeStructSetDef(placeholder, typchkAddTopLevelDef(
                                        env, sn->name, placeholder, DEF_STRUCT,
                                        sn->nameSpan, program[i]->span));

      typchkTypeEnvRegisterDeclared(env, sn->name, placeholder);
    } else if (program[i]->kind == NODE_ENUM) {
      typchkRegisterEnum(env, program[i]);
    }
  }

  bool *isDuplicateTrait =
      count > 0 ? (bool *)calloc((size_t)count, sizeof(bool)) : NULL;

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_TRAIT) {
      TraitNode *trait_ = &program[i]->as.trait_;

      if (typchkRejectBuiltinTypeName(&trait_->name, "a trait")) {
        if (isDuplicateTrait != NULL)
          isDuplicateTrait[i] = true;

        continue;
      }

      Type *existing = typchkTypeEnvLookupTrait(env, trait_->name);

      if (existing != NULL) {
        if (typeTraitIsBuiltin(existing)) {
          typchkErrorAtTokenFmt(
              &trait_->name,
              "'%.*s' is a builtin trait and can't be redeclared.",
              trait_->name.length, trait_->name.start);
        } else {
          typchkErrorAtTokenFmt(&trait_->name,
                                "'%.*s' is already declared as a trait.",
                                trait_->name.length, trait_->name.start);
        }

        if (isDuplicateTrait != NULL) {
          isDuplicateTrait[i] = true;
        }

        continue;
      }

      Type *placeholder = typeTrait(trait_->name, NULL, 0, NULL, 0);
      typeTraitSetGenericParamCount(placeholder, trait_->genericParamCount);
      typeTraitSetDef(placeholder,
                      typchkAddTopLevelDef(env, trait_->name, placeholder,
                                           DEF_TRAIT, trait_->nameSpan,
                                           program[i]->span));

      if (isStdlib)
        typeMarkTraitAsBuiltin(placeholder);

      typchkTypeEnvRegisterTrait(env, trait_->name, placeholder);
    }
  }

  // Struct and enum type parameter bounds
  //
  // After trait placeholders so a bound can name a trait, before aliases and
  // struct fields so a use of `Box[X]` anywhere can be checked against them.

  for (int i = 0; i < count; i++) {
    Type *declared = NULL;
    Token *genericParams = NULL;
    Span *genericParamSpans = NULL;
    GenericBounds *genericBounds = NULL;
    int genericParamCount = 0;

    if (program[i]->kind == NODE_STRUCT) {
      StructNode *struct_ = &program[i]->as.struct_;
      declared = typchkTypeEnvLookupStruct(env, struct_->name);
      genericParams = struct_->genericParams;
      genericParamSpans = struct_->genericParamSpans;
      genericBounds = struct_->genericBounds;
      genericParamCount = struct_->genericParamCount;
    } else if (program[i]->kind == NODE_ENUM) {
      EnumNode *enum_ = &program[i]->as.enum_;
      declared = typchkTypeEnvLookupDeclared(env, enum_->name);

      if (!typeIsEnum(declared) ||
          typeEnumData(declared)->variantCount != enum_->variantCount)
        continue;

      genericParams = enum_->genericParams;
      genericParamSpans = enum_->genericParamSpans;
      genericBounds = enum_->genericBounds;
      genericParamCount = enum_->genericParamCount;
    }

    if (declared == NULL || genericParamCount == 0)
      continue;

    Type **params =
        (Type **)typesAllocRaw((size_t)genericParamCount * sizeof(Type *));
    int previousCount = typchkEnterGenericParams(
        env, genericParams, genericParamSpans, typeDeclaredDef(declared),
        program[i]->span, genericBounds, /*isLength=*/NULL, genericParamCount,
        0, false, params, false);
    typchkLeaveGenericParams(env, previousCount);
    typeDeclaredSetGenericParams(declared, params);
  }

  // Type aliases
  //
  // After struct placeholders so an alias can name a struct, before struct
  // fields so a field can be annotated with an alias.

  // TODO: Refactor this

  UnresolvedTypeAlias *unresolvedAliasAliases = NULL;
  int pendingAliasCount = 0;

  for (int i = 0; i < count; i++) {
    // Generic aliases aren't checked yet. Remember their names so that using
    // one reports "not supported" instead of "Unknown type."
    if (program[i]->kind == NODE_TYPE_ALIAS &&
        !typchkRejectBuiltinTypeName(&program[i]->as.typeAlias.name,
                                     "a type alias")) {
      pendingAliasCount++;
    }
  }

  if (pendingAliasCount > 0) {
    unresolvedAliasAliases = (UnresolvedTypeAlias *)calloc(
        (size_t)pendingAliasCount, sizeof(UnresolvedTypeAlias));

    int next = 0;
    for (int i = 0; i < count; i++) {
      if (program[i]->kind == NODE_TYPE_ALIAS &&
          !typchkIsBuiltinTypeName(&program[i]->as.typeAlias.name))
        unresolvedAliasAliases[next++].node = program[i];
    }

    for (int i = 0; i < pendingAliasCount; i++) {
      typchkResolvePendingAlias(env, unresolvedAliasAliases, pendingAliasCount,
                                i);
    }

    free(unresolvedAliasAliases);
  }

  // Enum numbers
  //
  // After aliases, so a number type can be one, and before any body that
  // casts a variant.

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_ENUM)
      typchkResolveEnumNumbers(env, &program[i]->as.enum_);
  }

  // Trait method signatures + supertrait resolution
  //
  // After aliases, so a trait method can be annotated with one; after
  // struct placeholders, so a trait method can reference a struct by name.

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_TRAIT &&
        !(isDuplicateTrait != NULL && isDuplicateTrait[i])) {
      typchkResolveTraitMethods(env, program[i]);
    }
  }

  free(isDuplicateTrait);

  // Supertrait cycle detection
  //
  // After every trait's own supertrait field is resolved, so a chain
  // (however many traits long) can be walked in either direction
  // regardless of declaration order.

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_TRAIT) {
      typchkCheckTraitSupertraitCycle(env, program[i]);
    }
  }

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_STRUCT) {
      typchkResolveStructFields(env, program[i]);
    } else if (program[i]->kind == NODE_ENUM) {
      typchkResolveEnumValues(env, program[i]);

      // Variants can be lost with the text that did not parse
      Type *type = typchkTypeEnvLookupDeclared(env, program[i]->as.enum_.name);

      if (program[i]->broken && typeIsEnum(type))
        typeDeclaredMarkUnresolvedMembers(type);
    }
  }

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_IMPL) {
      typchkRegisterImplMethods(env, program[i]);
    }
  }

  typchkEqKeepAnswers = true;

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_ENUM)
      typchkPlanEnumEquals(env, &program[i]->as.enum_);
  }

  // Supertrait satisfaction
  //
  // After every impl in the program has been registered, so `impl Ord for
  // X` is checked against `impl Eq for X` regardless of which appears
  // first in the file.

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_IMPL) {
      typchkCheckTraitSupertraitSatisfied(env, program[i]);
    }
  }

  // Hoisted Functions

  for (int i = 0; i < count; i++) {
    if (program[i]->kind == NODE_FUNCTION) {
      typchkRegisterTopLevelFunctionSignature(env, program[i]);
    }
  }

  // Definite Assignment Analysis

  daaBeginProgram(env->_daa, program, count);
  typchkCheckGlobals(env, program, count);

  for (int i = 0; i < count; i++) {
    AstNode *node = program[i];
    env->_implModule = node->module;

    switch (node->kind) {
    case NODE_FUNCTION:
      typchkCheckTopLevelFunctionBody(env, node);
      break;

    case NODE_IMPL:
      checkImplMethodBodies(env, node);
      break;

    case NODE_VAR_DECL:
    case NODE_PATTERN_DECL:
      break;

    case NODE_USE:
      typchkRecordUseLine(env, &node->as.use);
      break;

    default:
      typchkCheckStmt(env, node);
      break;
    }

    daaCheckTopLevel(env->_daa, node);
  }

  env->_implModule = NULL;

  // Clean Up

  bool ok = !typchkHadError();
  daaEndProgram(env->_daa, ok);
  env->_info = NULL;

  if (ownsEnv) {
    typchkTypeEnvEndScope(env);
    typchkTypeEnvDestroy(env);
  }

  return ok;
}

bool typchkCheckProgram(AstNode **program, int count) {
  return typchkCheckProgramWithInfo(program, count, NULL);
}

bool typchkCheckProgramWithInfo(AstNode **program, int count, TypeInfo *info) {
  typchkHasBrokenTraitMethod = false;
  typchkHasBrokenTypeDecl = false;
  typchkHasParseError = false;

  stringSetFree(&typchkBrokenTypeNames);

  for (int i = 0; i < count; i++)
    typchkNameNameless(program[i]);

  return typchkCheckUnit(program, count, /*isStdlib=*/false, info);
}

bool typchkCheckStdlib(AstNode **program, int count) {
  return typchkCheckStdlibWithInfo(program, count, NULL);
}

bool typchkCheckStdlibWithInfo(AstNode **program, int count, TypeInfo *info) {
  return typchkCheckUnit(program, count, /*isStdlib=*/true, info);
}
