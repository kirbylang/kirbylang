#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/ast.h"
#include "../src/compiler.h"
#include "../src/gc.h"
#include "../src/loader.h"
#include "../src/opcode.h"
#include "../src/parser.h"
#include "../src/strbuf.h"
#include "../src/unit_bytes.h"
#include "../src/vm.h"

static CompiledUnit *compileNamed(const char *source, const char *name) {
  int count = 0;
  bool hadError = false;
  Span end = {0};
  AstNode **ast = parse(source, 0, &count, &hadError, &end);
  assert(!hadError);

  CompiledUnit *unit = compile(ast, count, end, name);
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

static void test_the_file_name_is_written_into_built_programs(void) {
  CompiledUnit *unit = compileNamed("fun pay(): unit {}", "shop/till.krb");
  StrBuf bytes;
  sb_init(&bytes);
  unitEncode(unit, &bytes);

  assert(holds(&bytes, "pay"));
  assert(holds(&bytes, "shop/till.krb"));
  sb_free(&bytes);
  freeUnit(unit);
}

static void test_variable_names_are_not_written_into_built_programs(void) {
  CompiledUnit *unit = compileNamed(
      "fun till(): unit { let takings = 1; fun count(): i64 { takings } }",
      "a");
  StrBuf bytes;
  sb_init(&bytes);
  unitEncode(unit, &bytes);

  assert(!holds(&bytes, "takings"));
  sb_free(&bytes);
  freeUnit(unit);
}

static void test_every_loaded_function_knows_its_file(void) {
  initVM(0, NULL);
  vm.keepToolingData = true;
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

static bool textIs(const CompiledUnit *unit, int offset, int length,
                   const char *text) {
  return length == (int)strlen(text) &&
         memcmp(unit->strings.arena + offset, text, (size_t)length) == 0;
}

// The compiled function with `name`
static const CompiledFn *functionNamed(const CompiledUnit *unit,
                                       const char *name) {
  for (int i = 1; i < unit->functionCount; i++) {
    const CompiledFn *fn = &unit->functions[i];

    if (textIs(unit, fn->nameOffset, fn->nameLength, name))
      return fn;
  }

  assert(false && "no function with that name");
  return NULL;
}

typedef struct {
  const char *name;
  int slot;
  int startPc;
  int endPc;
} Variable;

// The function records exactly these variables, in the order they got a value
static void assertVariables(const CompiledUnit *unit, const CompiledFn *fn,
                            const Variable *expected, int count) {
  assert(fn->localCount == count);

  for (int i = 0; i < count; i++) {
    const CompiledLocal *local = &fn->locals[i];

    assert(toolingTextIs(unit, local->nameOffset, local->nameLength,
                         expected[i].name));
    assert(local->slot == expected[i].slot);
    assert(local->startPc == expected[i].startPc);
    assert(local->endPc == expected[i].endPc);
  }
}

static void test_parameters_have_a_value_from_the_first_instruction(void) {
  CompiledUnit *unit =
      compileNamed("fun add(price: i64, tax: i64): i64 { price + tax }", "a");
  const CompiledFn *add = functionNamed(unit, "add");
  Variable expected[] = {{"price", 1, 0, add->codeCount},
                         {"tax", 2, 0, add->codeCount}};

  assertVariables(unit, add, expected, 2);
  freeUnit(unit);
}

static void test_a_variable_starts_after_its_initializer(void) {
  // 0: OP_CONSTANT, 2: OP_UNIT, 3: OP_RETURN
  CompiledUnit *unit =
      compileNamed("fun till(): unit { let price = 40; }", "a");
  Variable expected[] = {{"price", 1, 2, 4}};

  assertVariables(unit, functionNamed(unit, "till"), expected, 1);
  freeUnit(unit);
}

static void test_two_blocks_can_reuse_a_slot(void) {
  // 0: OP_CONSTANT, 2: OP_POP, 3: OP_CONSTANT, 5: OP_POP
  CompiledUnit *unit = compileNamed(
      "fun till(): unit { { let apples = 1; } { let pears = 2; } return; }",
      "a");
  Variable expected[] = {{"apples", 1, 2, 3}, {"pears", 1, 5, 6}};

  assertVariables(unit, functionNamed(unit, "till"), expected, 2);
  freeUnit(unit);
}

static void test_break_does_not_end_a_variable(void) {
  CompiledUnit *unit = compileNamed(
      "fun till(): unit { while (true) { let coin = 1; break; } }", "a");
  const CompiledFn *till = functionNamed(unit, "till");

  assert(till->localCount == 1);
  // Past the pop of `break` and the pop at the closing brace
  assert(till->code[till->locals[0].endPc - 1] == OP_POP);
  assert(till->code[till->locals[0].startPc] == OP_POP);
  assert(till->locals[0].endPc > till->locals[0].startPc + 2);
  freeUnit(unit);
}

static void test_a_local_function_starts_after_its_closure_is_built(void) {
  // 0: OP_CONSTANT, 2: OP_CLOSURE with one captured variable, 6: OP_UNIT
  CompiledUnit *unit = compileNamed("fun till(): unit {\n"
                                    "  let total = 1;\n"
                                    "  fun report(): i64 { total }\n"
                                    "}",
                                    "a");
  Variable expected[] = {{"total", 1, 2, 8}, {"report", 2, 6, 8}};

  assertVariables(unit, functionNamed(unit, "till"), expected, 2);
  freeUnit(unit);
}

static void test_self_is_a_variable_of_a_method(void) {
  CompiledUnit *unit = compileNamed("struct Till {}\n"
                                    "impl Till { fun open(self): unit {} }",
                                    "a");
  const CompiledFn *open = functionNamed(unit, "open");
  Variable expected[] = {{"self", 0, 0, open->codeCount}};

  assertVariables(unit, open, expected, 1);
  freeUnit(unit);
}

static void test_values_the_compiler_holds_for_itself_are_not_variables(void) {
  CompiledUnit *unit = compileNamed(
      "fun till(): unit { match (1) { n => { let (a, b) = (n, 2); } } }", "a");
  const CompiledFn *till = functionNamed(unit, "till");

  assert(till->localCount == 3);
  assert(toolingTextIs(unit, till->locals[0].nameOffset,
                       till->locals[0].nameLength, "n"));
  assert(toolingTextIs(unit, till->locals[1].nameOffset,
                       till->locals[1].nameLength, "a"));
  assert(toolingTextIs(unit, till->locals[2].nameOffset,
                       till->locals[2].nameLength, "b"));
  freeUnit(unit);
}

static void test_a_variable_in_a_block_expression_has_its_real_slot(void) {
  CompiledUnit *unit = compileNamed(
      "fun till(): unit { let a = 1; let r = 1 + 2 * { let b = 5; b + a }; }",
      "a");
  const CompiledFn *till = functionNamed(unit, "till");

  assert(till->localCount == 3);

  // `b` sits above `a` and the two operands of the unfinished sum
  const CompiledLocal *b = &till->locals[1];
  assert(toolingTextIs(unit, b->nameOffset, b->nameLength, "b"));
  assert(b->slot == 4);
  assert(till->code[b->startPc] == OP_GET_LOCAL);
  assert(till->code[b->startPc + 1] == b->slot);
  assert(till->code[b->endPc - 2] == OP_CLOSE_BLOCK_EXPR);
  freeUnit(unit);
}

static void test_captured_variables_are_named(void) {
  CompiledUnit *unit = compileNamed("fun till(): unit {\n"
                                    "  let total = 1;\n"
                                    "  fun outer(): unit {\n"
                                    "    fun inner(): i64 { total }\n"
                                    "  }\n"
                                    "}",
                                    "a");
  const CompiledFn *outer = functionNamed(unit, "outer");
  const CompiledFn *inner = functionNamed(unit, "inner");

  assert(outer->upvalueDescCount == outer->upvalueCount);
  assert(outer->upvalueDescCount == 1 && inner->upvalueDescCount == 1);
  assert(outer->upvalues[0].isLocal && !inner->upvalues[0].isLocal);
  assert(toolingTextIs(unit, outer->upvalues[0].nameOffset,
                       outer->upvalues[0].nameLength, "total"));
  assert(toolingTextIs(unit, inner->upvalues[0].nameOffset,
                       inner->upvalues[0].nameLength, "total"));
  freeUnit(unit);
}

// A function with a parameter, a captured variable and a local of its own
static const char *TILL = "fun till(float: i64): unit {\n"
                          "  let count = fun (): i64 {\n"
                          "    float\n"
                          "  };\n"
                          "}";

static ObjFunction *loadedFunction(const ObjFunction *script,
                                   const char *name) {
  for (int i = 0; i < script->chunk.constants.count; i++) {
    Value constant = script->chunk.constants.values[i];

    if (IS_FUNCTION(constant) && AS_FUNCTION(constant)->name != NULL &&
        strcmp(AS_FUNCTION(constant)->name->chars, name) == 0)
      return AS_FUNCTION(constant);
  }

  assert(!"function not found");
  return NULL;
}

static void test_a_normal_run_knows_where_code_is_but_no_variable_names(void) {
  initVM(0, NULL);
  CompiledUnit *unit = compileNamed(TILL, "till.krb");

  ObjFunction *script = loadUnit(&vm, unit, false);
  ObjFunction *till = loadedFunction(script, "till");

  assert(strcmp(till->sourcePath->chars, "till.krb") == 0);
  assert(till->localCount == 0);
  assert(till->upvalueNames == NULL);
  assert(chunkSpan(&till->chunk, 0).startLine == 1);
  assert(chunkSpan(&till->chunk, 0).startColumn == 14);

  freeUnit(unit);
  freeVM();
}

static void test_a_tool_can_ask_for_variable_names(void) {
  initVM(0, NULL);
  vm.keepToolingData = true;
  CompiledUnit *unit = compileNamed(TILL, "till.krb");

  ObjFunction *script = loadUnit(&vm, unit, false);
  pushOnStack(OBJ_VAL(script));
  collectGarbage(vm.gc);

  ObjFunction *till = loadedFunction(script, "till");
  ObjFunction *count = NULL;

  for (int i = 0; i < till->chunk.constants.count; i++) {
    if (IS_FUNCTION(till->chunk.constants.values[i]))
      count = AS_FUNCTION(till->chunk.constants.values[i]);
  }

  assert(till->localCount == 2);
  assert(strcmp(till->locals[0].name->chars, "float") == 0);
  assert(till->locals[0].slot == 1);
  assert(till->locals[0].startPc == 0);
  assert(till->locals[0].endPc == till->chunk.count);
  assert(strcmp(till->locals[1].name->chars, "count") == 0);

  assert(count != NULL && count->upvalueCount == 1);
  assert(strcmp(count->upvalueNames[0]->chars, "float") == 0);

  assert(chunkSpan(&till->chunk, 0).startLine == 1);
  assert(chunkSpan(&till->chunk, 0).startColumn == 14);

  popFromStack();
  freeUnit(unit);
  freeVM();
}

// The bytecode position of the first `opcode` in `function`
static int positionOf(const CompiledFn *function, uint8_t opcode) {
  for (int i = 0; i < function->codeCount; i++) {
    if (function->code[i] == opcode)
      return i;
  }

  assert(!"opcode not found");
  return -1;
}

static void test_an_instruction_knows_where_its_code_starts_and_ends(void) {
  CompiledUnit *unit =
      compileNamed("fun total(a: i64): i64 {\n  a +\n    2\n}", "a");
  CompiledFn *total = cuGetFnByIndex(unit, 1);

  Span add = spanTableFind(&total->spans, positionOf(total, OP_ADD));

  assert(add.startLine == 1 && add.startColumn == 2);
  assert(add.endLine == 2 && add.endColumn == 5);
  freeUnit(unit);
}

static void test_a_method_call_points_at_the_method_name(void) {
  CompiledUnit *unit = compileNamed("struct Till {}\n"
                                    "impl Till { fun ring(self): unit {} }\n"
                                    "fun sell(till: Till): unit {\n"
                                    "  till\n"
                                    "    .ring();\n"
                                    "}",
                                    "a");
  CompiledFn *sell = NULL;

  for (int i = 0; i < unit->functionCount; i++) {
    CompiledFn *function = cuGetFnByIndex(unit, i);

    for (int j = 0; j < function->codeCount; j++) {
      if (function->code[j] == OP_INVOKE)
        sell = function;
    }
  }

  assert(sell != NULL);
  Span call = spanTableFind(&sell->spans, positionOf(sell, OP_INVOKE));

  assert(call.startLine == 4 && call.startColumn == 5);
  freeUnit(unit);
}

static void test_a_new_entry_starts_only_when_the_place_changes(void) {
  CompiledUnit *unit = compileNamed("fun pay(): unit {\n  1;\n}", "a");
  CompiledFn *pay = cuGetFnByIndex(unit, 1);
  const SpanTable *spans = &pay->spans;

  assert(spans->count > 1 && spans->count < pay->codeCount);
  assert(spans->entries[0].pc == 0);

  for (int i = 1; i < spans->count; i++) {
    assert(spans->entries[i].pc > spans->entries[i - 1].pc);
    assert(memcmp(&spans->entries[i].span, &spans->entries[i - 1].span,
                  sizeof(Span)) != 0);
  }

  freeUnit(unit);
}

int main(void) {
  test_a_unit_records_the_file_it_came_from();
  test_the_file_name_is_written_into_built_programs();
  test_variable_names_are_not_written_into_built_programs();
  test_every_loaded_function_knows_its_file();
  test_a_normal_run_knows_where_code_is_but_no_variable_names();
  test_a_tool_can_ask_for_variable_names();

  test_an_instruction_knows_where_its_code_starts_and_ends();
  test_a_method_call_points_at_the_method_name();
  test_a_new_entry_starts_only_when_the_place_changes();

  test_parameters_have_a_value_from_the_first_instruction();
  test_a_variable_starts_after_its_initializer();
  test_two_blocks_can_reuse_a_slot();
  test_break_does_not_end_a_variable();
  test_a_local_function_starts_after_its_closure_is_built();
  test_self_is_a_variable_of_a_method();
  test_values_the_compiler_holds_for_itself_are_not_variables();
  test_a_variable_in_a_block_expression_has_its_real_slot();
  test_captured_variables_are_named();

  printf("tooling_data: ok\n");
  return 0;
}
