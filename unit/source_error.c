#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/error_position.h"
#include "../src/source_error.h"
#include "../src/span.h"
#include "../src/token.h"

typedef struct {
  int count;
  char path[64];
  int startLine, startColumn, endLine, endColumn;
  char lexeme[64];
  bool atEnd;
  char message[128];
  char text[256];
} Received;

static void receive(const SourceError *sourceError, void *data) {
  Received *received = data;
  received->count++;

  snprintf(received->path, sizeof received->path, "%s",
           sourceError->path == NULL ? "(none)" : sourceError->path);
  received->startLine = sourceError->startLine;
  received->startColumn = sourceError->startColumn;
  received->endLine = sourceError->endLine;
  received->endColumn = sourceError->endColumn;
  if (sourceError->lexeme == NULL) {
    snprintf(received->lexeme, sizeof received->lexeme, "(none)");
  } else {
    snprintf(received->lexeme, sizeof received->lexeme, "%.*s",
             sourceError->lexemeLength, sourceError->lexeme);
  }
  received->atEnd = sourceError->atEnd;
  snprintf(received->message, sizeof received->message, "%s",
           sourceError->message);

  StrBuf line;
  sb_init(&line);
  sourceErrorFormat(&line, sourceError);
  snprintf(received->text, sizeof received->text, "%.*s", (int)line.len,
           line.data);
  sb_free(&line);
}

static Received collect(void (*report)(void)) {
  Received received = {0};
  errorSetSourceName("shop/till.krb");
  sourceErrorSetSink(receive, &received);
  report();
  sourceErrorSetSink(NULL, NULL);
  return received;
}

static Token token(TokenType type, const char *text, int line, int column) {
  return (Token){.start = text,
                 .type = type,
                 .length = (int)strlen(text),
                 .line = line,
                 .column = column};
}

static void reportNameToken(void) {
  Token name = token(TOKEN_IDENTIFIER, "total", 4, 11);
  sourceErrorAtToken(&name, "Undefined variable.");
}

static void test_a_token_error_names_the_token_and_ends_after_it(void) {
  Received r = collect(reportNameToken);

  assert(r.count == 1);
  assert(strcmp(r.path, "shop/till.krb") == 0);
  assert(r.startLine == 4 && r.startColumn == 11);
  assert(r.endLine == 4 && r.endColumn == 16);
  assert(strcmp(r.lexeme, "total") == 0);
  assert(!r.atEnd);
  assert(strcmp(r.message, "Undefined variable.") == 0);
  assert(strcmp(r.text, "[shop/till.krb:5:12] Error at 'total': "
                        "Undefined variable.\n") == 0);
}

static void reportTokenAcrossLines(void) {
  Token text = token(TOKEN_STRING, "\"two\nlines\"", 2, 8);
  sourceErrorAtToken(&text, "Bad string.");
}

static void test_a_token_that_spans_lines_ends_on_its_last_line(void) {
  Received r = collect(reportTokenAcrossLines);

  assert(r.startLine == 2 && r.startColumn == 8);
  assert(r.endLine == 3 && r.endColumn == 6);
}

static void reportEndOfInput(void) {
  Token end = token(TOKEN_EOF, "", 9, 0);
  sourceErrorAtToken(&end, "Expect '}'.");
}

static void test_the_end_of_input_is_at_end_and_has_no_extent(void) {
  Received r = collect(reportEndOfInput);

  assert(r.atEnd);
  assert(strcmp(r.lexeme, "(none)") == 0);
  assert(r.endLine == 9 && r.endColumn == 0);
  assert(strcmp(r.text, "[shop/till.krb:10:1] Error at end: Expect '}'.\n") ==
         0);
}

static void reportScannerError(void) {
  Token bad = token(TOKEN_ERROR, "Unterminated string.", 1, 4);
  sourceErrorAtToken(&bad, "Unterminated string.");
}

static void test_a_scanner_error_does_not_use_its_message_as_a_position(void) {
  Received r = collect(reportScannerError);

  assert(strcmp(r.lexeme, "(none)") == 0);
  assert(r.startLine == 1 && r.startColumn == 4);
  assert(r.endLine == 1 && r.endColumn == 4);
  assert(strcmp(r.text, "[shop/till.krb:2:5] Error: Unterminated string.\n") ==
         0);
}

static void reportSpanWithoutLexeme(void) {
  Span span = {.startLine = 1, .startColumn = 2, .endLine = 3, .endColumn = 1};
  sourceErrorAtSpan(span, NULL, 0, "Expected i64.");
}

static void test_a_span_error_keeps_the_whole_span(void) {
  Received r = collect(reportSpanWithoutLexeme);

  assert(r.startLine == 1 && r.startColumn == 2);
  assert(r.endLine == 3 && r.endColumn == 1);
  assert(strcmp(r.text, "[shop/till.krb:2:3] Error: Expected i64.\n") == 0);
}

static void reportSpanWithLexeme(void) {
  Span span = spanOfStart(0, 6);
  sourceErrorAtSpan(span, "price", 5, "Not a function.");
}

static void test_a_span_error_can_name_the_text_it_is_at(void) {
  Received r = collect(reportSpanWithLexeme);

  assert(strcmp(r.lexeme, "price") == 0);
  assert(strcmp(r.text,
                "[shop/till.krb:1:7] Error at 'price': Not a function.\n") ==
         0);
}

static void reportWithoutPosition(void) {
  sourceErrorWithoutPosition("No 'main' function.");
}

static void test_an_error_about_the_whole_file_has_no_position(void) {
  Received r = collect(reportWithoutPosition);

  assert(r.startLine == NO_LINE && r.startColumn == NO_COLUMN);
  assert(strcmp(r.path, "shop/till.krb") == 0);
  assert(strcmp(r.text, "[shop/till.krb] Error: No 'main' function.\n") == 0);
}

static void test_the_sink_is_removed_by_setting_it_to_null(void) {
  Received received = {0};
  sourceErrorSetSink(receive, &received);
  sourceErrorSetSink(NULL, NULL);

  Token name = token(TOKEN_IDENTIFIER, "total", 0, 0);
  FILE *quiet = freopen("/dev/null", "w", stderr);
  assert(quiet != NULL);
  sourceErrorAtToken(&name, "Undefined variable.");

  assert(received.count == 0);
}

static void report_an_error_while_muted(void) {
  sourceErrorSetMuted(true);
  sourceErrorWithoutPosition("Not enough shelves.");
  sourceErrorSetMuted(false);
}

static void test_a_muted_error_does_not_reach_the_sink(void) {
  Received received = collect(report_an_error_while_muted);

  assert(received.count == 0);
}

int main(void) {
  test_a_muted_error_does_not_reach_the_sink();
  test_a_token_error_names_the_token_and_ends_after_it();
  test_a_token_that_spans_lines_ends_on_its_last_line();
  test_the_end_of_input_is_at_end_and_has_no_extent();
  test_a_scanner_error_does_not_use_its_message_as_a_position();
  test_a_span_error_keeps_the_whole_span();
  test_a_span_error_can_name_the_text_it_is_at();
  test_an_error_about_the_whole_file_has_no_position();
  test_the_sink_is_removed_by_setting_it_to_null();

  printf("All source error tests passed\n");
  return 0;
}
