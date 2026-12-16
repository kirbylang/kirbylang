#include <assert.h>
#include <getopt.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/lexer.h"
#include "../src/scanner.h"
#include "../src/token.h"
#include "../src/token_stream.h"

static void assert_token_types(const char *source, TokenType *expected,
                               int expectedCount) {
  TokenStream tokens = lex(source);

  assert(tokens.count == expectedCount);

  for (int i = 0; i < tokens.count; i++) {
    assert(tsAdvance(&tokens).type == expected[i]);
  }

  tsFree(&tokens);
}

/**
 * Builds `levels` interpolated strings, each nested in the previous one's
 * placeholder: `$"{$"{x}"}"` for 2 levels.
 */
static char *nested_interp_source(int levels) {
  char *source = malloc((size_t)levels * 5 + 2);
  char *p = source;

  for (int i = 0; i < levels; i++)
    p += sprintf(p, "$\"{");

  *p++ = 'x';

  for (int i = 0; i < levels; i++)
    p += sprintf(p, "}\"");

  *p = '\0';
  return source;
}

typedef struct {
  int line;
  int column;
} Position;

static void assert_token_positions(const char *source, const Position *expected,
                                   int expectedCount) {
  TokenStream tokens = lex(source);

  assert(tokens.count == expectedCount);

  for (int i = 0; i < tokens.count; i++) {
    Token token = tsAdvance(&tokens);

    assert(token.line == expected[i].line);
    assert(token.column == expected[i].column);
  }

  tsFree(&tokens);
}

static void test_each_token_starts_at_a_line_and_column(void) {
  // let, price, =, 40, ;, then total on the next line after a tab
  Position expected[] = {{0, 0},  {0, 4}, {0, 10}, {0, 12},
                         {0, 14}, {1, 1}, {1, 6}};

  assert_token_positions("let price = 40;\n\ttotal", expected, 7);
}

static void test_a_string_over_several_lines_starts_on_its_first_line(void) {
  // "note", +, then the end of the file
  Position expected[] = {{0, 2}, {2, 7}, {2, 8}};

  assert_token_positions("  \"one\ntwo\nthree\" +", expected, 3);
}

static void test_the_text_after_a_placeholder_can_span_lines(void) {
  // $"a{ , x, }b<newline>{ , y, }"
  Position expected[] = {{0, 0}, {0, 4}, {0, 5}, {1, 2}, {1, 3}, {1, 5}};

  assert_token_positions("$\"a{x}b\nc{y}\"", expected, 6);
}

static void test_comments_do_not_shift_the_next_column(void) {
  Position expected[] = {{1, 2}, {1, 3}};

  assert_token_positions("// total\n  x", expected, 2);
}

static void test_a_token_is_no_bigger_with_a_column(void) {
  assert(sizeof(Token) == 24);
}

