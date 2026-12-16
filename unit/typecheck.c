#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/ast.h"
#include "../src/operator_traits.h"
#include "../src/parser.h"
#include "../src/stdlib_source.h"
#include "../src/token.h"
#include "../src/typecheck.h"
#include "../src/types.h"

// Parses `source` and returns the declaredType/paramTypes[0]/returnType
// node from its first declaration -- whichever call site below actually
// needs, they each just want "the NODE_TYPE this snippet produces".
static AstNode *parseFirstVarType(const char *source) {
  int outCount = 0;
  bool hadError = false;
  int endLine = 0;
  AstNode **ast = parse(source, &outCount, &hadError, &endLine);
  assert(!hadError);
  assert(outCount >= 1);
  assert(ast[0]->kind == NODE_VAR_DECL);
  AstNode *declaredType = ast[0]->as.varDecl.declaredType;
  assert(declaredType != NULL);
  return declaredType;
}

// Checks the standard library into the current session, which declares the
// builtin traits.
static void checkStdlibIntoSession(void) {
  int count = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parseStdlib(KIRBY_STDLIB, &count, &hadParseError, &endLine);
  assert(!hadParseError);
  assert(typchkCheckStdlib(ast, count));
  astFreeAll();
  free(ast);
}

static void test_scope_declare_and_lookup(void) {
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);

  typchkTypeEnvDeclare(env, tokenFromCString("x"), typeF64());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == typeF64());
  assert(typchkTypeEnvLookup(env, tokenFromCString("missing")) == NULL);

  typchkTypeEnvEndScope(env);
  typchkTypeEnvDestroy(env);
}

static void test_scope_shadowing(void) {
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env); // outer
  typchkTypeEnvDeclare(env, tokenFromCString("x"), typeF64());

  typchkTypeEnvBeginScope(env); // inner
  typchkTypeEnvDeclare(env, tokenFromCString("x"), typeString());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) ==
         typeString()); // inner wins
  typchkTypeEnvEndScope(env);

  // Back in the outer scope -- inner's shadow is gone.
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == typeF64());

  typchkTypeEnvEndScope(env);
  typchkTypeEnvDestroy(env);
}

static void test_struct_and_function_registries(void) {
  TypeEnv *env = typchkTypeEnvCreate();

  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  typchkTypeEnvRegisterDeclared(env, tokenFromCString("Point"), point);
  assert(typchkTypeEnvLookupStruct(env, tokenFromCString("Point")) == point);
  assert(typchkTypeEnvLookupStruct(env, tokenFromCString("Missing")) == NULL);

  Type *addParams[] = {typeF64(), typeF64()};
  Type *add = typeFunction(addParams, 2, typeF64());
  typchkTypeEnvRegisterFunction(env, tokenFromCString("add"), add);
  assert(typchkTypeEnvLookupFunction(env, tokenFromCString("add")) == add);
  assert(typchkTypeEnvLookupFunction(env, tokenFromCString("missing")) == NULL);

  typchkTypeEnvDestroy(env);
}

static void test_resolve_primitives(void) {
  TypeEnv *env = typchkTypeEnvCreate();

  assert(typchkResolveType(env, parseFirstVarType("var x: unit;")) ==
         typeUnit());
  assert(typchkResolveType(env, parseFirstVarType("var x: bool;")) ==
         typeBool());
  assert(typchkResolveType(env, parseFirstVarType("var x: string;")) ==
         typeString());
  assert(typchkResolveType(env, parseFirstVarType("var x: f64;")) == typeF64());

  typchkTypeEnvDestroy(env);
}

static void test_resolve_registered_struct(void) {
  TypeEnv *env = typchkTypeEnvCreate();
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  typchkTypeEnvRegisterDeclared(env, tokenFromCString("Point"), point);

  assert(typchkResolveType(env, parseFirstVarType("var x: Point;")) == point);

  typchkTypeEnvDestroy(env);
}

static void test_resolve_unknown_name_errors(void) {
  TypeEnv *env = typchkTypeEnvCreate();
  typchkResetError();

  Type *result = typchkResolveType(env, parseFirstVarType("var x: Bogus;"));
  assert(result == NULL);
  assert(typchkHadError());

  typchkResetError();
  typchkTypeEnvDestroy(env);
}

static void test_resolve_generic_type_errors(void) {
  TypeEnv *env = typchkTypeEnvCreate();
  typchkResetError();

  Type *result =
      typchkResolveType(env, parseFirstVarType("var x: Array[f64];"));
  assert(result == NULL);
  assert(typchkHadError());

  typchkResetError();
  typchkTypeEnvDestroy(env);
}

static void test_resolve_function_type(void) {
  TypeEnv *env = typchkTypeEnvCreate();

  Type *result = typchkResolveType(
      env, parseFirstVarType("var x: fun (f64, f64) => f64;"));
  assert(result != NULL);
  assert(result->kind == TYPE_FN);
  assert(result->as.function.paramCount == 2);
  assert(result->as.function.paramTypes[0] == typeF64());
  assert(result->as.function.paramTypes[1] == typeF64());
  assert(result->as.function.returnType == typeF64());

  // Zero-param case, and a nested function type in the param list.
  Type *nested = typchkResolveType(
      env, parseFirstVarType("var x: fun (fun () => bool) => unit;"));
  assert(nested != NULL);
  assert(nested->as.function.paramCount == 1);
  Type *innerParam = nested->as.function.paramTypes[0];
  assert(innerParam->kind == TYPE_FN);
  assert(innerParam->as.function.paramCount == 0);
  assert(innerParam->as.function.returnType == typeBool());
  assert(nested->as.function.returnType == typeUnit());

  typchkTypeEnvDestroy(env);
}

static void test_resolve_function_type_propagates_inner_error(void) {
  TypeEnv *env = typchkTypeEnvCreate();
  typchkResetError();

  // The unknown type is buried inside a function-type parameter --
  // typchkResolveType() must still catch it, not just check the top level.
  Type *result =
      typchkResolveType(env, parseFirstVarType("var x: fun (Bogus) => unit;"));
  assert(result == NULL);
  assert(typchkHadError());

  typchkResetError();
  typchkTypeEnvDestroy(env);
}

// Parses `source` and runs typchkCheckStmt() over every top-level declaration
// in order -- doesn't populate struct/function registries the way
// typchkCheckProgram() does (see typchkCheckStmt's NODE_STRUCT/NODE_IMPL case);
// tests below that need a struct register it directly via
// typchkTypeEnvRegisterDeclared().
static TypeEnv *checkProgram(const char *source) {
  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parse(source, &outCount, &hadParseError, &endLine);
  assert(!hadParseError);

  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);
  for (int i = 0; i < outCount; i++) {
    typchkCheckStmt(env, ast[i]);
  }
  return env;
}

static void test_literals(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var a = 5; var b = \"hi\"; var c = true; "
                              "var d = nil;");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("a")) ==
         typeNumber(NUMBER_KIND_I64));
  assert(typchkTypeEnvLookup(env, tokenFromCString("b")) == typeString());
  assert(typchkTypeEnvLookup(env, tokenFromCString("c")) == typeBool());
  assert(typchkTypeEnvLookup(env, tokenFromCString("d")) == typeUnit());
  typchkTypeEnvDestroy(env);
}

