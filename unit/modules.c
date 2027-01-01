#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/lexer.h"
#include "../src/modules.h"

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

  printf("modules: ok\n");
  return 0;
}
