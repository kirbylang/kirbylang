#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "../src/ast.h"
#include "../src/parser.h"

typedef struct {
  const char *source;
  AstNode **ast;
  int count;
} Program;

static Program parseSource(const char *source) {
  Program program = {.source = source};
  bool hadError = false;
  Span end = {0};

  program.ast = parse(source, 0, &program.count, &hadError, &end);
  assert(!hadError);
  return program;
}

static void freeProgram(Program *program) {
  astFreeAll();
  free(program->ast);
}

// The line and column of a byte position, counted from the source text
static void positionOf(const char *source, int offset, int *line, int *column) {
  *line = 0;
  *column = 0;

  for (int i = 0; i < offset; i++) {
    if (source[i] == '\n') {
      (*line)++;
      *column = 0;
    } else {
      (*column)++;
    }
  }
}

static void assertSpan(const char *source, Span span, const char *text) {
  int length = span.endOffset - span.startOffset;

  if (length != (int)strlen(text) ||
      memcmp(source + span.startOffset, text, (size_t)length) != 0) {
    fprintf(stderr, "Expected the span of\n%s\ngot\n%.*s\n", text, length,
            source + span.startOffset);
    assert(false);
  }

  int line, column;

  assert(span.fileId == 0);
  positionOf(source, span.startOffset, &line, &column);
  assert(span.startLine == line && span.startColumn == column);
  positionOf(source, span.endOffset, &line, &column);
  assert(span.endLine == line && span.endColumn == column);
}

static void assertNode(const Program *program, const AstNode *node,
                       NodeKind kind, const char *text) {
  assert(node->kind == kind);
  assertSpan(program->source, node->span, text);
}

// The expression of the first statement, such as `a + b` in `a + b;`
static AstNode *firstExpression(const Program *program) {
  assert(program->ast[0]->kind == NODE_EXPR_STMT);
  return program->ast[0]->as.exprStmt.expr;
}

static void test_a_literal_covers_its_text(void) {
  Program program = parseSource("  40;\n\"two\nlines\";\ntrue;\n();");

  assertNode(&program, program.ast[0]->as.exprStmt.expr, NODE_LITERAL, "40");
  assertNode(&program, program.ast[1]->as.exprStmt.expr, NODE_LITERAL,
             "\"two\nlines\"");
  assertNode(&program, program.ast[2]->as.exprStmt.expr, NODE_LITERAL, "true");
  assertNode(&program, program.ast[3]->as.exprStmt.expr, NODE_LITERAL, "()");
  freeProgram(&program);
}

static void test_a_variable_covers_its_name(void) {
  Program program = parseSource("\n\ttotal;");

  assertNode(&program, firstExpression(&program), NODE_VARIABLE, "total");
  freeProgram(&program);
}

static void test_a_variable_covers_the_type_arguments_after_it(void) {
  Program program = parseSource("Source::[i64].empty();");
  AstNode *call = firstExpression(&program);

  assertNode(&program, call->as.call.callee->as.get.object, NODE_VARIABLE,
             "Source::[i64]");
  freeProgram(&program);
}

static void test_a_binary_expression_starts_at_its_left_side(void) {
  Program program = parseSource("price *\n  quantity + tax;");
  AstNode *sum = firstExpression(&program);

  assertNode(&program, sum, NODE_BINARY, "price *\n  quantity + tax");
  assertNode(&program, sum->as.binary.left, NODE_BINARY, "price *\n  quantity");
  freeProgram(&program);
}

static void test_a_grouping_covers_its_parentheses(void) {
  Program program = parseSource("(a + b) * c;");
  AstNode *product = firstExpression(&program);

  assertNode(&program, product->as.binary.left, NODE_GROUPING, "(a + b)");
  assertNode(&program, product, NODE_BINARY, "(a + b) * c");
  freeProgram(&program);
}

static void test_a_unary_expression_starts_at_its_operator(void) {
  Program program = parseSource("-\n balance;");

  assertNode(&program, firstExpression(&program), NODE_UNARY, "-\n balance");
  freeProgram(&program);
}

static void test_an_assignment_covers_the_name_and_the_value(void) {
  Program program = parseSource("total = total + 1;");

  assertNode(&program, firstExpression(&program), NODE_ASSIGN,
             "total = total + 1");
  freeProgram(&program);
}

static void test_logical_operators_start_at_their_left_side(void) {
  Program program =
      parseSource("ready and paid;\nlate or lost;\nname ?? \"\";");

  assertNode(&program, program.ast[0]->as.exprStmt.expr, NODE_AND,
             "ready and paid");
  assertNode(&program, program.ast[1]->as.exprStmt.expr, NODE_OR,
             "late or lost");
  assertNode(&program, program.ast[2]->as.exprStmt.expr, NODE_OR_ELSE,
             "name ?? \"\"");
  freeProgram(&program);
}

