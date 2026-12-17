#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/error_position.h"
#include "../src/token.h"

static void assertPosition(const char *path, int line, int column,
                           const char *expected) {
  StrBuf out;
  sb_init(&out);
  appendErrorPosition(&out, path, line, column);

  assert(out.len == strlen(expected));
  assert(memcmp(out.data, expected, out.len) == 0);
  sb_free(&out);
}

static void test_a_position_counts_from_1_for_the_reader(void) {
  assertPosition("shop/till.krb", 0, 0, "[shop/till.krb:1:1]");
  assertPosition("shop/till.krb", 4, 11, "[shop/till.krb:5:12]");
}

static void test_what_is_unknown_is_left_out(void) {
  assertPosition("till.krb", 4, NO_COLUMN, "[till.krb:5]");
  assertPosition("till.krb", NO_LINE, NO_COLUMN, "[till.krb]");
  assertPosition(NULL, 4, 11, "[<unknown>:5:12]");
}

int main(void) {
  test_a_position_counts_from_1_for_the_reader();
  test_what_is_unknown_is_left_out();

  printf("All error position tests passed\n");
  return 0;
}