static void test_binary_arithmetic_and_concat(void) {
  typchkResetError();
  TypeEnv *env = checkProgram(
      "var sum = 1 + 2; var product = 3 * 4; var greeting = \"a\" + \"b\";");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("sum")) ==
         typeNumber(NUMBER_KIND_I64));
  assert(typchkTypeEnvLookup(env, tokenFromCString("product")) ==
         typeNumber(NUMBER_KIND_I64));
  assert(typchkTypeEnvLookup(env, tokenFromCString("greeting")) ==
         typeString());
  typchkTypeEnvDestroy(env);
}

static void test_binary_plus_mismatch_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = 1 + \"two\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_binary_arithmetic_requires_f64(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = \"a\" - \"b\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_comparisons(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgram("var a = 1 < 2; var b = 1 == 1; var c = true == false;");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("a")) == typeBool());
  assert(typchkTypeEnvLookup(env, tokenFromCString("b")) == typeBool());
  assert(typchkTypeEnvLookup(env, tokenFromCString("c")) == typeBool());
  typchkTypeEnvDestroy(env);
}

static void test_equality_requires_same_type(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = 1 == \"one\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_ordering_requires_f64(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = \"a\" < \"b\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_unary(void) {
  typchkResetError();
  TypeEnv *env = checkProgram(
      "var a = !true; var b = !(1 > 2); var c = !!false; var d = -5;");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("a")) == typeBool());
  assert(typchkTypeEnvLookup(env, tokenFromCString("b")) == typeBool());
  assert(typchkTypeEnvLookup(env, tokenFromCString("c")) == typeBool());
  assert(typchkTypeEnvLookup(env, tokenFromCString("d")) ==
         typeNumber(NUMBER_KIND_I64));
  typchkTypeEnvDestroy(env);
}

static void test_not_requires_bool(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = !5;");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_negate_requires_f64(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = -\"a\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_and_or_produce_bool(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var flag = true or false;");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("flag")) == typeBool());
  typchkTypeEnvDestroy(env);
}

static void test_and_or_non_bool_operand_errors(void) {
  typchkResetError();
  // `or` takes bools. It does not pick a default for an empty string.
  TypeEnv *env = checkProgram("var name = \"\" or \"default\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_and_or_mismatched_type_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = true and \"oops\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_nullish_on_value_that_is_not_an_option_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = \"held\" ?? \"fallback\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_function_call_checked(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgram("fun add(a: f64, b: f64): f64 = a + b; var x = add(1, 2);");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == typeF64());
  typchkTypeEnvDestroy(env);
}

static void test_function_call_wrong_arg_type_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("fun add(a: f64, b: f64): f64 = a + b; var x = "
                              "add(1, \"two\");");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_function_call_wrong_arity_errors(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgram("fun add(a: f64, b: f64): f64 = a + b; var x = add(1);");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

// Checks `declarations` as the standard library, then `source` as a program,
// in one session. The caller ends the session.
static TypeEnv *checkProgramWithNatives(const char *declarations,
                                        const char *source) {
  int count = 0;
  bool hadParseError = false;
  int endLine = 0;

  typchkSessionBegin();
  AstNode **natives =
      parseStdlib(declarations, &count, &hadParseError, &endLine);
  assert(!hadParseError);
  assert(typchkCheckStdlib(natives, count));
  free(natives);

  AstNode **ast = parse(source, &count, &hadParseError, &endLine);
  assert(!hadParseError);

  TypeEnv *env = typchkSessionEnv();
  for (int i = 0; i < count; i++) {
    typchkCheckStmt(env, ast[i]);
  }
  free(ast);
  return env;
}

static void test_native_call_with_a_signature_is_checked(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgramWithNatives("native fun @clock(): f64;", "var x = @clock();");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == typeF64());
  typchkSessionEnd();
}

static void test_native_call_without_a_signature_is_unchecked(void) {
  typchkResetError();
  // `@typeof` has no signature, so the call is presumed native, not an error,
  // and infers as "no opinion."
  TypeEnv *env = checkProgram("var x = @typeof(1);");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == NULL);
  typchkTypeEnvDestroy(env);
}

static void test_generic_array_param_accepts_every_array(void) {
  const char *listLen = "native fun @list_len[T](list: [T]): i64;";

  typchkResetError();
  TypeEnv *env = checkProgramWithNatives(
      listLen, "var a = @list_len([1, 2]); var b = @list_len([]); "
               "var c = @list_len([\"x\"]);");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("a")) ==
         typeNumber(NUMBER_KIND_I64));
  typchkSessionEnd();

  typchkResetError();
  checkProgramWithNatives(listLen, "var d = @list_len(\"abc\");");
  assert(typchkHadError());
  typchkSessionEnd();
  typchkResetError();
}

#define TEST_MAP "native fun @test_map[T, U](list: [T], f: fun (T) => U): [U];"

static void test_generic_call_fills_params_from_a_lambda(void) {
  typchkResetError();
  TypeEnv *env = checkProgramWithNatives(
      TEST_MAP "native fun @text(value: number): string;",
      "var names = @test_map([1, 2], fun (n) { @text(n) });");
  assert(!typchkHadError());
  Type *names = typchkTypeEnvLookup(env, tokenFromCString("names"));
  assert(names != NULL && names->kind == TYPE_LIST);
  assert(names->as.list.elementType == typeString());
  typchkSessionEnd();
}

static void test_generic_call_fills_three_params(void) {
  typchkResetError();
  TypeEnv *env = checkProgramWithNatives(
      "native fun @test_combine[T, U, V](a: T, b: U, f: fun (T, U) => V): V;"
      "native fun @text(value: number): string;",
      "var joined = @test_combine(1, \"a\", fun (n, s) { s + @text(n) });");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("joined")) == typeString());
  typchkSessionEnd();
}

static void test_generic_call_reports_a_mismatch(void) {
  typchkResetError();
  checkProgramWithNatives(TEST_MAP, "@test_map([1], fun (n: string) { n });");
  assert(typchkHadError());
  typchkSessionEnd();
}

static void test_generic_call_leaves_unfilled_params_unknown(void) {
  typchkResetError();
  TypeEnv *env = checkProgramWithNatives(
      TEST_MAP, "var mapped = @test_map([], fun (n) { n });");
  assert(!typchkHadError());
  Type *mapped = typchkTypeEnvLookup(env, tokenFromCString("mapped"));
  assert(mapped != NULL && mapped->kind == TYPE_LIST);
  assert(mapped->as.list.elementType == NULL);
  typchkSessionEnd();
}

// A generic function used as a value has no single type to give it.
static void test_generic_function_as_a_value_is_unknown(void) {
  typchkResetError();
  TypeEnv *env = checkProgramWithNatives(TEST_MAP, "var map = @test_map;");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("map")) == NULL);
  typchkSessionEnd();
}

