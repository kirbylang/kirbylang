#include <assert.h>
#include <stdio.h>

#include "../src/span_table.h"

// Fills `table` with `count` entries. Entry `i` starts at byte `i * 10` and
// came from line `i`.
static void addEntries(SpanTable *table, int count) {
  for (int i = 0; i < count; i++)
    spanTableAdd(table, i * 10, spanOfLine(i));
}

static void test_an_empty_table_has_no_position(void) {
  SpanTable table = {0};
  Span span = spanTableFind(&table, 0);

  assert(span.startLine == NO_LINE && span.startColumn == NO_COLUMN);
  assert(span.endLine == NO_LINE && span.endColumn == NO_COLUMN);
}

static void test_an_entry_runs_up_to_the_next_one(void) {
  SpanTable table = {0};
  addEntries(&table, 3);

  assert(spanTableFind(&table, 0).startLine == 0);
  assert(spanTableFind(&table, 9).startLine == 0);
  assert(spanTableFind(&table, 10).startLine == 1);
  assert(spanTableFind(&table, 19).startLine == 1);
  assert(spanTableFind(&table, 20).startLine == 2);
  assert(spanTableFind(&table, 5000).startLine == 2);

  spanTableFree(&table);
}

static void test_a_byte_before_the_first_entry_has_no_position(void) {
  SpanTable table = {0};
  spanTableAdd(&table, 4, spanOfLine(7));

  assert(spanTableFind(&table, 3).startLine == NO_LINE);
  assert(spanTableFind(&table, 4).startLine == 7);

  spanTableFree(&table);
}

static void test_the_same_span_again_adds_nothing(void) {
  SpanTable table = {0};
  spanTableAdd(&table, 0, spanOfLine(1));
  spanTableAdd(&table, 1, spanOfLine(1));
  spanTableAdd(&table, 2, spanOfLine(2));
  spanTableAdd(&table, 3, spanOfLine(1));

  assert(table.count == 3);
  assert(spanTableFind(&table, 1).startLine == 1);
  assert(spanTableFind(&table, 2).startLine == 2);
  assert(spanTableFind(&table, 3).startLine == 1);

  spanTableFree(&table);
}

static void test_the_table_keeps_every_entry_as_it_grows(void) {
  SpanTable table = {0};
  addEntries(&table, 1000);

  assert(table.count == 1000);

  for (int i = 0; i < 1000; i++)
    assert(spanTableFind(&table, i * 10 + 5).startLine == i);

  spanTableFree(&table);
}

static void test_a_freed_table_can_be_used_again(void) {
  SpanTable table = {0};
  addEntries(&table, 20);
  spanTableFree(&table);

  assert(table.entries == NULL && table.count == 0 && table.capacity == 0);

  spanTableAdd(&table, 0, spanOfLine(3));
  assert(spanTableFind(&table, 0).startLine == 3);

  spanTableFree(&table);
}

int main(void) {
  test_an_empty_table_has_no_position();
  test_an_entry_runs_up_to_the_next_one();
  test_a_byte_before_the_first_entry_has_no_position();
  test_the_same_span_again_adds_nothing();
  test_the_table_keeps_every_entry_as_it_grows();
  test_a_freed_table_can_be_used_again();

  printf("All span table tests passed\n");
  return 0;
}
