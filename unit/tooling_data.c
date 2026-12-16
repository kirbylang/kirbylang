#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/ast.h"
#include "../src/compiler.h"
#include "../src/gc.h"
#include "../src/loader.h"
#include "../src/parser.h"
#include "../src/strbuf.h"
#include "../src/unit_bytes.h"
#include "../src/vm.h"

static CompiledUnit *compileNamed(const char *source, const char *name) {
  int count = 0;
  bool hadError = false;
  int endLine = 0;
  AstNode **ast = parse(source, &count, &hadError, &endLine);
  assert(!hadError);

  CompiledUnit *unit = compile(ast, count, endLine, name);
  assert(unit != NULL);

  astFreeAll();
  free(ast);
  return unit;
}

static void freeUnit(CompiledUnit *unit) {
  freeCompiledUnit(unit);
  free(unit);
  compilerSessionEnd();
}

static bool toolingTextIs(const CompiledUnit *unit, int offset, int length,
                          const char *text) {
  return length == (int)strlen(text) &&
         memcmp(unit->toolingStrings.arena + offset, text, (size_t)length) == 0;
}

static void test_a_unit_records_the_file_it_came_from(void) {
  CompiledUnit *unit = compileNamed("fun pay(): unit {}", "shop/till.krb");

  assert(unit->sourceCount == 1);
  assert(toolingTextIs(unit, unit->sources[0].offset, unit->sources[0].length,
                       "shop/till.krb"));
  freeUnit(unit);
}

static bool holds(const StrBuf *bytes, const char *text) {
  int length = (int)strlen(text);

  for (size_t i = 0; i + (size_t)length <= bytes->len; i++) {
    if (memcmp(bytes->data + i, text, (size_t)length) == 0)
      return true;
  }

  return false;
}

static void test_the_file_name_is_not_written_into_built_programs(void) {
  CompiledUnit *unit = compileNamed("fun pay(): unit {}", "shop/till.krb");
  StrBuf bytes;
  sb_init(&bytes);
  unitEncode(unit, &bytes);

  assert(holds(&bytes, "pay"));
  assert(!holds(&bytes, "shop/till.krb"));
  sb_free(&bytes);
  freeUnit(unit);
}

static void test_every_loaded_function_knows_its_file(void) {
  initVM(0, NULL);
  CompiledUnit *unit = compileNamed("fun pay(): unit {}", "till.krb");

  ObjFunction *script = loadUnit(&vm, unit, false);
  pushOnStack(OBJ_VAL(script));
  collectGarbage(vm.gc);

  ObjFunction *pay = NULL;

  for (int i = 0; i < script->chunk.constants.count; i++) {
    if (IS_FUNCTION(script->chunk.constants.values[i]))
      pay = AS_FUNCTION(script->chunk.constants.values[i]);
  }

  assert(pay != NULL);
  assert(strcmp(script->sourcePath->chars, "till.krb") == 0);
  assert(strcmp(pay->sourcePath->chars, "till.krb") == 0);

  popFromStack();
  freeUnit(unit);
  freeVM();
}

int main(void) {
  test_a_unit_records_the_file_it_came_from();
  test_the_file_name_is_not_written_into_built_programs();
  test_every_loaded_function_knows_its_file();

  printf("tooling_data: ok\n");
  return 0;
}
