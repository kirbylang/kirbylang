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

void typchkSessionBegin(void);
void typchkSessionEnd(void);

// The environment shared by the units of the current session, or NULL if there
// is no session. It holds what the checked units declared.
TypeEnv *typchkSessionEnv(void);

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