static void test_struct_instance_field_and_method_access(void) {
  typchkResetError();
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);

  UninternedTypeMember fields[] = {{tokenFromCString("balance"), typeF64()}};
  Type *f64ToF64Params[] = {typeF64()};
  Type *depositType = typeFunction(f64ToF64Params, 1, typeF64());
  Type *account = typeStruct(tokenFromCString("Account"), fields, 1);
  typeDeclaredAddInstanceMethod(account, tokenFromCString("deposit"),
                                depositType,
                                /*isPublic=*/true);
  typchkTypeEnvRegisterDeclared(env, tokenFromCString("Account"), account);
  typchkTypeEnvDeclare(env, tokenFromCString("a"), account);

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parse("var balance = a.balance; var result = a.deposit(50);",
                        &outCount, &hadParseError, &endLine);
  assert(!hadParseError);
  for (int i = 0; i < outCount; i++)
    typchkCheckStmt(env, ast[i]);

  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("balance")) == typeF64());
  assert(typchkTypeEnvLookup(env, tokenFromCString("result")) == typeF64());

  typchkTypeEnvDestroy(env);
}

static void test_struct_static_method_access(void) {
  typchkResetError();
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);

  Type *pointType = typeStruct(tokenFromCString("Point"), NULL, 0);
  Type *newParams[] = {typeF64(), typeF64()};
  Type *newType = typeFunction(newParams, 2, pointType);
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  typeDeclaredAddStaticMethod(point, tokenFromCString("new"), newType,
                              /*isPublic=*/true);

  typchkTypeEnvRegisterDeclared(env, tokenFromCString("Point"), point);

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast =
      parse("var p = Point.new(1, 2);", &outCount, &hadParseError, &endLine);
  assert(!hadParseError);
  for (int i = 0; i < outCount; i++)
    typchkCheckStmt(env, ast[i]);

  assert(!typchkHadError());
  // p's type is a *different* Type* instance than `point` (nominal
  // equality, not pointer identity) -- typesEqual is the right check.
  assert(typesEqual(typchkTypeEnvLookup(env, tokenFromCString("p")), point));

  typchkTypeEnvDestroy(env);
}

static void test_local_variable_shadows_struct_name_for_get(void) {
  typchkResetError();
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);

  // Register a real struct "Point" with a static method "origin" -- then
  // declare a *local variable*, also named "Point", holding an unrelated
  // struct with a field "x". Point.x should resolve through the local
  // shadowing the struct name (matching how a local shadows a global of
  // the same name at the bytecode level today), not accidentally hit
  // static-method lookup against the real Point struct.
  Type *originType =
      typeFunction(NULL, 0, typeStruct(tokenFromCString("Point"), NULL, 0));
  Type *pointStructType = typeStruct(tokenFromCString("Point"), NULL, 0);
  typeDeclaredAddStaticMethod(pointStructType, tokenFromCString("origin"),
                              originType, /*isPublic=*/true);
  typchkTypeEnvRegisterDeclared(env, tokenFromCString("Point"),
                                pointStructType);

  UninternedTypeMember otherFields[] = {{tokenFromCString("x"), typeF64()}};
  Type *otherType = typeStruct(tokenFromCString("Other"), otherFields, 1);
  typchkTypeEnvDeclare(env, tokenFromCString("Point"),
                       otherType); // shadows the struct

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast =
      parse("var result = Point.x;", &outCount, &hadParseError, &endLine);
  assert(!hadParseError);
  typchkCheckStmt(env, ast[0]);

  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("result")) == typeF64());

  typchkTypeEnvDestroy(env);
}

static void test_struct_unknown_field_errors(void) {
  typchkResetError();
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  typchkTypeEnvDeclare(env, tokenFromCString("p"), point);

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast =
      parse("var x = p.bogus;", &outCount, &hadParseError, &endLine);
  assert(!hadParseError);
  typchkCheckStmt(env, ast[0]);

  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_struct_init(void) {
  typchkResetError();
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);
  UninternedTypeMember fields[] = {{tokenFromCString("x"), typeF64()},
                                   {tokenFromCString("y"), typeF64()}};
  Type *point = typeStruct(tokenFromCString("Point"), fields, 2);
  typchkTypeEnvRegisterDeclared(env, tokenFromCString("Point"), point);

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parse("var p = Point { x: 1, y: 2 };", &outCount,
                        &hadParseError, &endLine);
  assert(!hadParseError);
  typchkCheckStmt(env, ast[0]);

  assert(!typchkHadError());
  assert(typesEqual(typchkTypeEnvLookup(env, tokenFromCString("p")), point));
  typchkTypeEnvDestroy(env);
}

static void test_struct_init_wrong_field_type_errors(void) {
  typchkResetError();
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);
  UninternedTypeMember fields[] = {{tokenFromCString("x"), typeF64()}};
  Type *point = typeStruct(tokenFromCString("Point"), fields, 1);
  typchkTypeEnvRegisterDeclared(env, tokenFromCString("Point"), point);

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parse("var p = Point { x: \"wrong\" };", &outCount,
                        &hadParseError, &endLine);
  assert(!hadParseError);
  typchkCheckStmt(env, ast[0]);

  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_self_type(void) {
  typchkResetError();
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);
  Type *point = typeStruct(tokenFromCString("Point"), NULL, 0);
  // Sets self-type directly to test typchkInferSelf() in isolation, rather
  // than going through a whole method body via typchkCheckFunctionBody().
  typchkTypeEnvSetSelfType(env, point);

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parse("var x = self;", &outCount, &hadParseError, &endLine);
  assert(!hadParseError);
  typchkCheckStmt(env, ast[0]);

  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == point);

  typchkTypeEnvDestroy(env);
}