static void test_a_call_runs_from_the_callee_to_the_closing_paren(void) {
  Program program = parseSource("pay(\n  10,\n  20\n);");

  assertNode(&program, firstExpression(&program), NODE_CALL,
             "pay(\n  10,\n  20\n)");
  freeProgram(&program);
}

static void test_property_reads_and_writes_start_at_the_object(void) {
  Program program = parseSource("order\n  .total;\norder.total = 5;");

  assertNode(&program, program.ast[0]->as.exprStmt.expr, NODE_GET,
             "order\n  .total");
  assertNode(&program, program.ast[1]->as.exprStmt.expr, NODE_SET,
             "order.total = 5");
  freeProgram(&program);
}

static void test_self_covers_the_keyword(void) {
  Program program = parseSource("self.name;");

  assertNode(&program, firstExpression(&program)->as.get.object, NODE_SELF,
             "self");
  freeProgram(&program);
}

static void test_index_reads_and_writes_start_at_the_object(void) {
  Program program = parseSource("prices[0];\nprices[0] = 5;");

  assertNode(&program, program.ast[0]->as.exprStmt.expr, NODE_INDEX_GET,
             "prices[0]");
  assertNode(&program, program.ast[1]->as.exprStmt.expr, NODE_INDEX_SET,
             "prices[0] = 5");
  freeProgram(&program);
}

static void test_an_expression_statement_includes_its_semicolon(void) {
  Program program = parseSource("save() ;");

  assertNode(&program, program.ast[0], NODE_EXPR_STMT, "save() ;");
  freeProgram(&program);
}

static void test_a_declaration_starts_at_let_or_var(void) {
  Program program = parseSource("let price: i64 = 40;\nvar count;");

  assertNode(&program, program.ast[0], NODE_VAR_DECL, "let price: i64 = 40;");
  assertNode(&program, program.ast[1], NODE_VAR_DECL, "var count;");
  freeProgram(&program);
}

static void test_a_block_covers_its_braces(void) {
  Program program = parseSource("{\n  save();\n}\n");

  assertNode(&program, program.ast[0], NODE_BLOCK, "{\n  save();\n}");
  freeProgram(&program);
}

static void test_an_if_covers_both_branches(void) {
  Program program = parseSource("if (paid) ship(); else wait();");

  assertNode(&program, program.ast[0], NODE_IF,
             "if (paid) ship(); else wait()");
  freeProgram(&program);
}

static void test_loops_start_at_their_keyword(void) {
  Program program = parseSource("while (open) { serve(); }\n"
                                "for (var i = 0; i < 3; i = i + 1) count(i);\n"
                                "for (;;) stop();");

  assertNode(&program, program.ast[0], NODE_WHILE, "while (open) { serve(); }");
  assertNode(&program, program.ast[1], NODE_FOR,
             "for (var i = 0; i < 3; i = i + 1) count(i);");
  assertNode(&program, program.ast[2], NODE_FOR, "for (;;) stop();");
  // The missing condition is reported where the `for` is
  assertNode(&program, program.ast[2]->as.for_.condition, NODE_LITERAL, "for");
  freeProgram(&program);
}

static void test_jumps_include_their_semicolon(void) {
  Program program = parseSource("return total;\nbreak;\ncontinue;");

  assertNode(&program, program.ast[0], NODE_RETURN, "return total;");
  assertNode(&program, program.ast[1], NODE_BREAK, "break;");
  assertNode(&program, program.ast[2], NODE_CONTINUE, "continue;");
  freeProgram(&program);
}

static void test_a_function_runs_from_fun_to_the_end_of_its_body(void) {
  Program program = parseSource("fun pay[T](amount: T): unit {\n  log();\n}\n"
                                "fun one(): i64 = 1;\n"
                                "let twice = fun (x) { x };");

  assertNode(&program, program.ast[0], NODE_FUNCTION,
             "fun pay[T](amount: T): unit {\n  log();\n}");
  assertNode(&program, program.ast[1], NODE_FUNCTION, "fun one(): i64 = 1;");
  assertNode(&program, program.ast[2]->as.varDecl.initializer, NODE_FUNCTION,
             "fun (x) { x }");
  freeProgram(&program);
}

static void test_a_struct_covers_its_body(void) {
  Program program = parseSource("struct Order {\n  total: i64;\n}");

  assertNode(&program, program.ast[0], NODE_STRUCT,
             "struct Order {\n  total: i64;\n}");
  freeProgram(&program);
}

static void test_struct_fields_and_enum_variants_have_spans(void) {
  Program program = parseSource("struct Order {\n  pub total: i64;\n}\n"
                                "enum Size {\n  Small = 1,\n  Big(i64),\n}");
  StructNode *order = &program.ast[0]->as.struct_;
  EnumNode *size = &program.ast[1]->as.enum_;

  assertSpan(program.source, order->fields[0].span, "pub total: i64;");
  assertSpan(program.source, size->variants[0].span, "Small = 1");
  assertSpan(program.source, size->variants[1].span, "Big(i64)");
  freeProgram(&program);
}