int main(void) {
  test_each_token_starts_at_a_line_and_column();
  test_a_string_over_several_lines_starts_on_its_first_line();
  test_the_text_after_a_placeholder_can_span_lines();
  test_comments_do_not_shift_the_next_column();
  test_a_token_is_no_bigger_with_a_column();

  TokenType bracketExpected[] = {
      TOKEN_LEFT_BRACKET,
      TOKEN_RIGHT_BRACKET,
      TOKEN_SEMICOLON,
      TOKEN_EOF,
  };

  assert_token_types(
      "[];", bracketExpected,
      (int)(sizeof(bracketExpected) / sizeof(bracketExpected[0])));

  TokenType traitExpected[] = {
      TOKEN_TRAIT,
      TOKEN_TRUE,
      TOKEN_IDENTIFIER,
      TOKEN_EOF,
  };

  assert_token_types("trait true trapdoor", traitExpected,
                     (int)(sizeof(traitExpected) / sizeof(traitExpected[0])));

  TokenType nativeRefExpected[] = {
      TOKEN_IDENTIFIER, TOKEN_LEFT_PAREN, TOKEN_RIGHT_PAREN,
      TOKEN_SEMICOLON,  TOKEN_EOF,
  };

  assert_token_types(
      "@str_len();", nativeRefExpected,
      (int)(sizeof(nativeRefExpected) / sizeof(nativeRefExpected[0])));

  TokenType numberExpected[] = {
      TOKEN_NUMBER,
      TOKEN_EOF,
  };

  assert_token_types("123", numberExpected,
                     (int)(sizeof(numberExpected) / sizeof(numberExpected[0])));

  // A complete f64/F64 suffix is part of the number literal.
  TokenType numberF64Expected[] = {
      TOKEN_NUMBER_SUFFIXED,
      TOKEN_EOF,
  };

  assert_token_types(
      "123f64", numberF64Expected,
      (int)(sizeof(numberF64Expected) / sizeof(numberF64Expected[0])));
  assert_token_types(
      "456F64", numberF64Expected,
      (int)(sizeof(numberF64Expected) / sizeof(numberF64Expected[0])));
  assert_token_types(
      "1.5f64", numberF64Expected,
      (int)(sizeof(numberF64Expected) / sizeof(numberF64Expected[0])));

  assert_token_types(
      "12u8", numberF64Expected,
      (int)(sizeof(numberF64Expected) / sizeof(numberF64Expected[0])));
  assert_token_types(
      "12U8", numberF64Expected,
      (int)(sizeof(numberF64Expected) / sizeof(numberF64Expected[0])));

  // A partial suffix is not consumed, so it scans as a number followed
  // by an identifier, which the parser rejects.
  TokenType numberPartialSuffixExpected[] = {
      TOKEN_NUMBER,
      TOKEN_IDENTIFIER,
      TOKEN_EOF,
  };

  assert_token_types("123f", numberPartialSuffixExpected,
                     (int)(sizeof(numberPartialSuffixExpected) /
                           sizeof(numberPartialSuffixExpected[0])));
  assert_token_types("123f6", numberPartialSuffixExpected,
                     (int)(sizeof(numberPartialSuffixExpected) /
                           sizeof(numberPartialSuffixExpected[0])));

  TokenType bareAtExpected[] = {
      TOKEN_ERROR,
      TOKEN_EOF,
  };

  assert_token_types("@", bareAtExpected,
                     (int)(sizeof(bareAtExpected) / sizeof(bareAtExpected[0])));

  TokenType interpNoPlaceholderExpected[] = {
      TOKEN_INTERP_STRING,
      TOKEN_EOF,
  };

  assert_token_types("$\"plain\"", interpNoPlaceholderExpected,
                     (int)(sizeof(interpNoPlaceholderExpected) /
                           sizeof(interpNoPlaceholderExpected[0])));

  TokenType interpExpected[] = {
      TOKEN_INTERP_START,  // $"a {
      TOKEN_IDENTIFIER,    // x
      TOKEN_INTERP_MIDDLE, // } b {
      TOKEN_IDENTIFIER,    // y
      TOKEN_INTERP_END,    // } c"
      TOKEN_EOF,
  };

  assert_token_types("$\"a {x} b {y} c\"", interpExpected,
                     (int)(sizeof(interpExpected) / sizeof(interpExpected[0])));

  TokenType interpBracesExpected[] = {
      TOKEN_INTERP_START, // $"
      TOKEN_IDENTIFIER,   // P
      TOKEN_LEFT_BRACE,   // {
      TOKEN_IDENTIFIER,   // x
      TOKEN_COLON,        // :
      TOKEN_NUMBER,       // 1
      TOKEN_RIGHT_BRACE,  // }
      TOKEN_INTERP_END,   // }"
      TOKEN_EOF,
  };

  assert_token_types(
      "$\"{P { x: 1 }}\"", interpBracesExpected,
      (int)(sizeof(interpBracesExpected) / sizeof(interpBracesExpected[0])));

  TokenType interpNestedExpected[] = {
      TOKEN_INTERP_START, // $"a{
      TOKEN_INTERP_START, // $"b{
      TOKEN_IDENTIFIER,   // c
      TOKEN_INTERP_END,   // }"
      TOKEN_INTERP_END,   // }d"
      TOKEN_EOF,
  };

  assert_token_types(
      "$\"a{$\"b{c}\"}d\"", interpNestedExpected,
      (int)(sizeof(interpNestedExpected) / sizeof(interpNestedExpected[0])));

  TokenType interpEscapedBraceExpected[] = {
      TOKEN_INTERP_STRING,
      TOKEN_EOF,
  };

  assert_token_types("$\"\\{x\\}\"", interpEscapedBraceExpected,
                     (int)(sizeof(interpEscapedBraceExpected) /
                           sizeof(interpEscapedBraceExpected[0])));

  TokenType interpDoubledBracesExpected[] = {
      TOKEN_INTERP_STRING, // $"{{x}}" -- literal braces, no placeholder
      TOKEN_EOF,
  };

  assert_token_types("$\"{{x}}\"", interpDoubledBracesExpected,
                     (int)(sizeof(interpDoubledBracesExpected) /
                           sizeof(interpDoubledBracesExpected[0])));

  TokenType interpBracesAroundPlaceholderExpected[] = {
      TOKEN_INTERP_START, // $"{{{
      TOKEN_IDENTIFIER,   // x
      TOKEN_INTERP_END,   // }}}"
      TOKEN_EOF,
  };

  assert_token_types("$\"{{{x}}}\"", interpBracesAroundPlaceholderExpected,
                     (int)(sizeof(interpBracesAroundPlaceholderExpected) /
                           sizeof(interpBracesAroundPlaceholderExpected[0])));

  TokenType loneDollarExpected[] = {
      TOKEN_ERROR,
      TOKEN_IDENTIFIER,
      TOKEN_EOF,
  };

  assert_token_types(
      "$x", loneDollarExpected,
      (int)(sizeof(loneDollarExpected) / sizeof(loneDollarExpected[0])));

  TokenType interpNestedManyPlaceholdersExpected[] = {
      TOKEN_INTERP_START,  // $"a{
      TOKEN_INTERP_START,  // $"b{
      TOKEN_IDENTIFIER,    // c
      TOKEN_INTERP_MIDDLE, // }d{
      TOKEN_IDENTIFIER,    // e
      TOKEN_INTERP_END,    // }f"
      TOKEN_INTERP_MIDDLE, // }g{
      TOKEN_IDENTIFIER,    // h
      TOKEN_INTERP_END,    // }i"
      TOKEN_EOF,
  };

  assert_token_types("$\"a{$\"b{c}d{e}f\"}g{h}i\"",
                     interpNestedManyPlaceholdersExpected,
                     (int)(sizeof(interpNestedManyPlaceholdersExpected) /
                           sizeof(interpNestedManyPlaceholdersExpected[0])));

  TokenType interpNestedInsideBracesExpected[] = {
      TOKEN_INTERP_START, // $"{
      TOKEN_LEFT_BRACE,   // {
      TOKEN_INTERP_START, // $"{
      TOKEN_IDENTIFIER,   // x
      TOKEN_INTERP_END,   // }"
      TOKEN_RIGHT_BRACE,  // }
      TOKEN_INTERP_END,   // }"
      TOKEN_EOF,
  };

  assert_token_types("$\"{ { $\"{x}\" } }\"", interpNestedInsideBracesExpected,
                     (int)(sizeof(interpNestedInsideBracesExpected) /
                           sizeof(interpNestedInsideBracesExpected[0])));

  // Nesting up to the limit scans cleanly.
  {
    char *source = nested_interp_source(MAX_INTERP_DEPTH);
    TokenStream tokens = lex(source);

    assert(tokens.count == MAX_INTERP_DEPTH * 2 + 2);

    for (int i = 0; i < MAX_INTERP_DEPTH; i++)
      assert(tsAdvance(&tokens).type == TOKEN_INTERP_START);

    assert(tsAdvance(&tokens).type == TOKEN_IDENTIFIER);

    for (int i = 0; i < MAX_INTERP_DEPTH; i++)
      assert(tsAdvance(&tokens).type == TOKEN_INTERP_END);

    assert(tsAdvance(&tokens).type == TOKEN_EOF);

    tsFree(&tokens);
    free(source);
  }

  // One level past the limit is an error at the innermost string.
  {
    char *source = nested_interp_source(MAX_INTERP_DEPTH + 1);
    TokenStream tokens = lex(source);

    for (int i = 0; i < MAX_INTERP_DEPTH; i++)
      assert(tsAdvance(&tokens).type == TOKEN_INTERP_START);

    Token error = tsAdvance(&tokens);
    assert(error.type == TOKEN_ERROR);
    assert(tokenTextEquals(&error, "Interpolated strings nested too deeply."));

    tsFree(&tokens);
    free(source);
  }

  return 0;
}