static void test_self_outside_method_errors(void) {
  typchkResetError();
  TypeEnv *env = typchkTypeEnvCreate();
  typchkTypeEnvBeginScope(env);
  // No typchkTypeEnvSetSelfType call -- stays NULL, matching "not currently
  // checking a method body." The parser itself allows bare `self`
  // anywhere (the compiler's own "self outside a method" rejection is a
  // separate, later, compile-time check, not a parse-time one) -- this
  // confirms the checker reports its own diagnostic if that compiler
  // typchkCheck somehow didn't already catch it first.
  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parse("var x = self;", &outCount, &hadParseError, &endLine);
  assert(!hadParseError);
  typchkCheckStmt(env, ast[0]);

  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_array_literal_and_index(void) {
  typchkResetError();
  TypeEnv *env = checkProgram(
      "var nums = [1, 2, 3]; var first = nums[0]; var empty: [i64] = [];");
  assert(!typchkHadError());
  Type *numsType = typchkTypeEnvLookup(env, tokenFromCString("nums"));
  assert(numsType != NULL && numsType->kind == TYPE_ARRAY);
  assert(numsType->as.array.length == 3);
  assert(numsType->as.array.elementType == typeNumber(NUMBER_KIND_I64));
  assert(typchkTypeEnvLookup(env, tokenFromCString("first")) ==
         typeNumber(NUMBER_KIND_I64));
  Type *emptyType = typchkTypeEnvLookup(env, tokenFromCString("empty"));
  assert(emptyType != NULL && emptyType->kind == TYPE_LIST);
  assert(emptyType->as.list.elementType == typeNumber(NUMBER_KIND_I64));
  typchkTypeEnvDestroy(env);
}

static void test_annotated_literal_is_a_list_or_an_array(void) {
  typchkResetError();
  TypeEnv *env = checkProgram(
      "var xs: [i64] = [1, 2]; var ys: [i64; 2] = [1, 2]; var zs: [i64] = [];");
  assert(!typchkHadError());
  Type *xs = typchkTypeEnvLookup(env, tokenFromCString("xs"));
  Type *ys = typchkTypeEnvLookup(env, tokenFromCString("ys"));
  Type *zs = typchkTypeEnvLookup(env, tokenFromCString("zs"));
  assert(xs != NULL && xs->kind == TYPE_LIST);
  assert(ys != NULL && ys->kind == TYPE_ARRAY && ys->as.array.length == 2);
  assert(zs != NULL && zs->kind == TYPE_LIST);
  typchkTypeEnvDestroy(env);
}

static void test_empty_literal_needs_a_type(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var xs = [];");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();

  env = checkProgram("var xs: [i64; 0] = [];");
  assert(!typchkHadError());
  Type *xs = typchkTypeEnvLookup(env, tokenFromCString("xs"));
  assert(xs != NULL && xs->kind == TYPE_ARRAY && xs->as.array.length == 0);
  typchkTypeEnvDestroy(env);
}

static void test_array_literal_with_wrong_count_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var xs: [i64; 3] = [1, 2];");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_array_literal_index_past_the_end_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var xs = [1, 2]; var x = xs[2];");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();

  env = checkProgram("var xs = [1, 2]; var i = 2; var x = xs[i];");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_array_heterogeneous_elements_error(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = [1, \"two\"];");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_index_non_array_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x = 5; var y = x[0];");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_if_expression(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgram("fun test(a: bool): string = if (a) \"yes\" else \"no\";");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_if_expression_missing_else_with_non_unit_branch_errors(void) {
  typchkResetError();
  // No else -- implicit else is unit, "yes" is string, mismatch.
  TypeEnv *env = checkProgram("fun test(a: bool): string = if (a) \"yes\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_if_statement_with_unit_branches_is_fine(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgram("fun test(a: bool): unit { if (a) { @println(\"hi\"); } }");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_block_expression(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var result = { var a = 1; var b = 2; a + b };");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("result")) ==
         typeNumber(NUMBER_KIND_I64));
  typchkTypeEnvDestroy(env);
}

static void test_function_implicit_return_checked_against_declared_type(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("fun sum(a: f64, b: f64): f64 { a + b }");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_function_wrong_implicit_return_type_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("fun sum(a: f64, b: f64): string { a + b }");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_return_statement_checked(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("fun sum(a: f64, b: f64): f64 { return a + b; }");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_return_wrong_type_errors(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgram("fun sum(a: f64, b: f64): f64 { return \"oops\"; }");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_recursive_function(void) {
  typchkResetError();
  TypeEnv *env = checkProgram(
      "fun fib(n: f64): f64 { if (n < 2) return n; return fib(n - 1) + "
      "fib(n - 2); }");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_lambda_with_explicit_types(void) {
  typchkResetError();
  TypeEnv *env = checkProgram(
      "var add = fun (a: f64, b: f64) { a + b }; var x = add(1, 2);");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == typeF64());
  typchkTypeEnvDestroy(env);
}

static void test_lambda_contextual_inference(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgram("var handler: fun (f64) => f64 = fun (x) { x + 1 };");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_lambda_untyped_without_context_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var f = fun (x) { x };");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_while_loop(void) {
  typchkResetError();
  TypeEnv *env = checkProgram(
      "fun countdown(n: f64): unit { while (n > 0) { n = n - 1; } }");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_while_condition_not_bool_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("while (\"x\") { @println(1); }");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_for_loop_scopes_its_variable(void) {
  typchkResetError();
  TypeEnv *env =
      checkProgram("for (var i = 0; i < 10; i = i + 1) { @println(i); }");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static void test_var_with_annotation_checks_initializer(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x: f64 = \"wrong\";");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_uninitialized_var_with_type_is_fine(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x: f64;");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == typeF64());
  typchkTypeEnvDestroy(env);
}

static void test_uninitialized_var_without_type_errors(void) {
  typchkResetError();
  TypeEnv *env = checkProgram("var x;");
  assert(typchkHadError());
  typchkTypeEnvDestroy(env);
  typchkResetError();
}

static void test_unresolved_variable_is_presumed_native_not_an_error(void) {
  typchkResetError();
  // No such Kirby-level declaration anywhere -- presumed native, per
  // typchkInferVariable()'s documented design. A real typo still surfaces, just
  // at runtime ("Undefined variable"), not statically -- there's no way
  // to distinguish the two cases without a native signature to check
  // against.
  TypeEnv *env = checkProgram("var x = bogus;");
  assert(!typchkHadError());
  assert(typchkTypeEnvLookup(env, tokenFromCString("x")) == NULL);
  typchkTypeEnvDestroy(env);
}

static void test_nested_function_and_closure(void) {
  typchkResetError();
  TypeEnv *env = checkProgram(
      "fun outer(): fun () => i64 { var a = 123; fun inner(): i64 { "
      "return a; } return inner; }");
  assert(!typchkHadError());
  typchkTypeEnvDestroy(env);
}

static bool typecheckSourceParsedAs(const char *source, bool parsedAsStdlib) {
  typchkSessionBegin();
  checkStdlibIntoSession();

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parsedAsStdlib
                      ? parseStdlib(source, &outCount, &hadParseError, &endLine)
                      : parse(source, &outCount, &hadParseError, &endLine);
  assert(!hadParseError);
  bool ok = typchkCheckProgram(ast, outCount);

  typchkSessionEnd();
  return ok;
}

static bool typecheckSource(const char *source) {
  return typecheckSourceParsedAs(source, false);
}

static void test_struct_private_instance_method_uncallable_from_outside(void) {
  // Structs now get compile-time visibility enforcement instead of only
  // failing at runtime via canAccess() in vm.c.
  typchkResetError();
  bool ok = typecheckSource("struct Greeter {}\n"
                            "impl Greeter {\n"
                            "  fun greet(self): string = \"hi\";\n"
                            "}\n"
                            "@println(Greeter {}.greet());\n");
  assert(!ok);
}

static void test_struct_private_static_method_uncallable_from_outside(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point {}\n"
                            "impl Point {\n"
                            "  fun origin(): Point = Point {};\n"
                            "}\n"
                            "@println(Point.origin());\n");
  assert(!ok);
}

static void test_struct_private_method_callable_from_own_impl_block(void) {
  // Visibility is per-*type*, not per-impl-block: a private method is
  // reachable from any impl block for the same struct, including a
  // different one than the one that declared it.
  typchkResetError();
  bool ok =
      typecheckSource("struct Greeter {}\n"
                      "impl Greeter {\n"
                      "  fun secret(self): string = \"hi\";\n"
                      "}\n"
                      "impl Greeter {\n"
                      "  pub fun use_secret(self): string = self.secret();\n"
                      "}\n");
  assert(ok);
}

static void test_program_fully_typed_struct_and_methods(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "struct Point {\n"
      "  pub var x: f64;\n"
      "  pub var y: f64;\n"
      "}\n"
      "impl Point {\n"
      "  pub fun new(x: f64, y: f64): Point = Point { x: x, y: y };\n"
      "  pub fun sum(self): f64 = self.x + self.y;\n"
      "}\n"
      "var p = Point.new(1, 2);\n"
      "@println(p.sum());\n");
  assert(ok);
}

static void test_program_missing_param_type_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("fun add(a: f64, b): f64 = a + b;");
  assert(!ok);
}

static void test_program_missing_return_type_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("fun add(a: f64, b: f64) = a + b;");
  assert(!ok);
}

static void test_program_missing_struct_field_type_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; pub var y; }");
  assert(!ok);
}

static void test_program_self_referential_struct(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Node {\n"
                            "  var value: f64;\n"
                            "  var next: Node;\n"
                            "}\n");
  assert(ok);
}

static void test_program_forward_referencing_struct_field(void) {
  typchkResetError();
  bool ok = typecheckSource("struct B { var value: f64; }\n"
                            "struct A { var b: B; }\n");
  assert(ok);
}

static void test_program_multiple_impl_blocks(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Counter {\n"
                            "  var count: f64;\n"
                            "}\n"
                            "impl Counter {\n"
                            "  pub fun new(): Counter = Counter { count: 0 };\n"
                            "}\n"
                            "impl Counter {\n"
                            "  pub fun get(self): f64 = self.count;\n"
                            "}\n"
                            "var c = Counter.new();\n"
                            "@println(c.get());\n");
  assert(ok);
}

static void test_program_impl_before_struct_declaration(void) {
  typchkResetError();
  bool ok = typecheckSource("impl Point {\n"
                            "  pub fun origin(): Point = Point { x: 0 };\n"
                            "}\n"
                            "struct Point {\n"
                            "  pub var x: f64;\n"
                            "}\n"
                            "var p = Point.origin();\n"
                            "@println(p.x);\n");
  assert(ok);
}

static void test_program_mutually_recursive_functions(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "fun is_even(n: f64): bool { if (n == 0) return true; return "
      "is_odd(n - 1); }\n"
      "fun is_odd(n: f64): bool { if (n == 0) return false; return "
      "is_even(n - 1); }\n"
      "@println(is_even(10));\n");
  assert(ok);
}

static void test_program_method_body_type_error_caught(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "impl Point {\n"
                            "  pub fun bad(self): string = self.x;\n"
                            "}\n");
  assert(!ok);
}