static void test_a_struct_literal_starts_at_the_struct_name(void) {
  Program program = parseSource("Order { total: 5, id };\n"
                                "Shape::Square { side: 2 };");
  AstNode *order = program.ast[0]->as.exprStmt.expr;
  AstNode *square = program.ast[1]->as.exprStmt.expr;

  assertNode(&program, order, NODE_STRUCT_INIT, "Order { total: 5, id }");
  assertNode(&program, order->as.structInit.fields[1].value, NODE_VARIABLE,
             "id");
  assertNode(&program, square, NODE_STRUCT_INIT, "Shape::Square { side: 2 }");
  assertNode(&program, square->as.structInit.variant, NODE_VARIANT,
             "Shape::Square");
  freeProgram(&program);
}

static void test_an_impl_and_its_methods_have_spans(void) {
  Program program = parseSource("impl Order {\n"
                                "  pub fun total(self): i64 { 5 }\n"
                                "  fun tax(self): i64 = 1;\n"
                                "}");
  AstNode *impl = program.ast[0];

  assertNode(&program, impl, NODE_IMPL,
             "impl Order {\n  pub fun total(self): i64 { 5 }\n"
             "  fun tax(self): i64 = 1;\n}");
  assertSpan(program.source, astFunctionSpan(impl->as.impl.methods[0]),
             "pub fun total(self): i64 { 5 }");
  assertSpan(program.source, astFunctionSpan(impl->as.impl.methods[1]),
             "fun tax(self): i64 = 1;");
  freeProgram(&program);
}

static void test_a_trait_and_its_signatures_have_spans(void) {
  Program program = parseSource("trait Priced {\n  fun price(self): i64;\n}");

  assertNode(&program, program.ast[0], NODE_TRAIT,
             "trait Priced {\n  fun price(self): i64;\n}");
  assertSpan(program.source,
             astFunctionSpan(program.ast[0]->as.trait_.methods[0]),
             "fun price(self): i64;");
  freeProgram(&program);
}

static void test_array_and_tuple_literals_cover_their_brackets(void) {
  Program program = parseSource("[1, 2, 3];\n(1, \"one\");");

  assertNode(&program, program.ast[0]->as.exprStmt.expr, NODE_ARRAY,
             "[1, 2, 3]");
  assertNode(&program, program.ast[1]->as.exprStmt.expr, NODE_TUPLE,
             "(1, \"one\")");
  freeProgram(&program);
}

static void test_written_types_have_spans(void) {
  Program program = parseSource("var a: Map[string, i64];\n"
                                "var b: fun(i64) => bool;\n"
                                "var c: [i64];\n"
                                "var d: [i64; 3];\n"
                                "var e: (i64, bool);");
  AstNode **ast = program.ast;

  assertNode(&program, ast[0]->as.varDecl.declaredType, NODE_TYPE,
             "Map[string, i64]");
  assertNode(&program, ast[1]->as.varDecl.declaredType, NODE_TYPE_FUNCTION,
             "fun(i64) => bool");
  assertNode(&program, ast[2]->as.varDecl.declaredType, NODE_TYPE_LIST,
             "[i64]");
  assertNode(&program, ast[3]->as.varDecl.declaredType, NODE_TYPE_ARRAY,
             "[i64; 3]");
  assertNode(&program, ast[4]->as.varDecl.declaredType, NODE_TYPE_TUPLE,
             "(i64, bool)");
  freeProgram(&program);
}

static void test_a_type_alias_covers_the_declaration(void) {
  Program program = parseSource("type Id = i64;");

  assertNode(&program, program.ast[0], NODE_TYPE_ALIAS, "type Id = i64;");
  freeProgram(&program);
}

static void test_an_interpolated_string_covers_the_whole_string(void) {
  Program program = parseSource("$\"Total: {sum} euros\";\n$\"{{}}\";");
  AstNode *string = firstExpression(&program);

  assertNode(&program, string, NODE_INTERP_STRING, "$\"Total: {sum} euros\"");
  // A part of text covers the text without its delimiters
  assertNode(&program, string->as.interpString.parts[0].expr, NODE_LITERAL,
             "Total: ");
  assertNode(&program, string->as.interpString.parts[2].expr, NODE_LITERAL,
             " euros");
  assertNode(&program, program.ast[1]->as.exprStmt.expr, NODE_LITERAL,
             "$\"{{}}\"");
  freeProgram(&program);
}

static void test_a_cast_starts_at_the_value(void) {
  Program program = parseSource("total as u8;");

  assertNode(&program, firstExpression(&program), NODE_CAST, "total as u8");
  freeProgram(&program);
}

