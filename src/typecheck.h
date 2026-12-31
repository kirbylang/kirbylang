#ifndef kirby_typecheck_h
#define kirby_typecheck_h

#include <stdbool.h>

#include "ast.h"
#include "token.h"
#include "type_info.h"
#include "types.h"

typedef struct TypeEnv TypeEnv;

// Shared diagnostic reporting, also used by definite_assignment.c.
void typchkErrorAtToken(Token *token, const char *message);
void typchkErrorAtTokenFmt(Token *token, const char *fmt, ...);

// True for the names a struct, enum, trait or type alias can't take
bool typchkIsBuiltinTypeName(const Token *name);

// The built-in type called `name`, such as `string` or `u8`, or NULL. `never`
// is not one of them, because it has no members.
Type *typchkBuiltinTypeNamed(const Token *name);

void typchkSessionBegin(void);
void typchkSessionEnd(void);

// The environment shared by the units of the current session, or NULL if there
// is no session. It holds what the checked units declared.
TypeEnv *typchkSessionEnv(void);

// How many names of each kind a session holds
typedef struct {
  int declared;
  int functions;
  int aliases;
  int genericAliases;
  int traits;
  int primitiveMethods;
  int primitiveTraitImpls;
  int variables;
} SessionNames;

SessionNames typchkSessionNames(void);

// Forgets the names the session was given after `names` was taken. Methods
// added to a type that is kept stay.
void typchkSessionForgetNamesAfter(SessionNames names);

TypeEnv *typchkTypeEnvCreate(void);
void typchkTypeEnvDestroy(TypeEnv *env);

// Local variable bindings

void typchkTypeEnvBeginScope(TypeEnv *env);
void typchkTypeEnvEndScope(TypeEnv *env);
void typchkTypeEnvDeclare(TypeEnv *env, Token name, Type *type);

// Return a Type pointer for the given name
//
// Returns NULL if not found in type env
Type *typchkTypeEnvLookup(TypeEnv *env, Token name);

// Structs and enums share one namespace
void typchkTypeEnvRegisterDeclared(TypeEnv *env, Token name, Type *type);
// The struct or enum called `name`, or NULL
Type *typchkTypeEnvLookupDeclared(TypeEnv *env, Token name);
// Like typchkTypeEnvLookupDeclared, but NULL for an enum
Type *typchkTypeEnvLookupStruct(TypeEnv *env, Token name);

void typchkTypeEnvRegisterFunction(TypeEnv *env, Token name, Type *type);
Type *typchkTypeEnvLookupFunction(TypeEnv *env, Token name);

// Aliases are resolved to their target when the alias is declared, so
// nothing downstream of typchkResolveType() ever sees an alias -- `type
// Number = f64;` makes `Number` another spelling of `f64`, not a type of
// its own.
void typchkTypeEnvRegisterAlias(TypeEnv *env, Token name, Type *type);
Type *typchkTypeEnvLookupAlias(TypeEnv *env, Token name);

void typchkTypeEnvRegisterTrait(TypeEnv *env, Token name, Type *type);
Type *typchkTypeEnvLookupTrait(TypeEnv *env, Token name);

// Resolve an AstNode to a Type pointer
//
// Returns NULL and reports a `[path:line:column] Error`
Type *typchkResolveType(TypeEnv *env, AstNode *typeAnnotation);

void typchkTypeEnvSetSelfType(TypeEnv *env, Type *selfType);
Type *typchkTypeEnvGetSelfType(TypeEnv *env);

void typchkTypeEnvSetCurrentReturnType(TypeEnv *env, Type *returnType);
Type *typchkTypeEnvGetCurrentReturnType(TypeEnv *env);

// The concrete struct `Self` currently refers to -- see _implTargetType's
// doc comment in typecheck.c.
void typchkTypeEnvSetImplTargetType(TypeEnv *env, Type *implTargetType);
Type *typchkTypeEnvGetImplTargetType(TypeEnv *env);

// Whether a name after a `.` can be used, and why not
typedef enum {
  MEMBER_FOUND,
  // Neither the type nor its traits have a member of that name
  MEMBER_MISSING,
  // Only usable inside an impl of the type
  MEMBER_PRIVATE,
  // Two traits give a method of that name
  MEMBER_AMBIGUOUS,
  // The type has several impls of one generic trait that gives the method. A
  // call can be used when its arguments or its expected type fit one of them
  MEMBER_SEVERAL_IMPLS,
  // A type argument lacks a trait the method's impl needs
  MEMBER_BOUND_NOT_MET,
  // A static method, looked up on a value
  MEMBER_IS_STATIC,
  // An instance method, looked up on a type
  MEMBER_IS_INSTANCE,
} MemberStatus;