static void test_program_correct_generic_calls_write_no_explanation(void) {
  typchkResetError();
  int before = typchkExplanationCount();
  // Parsed as the standard library, which can declare `const` parameters
  bool ok = typecheckSourceParsedAs(
      "struct Pair[T] { pub left: T; pub right: T; }\n"
      "fun same[T](first: T, second: T): unit {}\n"
      "fun scores[T](best: T, all: [T]): unit {}\n"
      "fun check[T](value: T, test: fun (T) => T): unit {}\n"
      "fun rows[T, const N](a: [T; N], b: [T; N]): unit {}\n"
      "fun entry[T](id: T, row: (T, bool)): unit {}\n"
      "fun main(): unit {\n"
      "  let byte: u8 = 1;\n"
      "  same(byte, 2);\n"
      "  scores(1, [2, 3]);\n"
      "  check(1, fun (x) { return x; });\n"
      "  rows([1, 2], [3, 4]);\n"
      "  entry(1, (2, true));\n"
      "  let pair = Pair { left: 1, right: 2 };\n"
      "}\n",
      true);
  assert(ok);
  assert(typchkExplanationCount() == before);
}

static void test_program_generic_mismatch_writes_one_explanation(void) {
  typchkResetError();
  int before = typchkExplanationCount();
  bool ok =
      typecheckSource("fun scores[T](best: T, all: [T]): unit {}\n"
                      "fun main(): unit { scores(1, [2, \"three\"]); }\n");
  assert(!ok);
  assert(typchkExplanationCount() == before + 1);
}

static void test_program_correct_member_values_write_no_explanation(void) {
  typchkResetError();
  int before = typchkExplanationCount();
  bool ok =
      typecheckSource("struct Box[T] { pub value: T; pub items: [T]; }\n"
                      "impl Box[T] { pub fun put(self, value: T): unit {} }\n"
                      "fun main(): unit {\n"
                      "  let box: Box[i64] = Box { value: 1, items: [2] };\n"
                      "  box.put(3);\n"
                      "  box.value = 4;\n"
                      "  let numbers: [i64] = [1];\n"
                      "  numbers.push(2);\n"
                      "  numbers[0] = 3;\n"
                      "}\n");
  assert(ok);
  assert(typchkExplanationCount() == before);
}

static void test_program_list_item_mismatch_writes_no_explanation(void) {
  typchkResetError();
  int before = typchkExplanationCount();
  bool ok = typecheckSource("fun main(): unit {\n"
                            "  let numbers: [i64] = [1];\n"
                            "  numbers[0] = \"two\";\n"
                            "}\n");
  assert(!ok);
  assert(typchkExplanationCount() == before);
}

static void test_program_struct_method_mismatch_writes_one_explanation(void) {
  typchkResetError();
  int before = typchkExplanationCount();
  bool ok =
      typecheckSource("struct Box[T] { pub value: T; }\n"
                      "impl Box[T] { pub fun put(self, value: T): unit {} }\n"
                      "fun main(): unit {\n"
                      "  let box = Box { value: 1 };\n"
                      "  box.put(\"two\");\n"
                      "}\n");
  assert(!ok);
  assert(typchkExplanationCount() == before + 1);
}

static void test_program_correct_array_literals_write_no_explanation(void) {
  typchkResetError();
  int before = typchkExplanationCount();
  bool ok = typecheckSource("fun main(): unit {\n"
                            "  let numbers = [1, 2, 3];\n"
                            "  let nested = [[1], [2]];\n"
                            "  let mixed = [1, 2.5];\n"
                            "}\n");
  assert(ok);
  assert(typchkExplanationCount() == before);
}

static void test_program_array_item_mismatch_writes_no_explanation(void) {
  typchkResetError();
  int before = typchkExplanationCount();
  bool ok =
      typecheckSource("fun main(): unit { let a = [1, 2, \"three\"]; }\n");
  assert(!ok);
  assert(typchkExplanationCount() == before);
}

static void test_program_correct_plain_values_write_no_explanation(void) {
  typchkResetError();
  int before = typchkExplanationCount();
  bool ok = typecheckSource("struct Point { pub x: i64; }\n"
                            "struct Box[T] { pub value: T; pub size: i64; }\n"
                            "fun double(n: i64): i64 { return n * 2; }\n"
                            "fun main(): unit {\n"
                            "  var total = double(1);\n"
                            "  total = double(total);\n"
                            "  let point = Point { x: 2 };\n"
                            "  let box = Box { value: true, size: 3 };\n"
                            "}\n");
  assert(ok);
  assert(typchkExplanationCount() == before);
}

static void assertWritesOneExplanation(const char *source) {
  typchkResetError();
  int before = typchkExplanationCount();
  assert(!typecheckSource(source));
  assert(typchkExplanationCount() == before + 1);
}

