#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/lexer.h"
#include "../src/modules.h"

static void test_a_prefix_is_one_name_or_several_joined_by_colons(void) {
  assert(moduleIsValidPath("logger"));
  assert(moduleIsValidPath("app::logger"));
  assert(moduleIsValidPath("path::to::module"));
}

static void test_text_that_is_not_names_is_not_a_prefix(void) {
  assert(!moduleIsValidPath(""));
  assert(!moduleIsValidPath("2fast"));
  assert(!moduleIsValidPath("my logger"));
  assert(!moduleIsValidPath("my-logger"));
  assert(!moduleIsValidPath("app::"));
  assert(!moduleIsValidPath("::logger"));
  assert(!moduleIsValidPath("app.logger"));
}

static void test_a_prefix_has_no_spaces(void) {
  assert(!moduleIsValidPath(" logger"));
  assert(!moduleIsValidPath("logger "));
  assert(!moduleIsValidPath("app :: logger"));
}

static void test_a_keyword_is_not_a_prefix(void) {
  assert(!moduleIsValidPath("match"));
  assert(!moduleIsValidPath("app::struct"));
  assert(!moduleIsValidPath("Self"));
}

static void test_a_module_is_named_in_lower_case(void) {
  assert(moduleIsValidName("cart"));
  assert(moduleIsValidName("cart_2"));
  assert(!moduleIsValidName("Cart"));
  assert(!moduleIsValidName("2cart"));
  assert(!moduleIsValidName("_cart"));
  assert(!moduleIsValidName("my-cart"));
  assert(!moduleIsValidName(""));
}

static void test_a_reserved_word_is_not_a_module_name(void) {
  assert(!moduleIsValidName("match"));
  assert(!moduleIsValidName("enum"));
}

int main(void) {
  test_a_module_is_named_in_lower_case();
  test_a_reserved_word_is_not_a_module_name();
  test_a_prefix_is_one_name_or_several_joined_by_colons();
  test_text_that_is_not_names_is_not_a_prefix();
  test_a_prefix_has_no_spaces();
  test_a_keyword_is_not_a_prefix();

  printf("modules: ok\n");
  return 0;
}