// Where a member comes from
typedef enum {
  MEMBER_OF_FIELD,
  // A struct's or an enum's own method
  MEMBER_OF_IMPL,
  // A method a struct or an enum has from an impl of a trait
  MEMBER_OF_TRAIT_IMPL,
  // A method of a type parameter's bound
  MEMBER_OF_BOUND,
  // A method of a built-in type
  MEMBER_OF_PRIMITIVE,
  // The `equals` an enum has without an impl
  MEMBER_OF_DEFAULT_EQ,
} MemberSource;

struct PrimitiveMethod;

typedef struct {
  MemberStatus status;
  // The rest is not set for MEMBER_MISSING
  MemberSource source;
  // For one value or type, so with its type arguments put in. Only set for
  // MEMBER_FOUND, for MEMBER_SEVERAL_IMPLS, where it is that of the first impl,
  // and for a private field.
  Type *type;
  // Position in a TypeInfo's `defs` of the member's declaration, or -1
  int def;
  // The trait a method comes from, and the second one when two do
  InternedName trait;
  InternedName otherTrait;
  // The method of a built-in type, or NULL
  const struct PrimitiveMethod *primitive;
  // The type also has a method of this name that the code can't use, so the
  // name alone could run the wrong one
  bool isNameShared;
} Member;

// How a name after a `.` is used
typedef enum {
  // `value.name` is the field, or the method when there is no such field
  MEMBER_READ,
  // `value.name()` is the method, or the field when there is no such method
  MEMBER_CALLED,
} MemberUse;

// The field or method `name` of a value of type `receiver`. `insideImplOf` is
// the type whose impl the name is used in, or NULL, and gives access to its
// private members. Reports and records nothing. The positions of a tuple are
// not members.
Member typchkFindMember(TypeEnv *env, Type *receiver, Token name, MemberUse use,
                        const Type *insideImplOf);

// Like typchkFindMember, for the static method `name` of `type`
Member typchkFindStaticMember(TypeEnv *env, Type *type, Token name,
                              const Type *insideImplOf);

typedef void (*MemberVisitor)(InternedName name, const Member *member,
                              void *context);

// Says which module the code that uses a member is in, or NULL when it is not
// known. It decides which private members of a type an `impl` can use.
struct Module;
void typchkSetMemberModule(TypeEnv *env, const struct Module *module);

// Gives `visit` each member that typchkFindMember finds with MEMBER_FOUND or
// MEMBER_SEVERAL_IMPLS, once. A field and a method of one name are two members
void typchkForEachMember(TypeEnv *env, Type *receiver, const Type *insideImplOf,
                         MemberVisitor visit, void *context);

// Gives `visit` each static method that typchkFindStaticMember finds with
// MEMBER_FOUND, once
void typchkForEachStaticMember(TypeEnv *env, Type *type,
                               const Type *insideImplOf, MemberVisitor visit,
                               void *context);

Type *typchkInfer(TypeEnv *env, AstNode *node);
bool typchkCheck(TypeEnv *env, AstNode *node, Type *expected);

void typchkCheckStmt(TypeEnv *env, AstNode *node);

bool typchkCheckProgram(AstNode **program, int count);

// Like typchkCheckProgram, and also records what it finds in `info`, which the
// caller owns. NULL records nothing.
bool typchkCheckProgramWithInfo(AstNode **program, int count, TypeInfo *info);

// Like typchkCheckProgram, for the standard library. The traits it declares
// are builtin: no other unit can declare a trait with the same name.
bool typchkCheckStdlib(AstNode **program, int count);

// Like typchkCheckStdlib, and also records what it finds in `info`, which the
// caller owns. NULL records nothing.
bool typchkCheckStdlibWithInfo(AstNode **program, int count, TypeInfo *info);

bool typchkHadError(void);
void typchkResetError(void);

#ifdef KIRBY_TEST
// For tests: how many sentences explaining an expected type have been created
// since the program started
int typchkExplanationCount(void);
#endif

#endif