static void test_program_plain_mismatches_write_one_explanation_each(void) {
  // An argument
  assertWritesOneExplanation("fun take(n: i64): unit {}\n"
                             "fun main(): unit { take(\"one\"); }\n");
  // A struct field
  assertWritesOneExplanation(
      "struct Point { pub x: i64; }\n"
      "fun main(): unit { let p = Point { x: \"one\" }; }\n");
  // A plain field of a generic struct
  assertWritesOneExplanation(
      "struct Box[T] { pub value: T; pub size: i64; }\n"
      "fun main(): unit { let b = Box { value: 1, size: \"one\" }; }\n");
  // A variable
  assertWritesOneExplanation("fun main(): unit { var n = 1; n = \"one\"; }\n");
  // A returned value
  assertWritesOneExplanation("fun one(): i64 { return \"one\"; }\n"
                             "fun main(): unit {}\n");
}

static void test_program_body_falling_off_the_end_errors(void) {
  typchkResetError();
  bool ok = typecheckSource("fun f(): f64 { @println(1); }\n");
  assert(!ok);
}

static void test_program_return_on_only_one_branch_errors(void) {
  typchkResetError();
  bool ok = typecheckSource("fun f(c: bool): f64 { if (c) { return 1; } }\n");
  assert(!ok);
}

static void test_program_return_on_both_branches_is_fine(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "fun f(c: bool): f64 { if (c) { return 1; } else { return 2; } }\n");
  assert(ok);
}

static void test_program_unit_body_needs_no_return(void) {
  typchkResetError();
  bool ok = typecheckSource("fun f(): unit { @println(1); }\n");
  assert(ok);
}

static void test_program_lambda_falling_off_the_end_errors(void) {
  typchkResetError();
  bool ok =
      typecheckSource("let f: fun () => f64 = fun (): f64 { @println(1); };\n");
  assert(!ok);
}

static void test_program_nested_closure_captures_self(void) {
  typchkResetError();
  // A nested *function* (not a lambda) declared inside a method,
  // referencing self.
  bool ok =
      typecheckSource("struct Struct { var value: f64; }\n"
                      "impl Struct {\n"
                      "  pub fun print_self(self): fun () => f64 {\n"
                      "    fun inner_closure(): f64 { return self.value; }\n"
                      "    return inner_closure;\n"
                      "  }\n"
                      "}\n");
  assert(ok);
}

static void test_type_alias_chained(void) {
  typchkResetError();
  bool ok = typecheckSource("type A = B;\n"
                            "type B = f64\n;"
                            "let value: A = 7;\n"
                            "@println(value);\n");
  assert(ok);
}

static void test_type_alias_cycle_errors(void) {
  typchkResetError();
  bool ok = typecheckSource("type A = B;\n"
                            "type B = A;\n"
                            "let value: A = 1;\n");
  assert(!ok);
}

static void test_type_alias_to_struct(void) {
  typchkResetError();
  bool ok = typecheckSource("type Coord = Point;\n"
                            "struct Point {\n"
                            "  pub var x: f64;\n"
                            "}\n"
                            "impl Point {\n"
                            "  pub fun new(x: f64): Coord = Point { x: x };\n"
                            "}\n"
                            "let p: Coord = Point.new(3);\n"
                            "@println(p.x);\n");
  assert(ok);
}

static void test_type_alias_used_as_type(void) {
  typchkResetError();
  bool ok = typecheckSource("type Number = f64;\n"
                            "type Text = string;\n"
                            "let count: Number = 42;\n"
                            "let name: Text = \"Kirby\";\n"
                            "fun add(a: Number, b: Number): Number = a + b;\n"
                            "@println(count);\n"
                            "@println(name);\n"
                            "@println(add(1, 2));\n");
  assert(ok);
}

static void test_type_alias_wrong_type_errors(void) {
  typchkResetError();
  bool ok = typecheckSource("type Number = f64;\n"
                            "let count: Number = \"not a number\";\n");
  assert(!ok);
}

static void test_program_trait_basic_impl_and_call(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point {\n"
                            "  pub var x: f64;\n"
                            "}\n"
                            "impl Display for Point {\n"
                            "  pub fun to_string(self): string = \"Point\";\n"
                            "}\n"
                            "var p = Point { x: 1 };\n"
                            "@println(p.to_string());\n");
  assert(ok);
}

static void test_program_trait_missing_method_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("trait MyDisplay {\n"
                            "  fun to_string(self): string;\n"
                            "  fun debug(self): string;\n"
                            "}\n"
                            "struct Point { pub var x: f64; }\n"
                            "impl MyDisplay for Point {\n"
                            "  pub fun to_string(self): string = \"Point\";\n"
                            "}\n");
  assert(!ok);
}

static void test_program_trait_extra_method_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "impl Display for Point {\n"
                            "  pub fun to_string(self): string = \"Point\";\n"
                            "  pub fun extra(self): f64 = self.x;\n"
                            "}\n");
  assert(!ok);
}

static void test_program_trait_wrong_signature_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "impl Display for Point {\n"
                            "  pub fun to_string(self): f64 = self.x;\n"
                            "}\n");
  assert(!ok);
}

static void test_program_trait_coherence_duplicate_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "impl Display for Point {\n"
                            "  pub fun to_string(self): string = \"a\";\n"
                            "}\n"
                            "impl Display for Point {\n"
                            "  pub fun to_string(self): string = \"b\";\n"
                            "}\n");
  assert(!ok);
}

static void test_program_trait_supertrait_satisfied(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "struct Money { pub var cents: i64; }\n"
      "impl Eq for Money {\n"
      "  pub fun equals(self, other: Self): bool = self.cents == "
      "other.cents;\n"
      "}\n"
      "impl Ord for Money {\n"
      "  pub fun cmp(self, other: Self): i64 = self.cents - other.cents;\n"
      "}\n"
      "var a = Money { cents: 1 };\n"
      "var b = Money { cents: 2 };\n"
      "@println(a.cmp(b));\n");
  assert(ok);
}

static void test_program_trait_supertrait_missing_fails(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "struct Money { pub var cents: i64; }\n"
      "impl Ord for Money {\n"
      "  pub fun cmp(self, other: Self): i64 = self.cents - other.cents;\n"
      "}\n");
  assert(!ok);
}

static void test_program_trait_unknown_trait_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "impl NotATrait for Point {\n"
                            "  pub fun to_string(self): string = \"Point\";\n"
                            "}\n");
  assert(!ok);
}

static void test_program_trait_self_substitution_in_return_type(void) {
  typchkResetError();
  bool ok =
      typecheckSource("trait Cloneable {\n"
                      "  fun clone(self): Self;\n"
                      "}\n"
                      "struct Point { pub var x: f64; }\n"
                      "impl Cloneable for Point {\n"
                      "  pub fun clone(self): Self = Point { x: self.x };\n"
                      "}\n"
                      "var p = Point { x: 1 };\n"
                      "var p2: Point = p.clone();\n"
                      "@println(p2.x);\n");
  assert(ok);
}