static void test_an_enum_and_a_variant_have_spans(void) {
  Program program = parseSource("enum Color {\n  Red,\n}\nColor::Red;");

  assertNode(&program, program.ast[0], NODE_ENUM, "enum Color {\n  Red,\n}");
  assertNode(&program, program.ast[1]->as.exprStmt.expr, NODE_VARIANT,
             "Color::Red");
  freeProgram(&program);
}

static void test_patterns_cover_what_they_match(void) {
  Program program = parseSource("let (a, _) = pair;\n"
                                "let [first, ..] = list;\n"
                                "let Point { x, y: z } = point;");
  AstNode *tuple = program.ast[0]->as.patternDecl.pattern;
  AstNode *array = program.ast[1]->as.patternDecl.pattern;
  AstNode *point = program.ast[2]->as.patternDecl.pattern;

  assertNode(&program, program.ast[0], NODE_PATTERN_DECL, "let (a, _) = pair;");
  assertNode(&program, tuple, NODE_PATTERN_TUPLE, "(a, _)");
  assertNode(&program, tuple->as.patternTuple.items[0], NODE_PATTERN_NAME, "a");
  assertNode(&program, tuple->as.patternTuple.items[1], NODE_PATTERN_WILDCARD,
             "_");
  assertNode(&program, array, NODE_PATTERN_ARRAY, "[first, ..]");
  assertNode(&program, program.ast[2], NODE_PATTERN_DECL,
             "let Point { x, y: z } = point;");
  assertNode(&program, point, NODE_PATTERN_STRUCT, "Point { x, y: z }");
  assertNode(&program, point->as.patternStruct.fields[0].pattern,
             NODE_PATTERN_NAME, "x");
  freeProgram(&program);
}

static void test_a_match_and_its_arm_patterns_have_spans(void) {
  Program program = parseSource("match (shape) {\n"
                                "  Shape::Circle(-1) => a,\n"
                                "  Shape::Rect { width } => b,\n"
                                "  Shape::Empty => c,\n"
                                "}");
  AstNode *match = program.ast[0];
  MatchArmNode *arms = match->as.match_.arms;
  AstNode *circle = arms[0].pattern;

  assertNode(&program, match, NODE_MATCH,
             "match (shape) {\n  Shape::Circle(-1) => a,\n"
             "  Shape::Rect { width } => b,\n  Shape::Empty => c,\n}");
  assertNode(&program, circle, NODE_PATTERN_VARIANT, "Shape::Circle(-1)");
  assertNode(&program, circle->as.patternVariant.variant, NODE_VARIANT,
             "Shape::Circle");
  assertNode(&program, circle->as.patternVariant.items[0], NODE_PATTERN_LITERAL,
             "-1");
  assertNode(&program, arms[1].pattern, NODE_PATTERN_VARIANT,
             "Shape::Rect { width }");
  assertNode(&program, arms[1].pattern->as.patternVariant.items[0],
             NODE_PATTERN_NAME, "width");
  assertNode(&program, arms[2].pattern, NODE_PATTERN_VARIANT, "Shape::Empty");
  freeProgram(&program);
}

int main(void) {
  test_a_literal_covers_its_text();
  test_a_variable_covers_its_name();
  test_a_variable_covers_the_type_arguments_after_it();
  test_a_binary_expression_starts_at_its_left_side();
  test_a_grouping_covers_its_parentheses();
  test_a_unary_expression_starts_at_its_operator();
  test_an_assignment_covers_the_name_and_the_value();
  test_logical_operators_start_at_their_left_side();
  test_a_call_runs_from_the_callee_to_the_closing_paren();
  test_property_reads_and_writes_start_at_the_object();
  test_self_covers_the_keyword();
  test_index_reads_and_writes_start_at_the_object();
  test_an_expression_statement_includes_its_semicolon();
  test_a_declaration_starts_at_let_or_var();
  test_a_block_covers_its_braces();
  test_an_if_covers_both_branches();
  test_loops_start_at_their_keyword();
  test_jumps_include_their_semicolon();
  test_a_function_runs_from_fun_to_the_end_of_its_body();
  test_a_struct_covers_its_body();
  test_struct_fields_and_enum_variants_have_spans();
  test_a_struct_literal_starts_at_the_struct_name();
  test_an_impl_and_its_methods_have_spans();
  test_a_trait_and_its_signatures_have_spans();
  test_array_and_tuple_literals_cover_their_brackets();
  test_written_types_have_spans();
  test_a_type_alias_covers_the_declaration();
  test_an_interpolated_string_covers_the_whole_string();
  test_a_cast_starts_at_the_value();
  test_an_enum_and_a_variant_have_spans();
  test_patterns_cover_what_they_match();
  test_a_match_and_its_arm_patterns_have_spans();
  return 0;
}