static void test_program_trait_static_method_via_struct_name(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "impl Default for Point {\n"
                            "  pub fun default(): Self = Point { x: 0 };\n"
                            "}\n"
                            "var p: Point = Point.default();\n"
                            "@println(p.x);\n");
  assert(ok);
}

static void test_program_trait_static_method_called_as_instance_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "impl Default for Point {\n"
                            "  pub fun default(): Self = Point { x: 0 };\n"
                            "}\n"
                            "var p = Point { x: 1 };\n"
                            "@println(p.default());\n");
  assert(!ok);
}

static void test_program_equality_requires_eq_for_structs(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "var a = Point { x: 1 };\n"
                            "var b = Point { x: 1 };\n"
                            "@println(a == b);\n");
  assert(!ok);
}

static void test_program_equality_ok_once_eq_implemented(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "struct Point { pub var x: f64; }\n"
      "impl Eq for Point {\n"
      "  pub fun equals(self, other: Self): bool = self.x == other.x;\n"
      "}\n"
      "var a = Point { x: 1 };\n"
      "@println(a == a);\n");
  assert(ok);
}

static void test_program_equality_between_primitives_unaffected(void) {
  // The Eq requirement only applies to structs -- primitives never needed
  // an impl for `==` and still don't.
  typchkResetError();
  bool ok = typecheckSource("@println(1 == 1);\n"
                            "@println(\"a\" == \"a\");\n"
                            "@println(true == false);\n");
  assert(ok);
}

static void test_program_own_trait_impl_on_primitive_ok(void) {
  typchkResetError();
  bool ok = typecheckSource("trait Label { fun label(self): string; }\n"
                            "impl Label for f64 {\n"
                            "  fun label(self): string = \"n\";\n"
                            "}\n"
                            "@println((1.5).label());\n");
  assert(ok);
}

static void test_program_plain_impl_on_primitive_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("impl f64 {\n"
                            "  pub fun double(self): f64 = self * 2;\n"
                            "}\n");
  assert(!ok);
}

// `Trait.method(value, x)` stays the call that was written. The checker only
// records what it resolved.
static void test_trait_qualified_call_keeps_the_written_tree(void) {
  typchkResetError();
  typchkSessionBegin();
  checkStdlibIntoSession();

  int outCount = 0;
  bool hadParseError = false;
  int endLine = 0;
  AstNode **ast = parse("trait Scale { fun scale(self, by: i64): i64; }\n"
                        "struct Box { pub var n: i64; }\n"
                        "impl Scale for Box {\n"
                        "  fun scale(self, by: i64): i64 = self.n * by;\n"
                        "}\n"
                        "let b = Box { n: 2 };\n"
                        "let r = Scale.scale(b, 3);\n",
                        &outCount, &hadParseError, &endLine);
  assert(!hadParseError);
  assert(typchkCheckProgram(ast, outCount));

  CallNode *call = &ast[outCount - 1]->as.varDecl.initializer->as.call;
  assert(call->argCount == 2);
  assert(call->callee->kind == NODE_GET);
  assert(call->callee->as.get.object->kind == NODE_VARIABLE);
  assert(call->args[0]->kind == NODE_VARIABLE);
  assert(call->isTraitCall);

  typchkSessionEnd();
  typchkResetError();
}

static void test_program_trait_alongside_plain_impl(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "struct Counter { pub var count: f64; }\n"
      "impl Counter {\n"
      "  pub fun increment(self): unit { self.count = self.count + 1; }\n"
      "}\n"
      "impl Display for Counter {\n"
      "  pub fun to_string(self): string = \"Counter\";\n"
      "}\n"
      "var c = Counter { count: 0 };\n"
      "c.increment();\n"
      "@println(c.count);\n"
      "@println(c.to_string());\n");
  assert(ok);
}

static void test_program_trait_method_without_pub_is_callable(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "impl Display for Point {\n"
                            "  fun to_string(self): string = \"Point\";\n"
                            "}\n"
                            "var p = Point { x: 1 };\n"
                            "@println(p.to_string());\n");
  assert(ok);
}

static void test_program_self_return_type_in_plain_impl(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Struct {}\n"
                            "impl Struct {\n"
                            "  pub fun new(): Self = Struct {};\n"
                            "}\n"
                            "var s: Struct = Struct.new();\n");
  assert(ok);
}

static void test_program_self_struct_init_in_plain_impl(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Struct {}\n"
                            "impl Struct {\n"
                            "  pub fun new(): Self = Self {};\n"
                            "}\n"
                            "var s: Struct = Struct.new();\n");
  assert(ok);
}

static void test_program_self_as_param_type_in_plain_impl(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "struct Point { pub var x: f64; }\n"
      "impl Point {\n"
      "  pub fun combine(self, other: Self): Self = Self { x: self.x + "
      "other.x };\n"
      "}\n"
      "var a = Point { x: 1 };\n"
      "var b = Point { x: 2 };\n"
      "var c: Point = a.combine(b);\n"
      "@println(c.x);\n");
  assert(ok);
}

static void test_program_self_in_trait_impl_struct_init(void) {
  typchkResetError();
  bool ok = typecheckSource("trait Cloneable {\n"
                            "  fun clone(self): Self;\n"
                            "}\n"
                            "struct Point { pub var x: f64; }\n"
                            "impl Cloneable for Point {\n"
                            "  fun clone(self): Self = Self { x: self.x };\n"
                            "}\n"
                            "var p = Point { x: 5 };\n"
                            "var p2: Point = p.clone();\n"
                            "@println(p2.x);\n");
  assert(ok);
}

static void test_program_self_outside_impl_block_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("fun make(): Self = Self {};\n");
  assert(!ok);
}

static void test_program_self_type_annotation_outside_impl_block_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Point { pub var x: f64; }\n"
                            "let p: Self = Point { x: 1 };\n");
  assert(!ok);
}

static void test_program_self_still_symbolic_in_trait_declaration(void) {
  // Self inside a bare trait declaration (not an impl block) has no
  // concrete type to resolve to yet -- the trait itself still checks
  // fine, since typchkResolveTraitMethods only resolves signatures, it
  // doesn't need Self to be concrete.
  typchkResetError();
  bool ok = typecheckSource("trait Eq2 {\n"
                            "  fun equals(self, other: Self): bool;\n"
                            "}\n");
  assert(ok);
}

static void test_program_self_as_static_method_receiver(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Box { pub var value: f64; }\n"
                            "impl Box {\n"
                            "  pub fun wrap(v: f64): Self = Box { value: v };\n"
                            "  pub fun zero(): Self = Self.wrap(0);\n"
                            "}\n"
                            "var b: Box = Box.zero();\n"
                            "@println(b.value);\n");
  assert(ok);
}

static void test_program_self_as_static_method_receiver_in_trait_impl(void) {
  typchkResetError();
  bool ok = typecheckSource(
      "struct StringBuilder { var string: string; }\n"
      "impl StringBuilder {\n"
      "  pub fun new(init: string): StringBuilder = StringBuilder { "
      "string: init };\n"
      "}\n"
      "impl Default for StringBuilder {\n"
      "  pub fun default(): Self = Self.new(\"\");\n"
      "}\n"
      "var b: StringBuilder = StringBuilder.default();\n");
  assert(ok);
}

static void
test_program_self_as_static_method_receiver_outside_impl_fails(void) {
  typchkResetError();
  bool ok = typecheckSource("struct Box { pub var value: f64; }\n"
                            "fun make(): Box = Self.wrap(0);\n");
  assert(!ok);
}

// Every operator in the table must name a builtin trait that has the method
// the operator calls, taking one argument, or none for a unary operator. The
// builtin traits are declared by the standard library.
static void test_operator_table_matches_builtin_traits(void) {
  typchkSessionBegin();
  checkStdlibIntoSession();

  TypeEnv *env = typchkSessionEnv();
  int count = getOperatorTraitCount();

  for (int i = 0; i < count; i++) {
    const OperatorTrait *entry = &table[i];
    Type *trait = typchkTypeEnvLookupTrait(env, tokenFromCString(entry->trait));
    assert(trait != NULL);

    Type *method =
        typeTraitInstanceMethodLookup(trait, tokenFromCString(entry->method));
    assert(method != NULL);
    assert(method->as.function.paramCount == (entry->isUnary ? 0 : 1));
  }

  typchkSessionEnd();
}

int main(void) {
  test_operator_table_matches_builtin_traits();
  test_scope_declare_and_lookup();
  test_scope_shadowing();
  test_struct_and_function_registries();
  test_resolve_primitives();
  test_resolve_registered_struct();
  test_resolve_unknown_name_errors();
  test_resolve_generic_type_errors();
  test_resolve_function_type();
  test_resolve_function_type_propagates_inner_error();

  test_literals();
  test_binary_arithmetic_and_concat();
  test_binary_plus_mismatch_errors();
  test_binary_arithmetic_requires_f64();
  test_comparisons();
  test_equality_requires_same_type();
  test_ordering_requires_f64();
  test_unary();
  test_not_requires_bool();
  test_negate_requires_f64();
  test_and_or_produce_bool();
  test_and_or_non_bool_operand_errors();
  test_and_or_mismatched_type_errors();
  test_nullish_on_value_that_is_not_an_option_errors();
  test_function_call_checked();
  test_function_call_wrong_arg_type_errors();
  test_function_call_wrong_arity_errors();
  test_native_call_with_a_signature_is_checked();
  test_native_call_without_a_signature_is_unchecked();
  test_generic_array_param_accepts_every_array();
  test_generic_call_fills_params_from_a_lambda();
  test_generic_call_fills_three_params();
  test_generic_call_reports_a_mismatch();
  test_generic_call_leaves_unfilled_params_unknown();
  test_generic_function_as_a_value_is_unknown();
  test_struct_instance_field_and_method_access();
  test_struct_static_method_access();
  test_local_variable_shadows_struct_name_for_get();
  test_struct_unknown_field_errors();
  test_struct_init();
  test_struct_init_wrong_field_type_errors();
  test_self_type();
  test_self_outside_method_errors();
  test_array_literal_and_index();
  test_annotated_literal_is_a_list_or_an_array();
  test_empty_literal_needs_a_type();
  test_array_literal_with_wrong_count_errors();
  test_array_literal_index_past_the_end_errors();
  test_array_heterogeneous_elements_error();
  test_index_non_array_errors();
  test_if_expression();
  test_if_expression_missing_else_with_non_unit_branch_errors();
  test_if_statement_with_unit_branches_is_fine();
  test_block_expression();
  test_function_implicit_return_checked_against_declared_type();
  test_function_wrong_implicit_return_type_errors();
  test_return_statement_checked();
  test_return_wrong_type_errors();
  test_recursive_function();
  test_lambda_with_explicit_types();
  test_lambda_contextual_inference();
  test_lambda_untyped_without_context_errors();
  test_while_loop();
  test_while_condition_not_bool_errors();
  test_for_loop_scopes_its_variable();
  test_var_with_annotation_checks_initializer();
  test_uninitialized_var_with_type_is_fine();
  test_uninitialized_var_without_type_errors();
  test_unresolved_variable_is_presumed_native_not_an_error();
  test_nested_function_and_closure();

  test_struct_private_instance_method_uncallable_from_outside();
  test_struct_private_static_method_uncallable_from_outside();
  test_struct_private_method_callable_from_own_impl_block();
  test_program_fully_typed_struct_and_methods();
  test_program_missing_param_type_fails();
  test_program_missing_return_type_fails();
  test_program_missing_struct_field_type_fails();
  test_program_self_referential_struct();
  test_program_forward_referencing_struct_field();
  test_program_multiple_impl_blocks();
  test_program_impl_before_struct_declaration();
  test_program_mutually_recursive_functions();
  test_program_method_body_type_error_caught();
  test_program_nested_closure_captures_self();

  test_type_alias_chained();
  test_type_alias_cycle_errors();
  test_type_alias_to_struct();
  test_type_alias_used_as_type();
  test_type_alias_wrong_type_errors();
  test_program_correct_generic_calls_write_no_explanation();
  test_program_generic_mismatch_writes_one_explanation();
  test_program_correct_member_values_write_no_explanation();
  test_program_list_item_mismatch_writes_no_explanation();
  test_program_struct_method_mismatch_writes_one_explanation();
  test_program_correct_array_literals_write_no_explanation();
  test_program_array_item_mismatch_writes_no_explanation();
  test_program_correct_plain_values_write_no_explanation();
  test_program_plain_mismatches_write_one_explanation_each();
  test_program_body_falling_off_the_end_errors();
  test_program_return_on_only_one_branch_errors();
  test_program_return_on_both_branches_is_fine();
  test_program_unit_body_needs_no_return();
  test_program_lambda_falling_off_the_end_errors();

  test_program_trait_basic_impl_and_call();
  test_program_trait_missing_method_fails();
  test_program_trait_extra_method_fails();
  test_program_trait_wrong_signature_fails();
  test_program_trait_coherence_duplicate_fails();
  test_program_trait_supertrait_satisfied();
  test_program_trait_supertrait_missing_fails();
  test_program_trait_unknown_trait_fails();
  test_program_trait_self_substitution_in_return_type();
  test_program_trait_static_method_via_struct_name();
  test_program_trait_static_method_called_as_instance_fails();
  test_program_equality_requires_eq_for_structs();
  test_program_equality_ok_once_eq_implemented();
  test_program_equality_between_primitives_unaffected();
  test_program_own_trait_impl_on_primitive_ok();
  test_program_plain_impl_on_primitive_fails();
  test_trait_qualified_call_keeps_the_written_tree();
  test_program_trait_alongside_plain_impl();
  test_program_trait_method_without_pub_is_callable();
  test_program_self_return_type_in_plain_impl();
  test_program_self_struct_init_in_plain_impl();
  test_program_self_as_param_type_in_plain_impl();
  test_program_self_in_trait_impl_struct_init();
  test_program_self_outside_impl_block_fails();
  test_program_self_type_annotation_outside_impl_block_fails();
  test_program_self_still_symbolic_in_trait_declaration();
  test_program_self_as_static_method_receiver();
  test_program_self_as_static_method_receiver_in_trait_impl();
  test_program_self_as_static_method_receiver_outside_impl_fails();

  typesFreeAll();
  astFreeAll();

  return 0;
}
