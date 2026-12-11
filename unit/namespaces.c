#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/lexer.h"
#include "../src/namespaces.h"

static void test_a_prefix_is_one_name_or_several_joined_by_colons(void) {
  assert(namespacesIsValidPrefix("logger"));
  assert(namespacesIsValidPrefix("app::logger"));
  assert(namespacesIsValidPrefix("path::to::module"));
}

static void test_text_that_is_not_names_is_not_a_prefix(void) {
  assert(!namespacesIsValidPrefix(""));
  assert(!namespacesIsValidPrefix("2fast"));
  assert(!namespacesIsValidPrefix("my logger"));
  assert(!namespacesIsValidPrefix("my-logger"));
  assert(!namespacesIsValidPrefix("app::"));
  assert(!namespacesIsValidPrefix("::logger"));
  assert(!namespacesIsValidPrefix("app.logger"));
}

static void test_a_prefix_has_no_spaces(void) {
  assert(!namespacesIsValidPrefix(" logger"));
  assert(!namespacesIsValidPrefix("logger "));
  assert(!namespacesIsValidPrefix("app :: logger"));
}

static void test_a_keyword_is_not_a_prefix(void) {
  assert(!namespacesIsValidPrefix("match"));
  assert(!namespacesIsValidPrefix("app::struct"));
  assert(!namespacesIsValidPrefix("Self"));
}

// Whether lexing `source` makes its first token exactly `text`
static bool startsWith(const char *source, const char *text) {
  TokenStream ts = lex(source);
  bool same = tokenTextEquals(&ts.tokens[0], text);

  tsFree(&ts);
  return same;
}

static void test_only_registered_prefixes_are_joined(void) {
  assert(startsWith("shop::Book", "shop"));

  namespacesAdd("shop");

  assert(startsWith("shop::Book", "shop::Book"));
  assert(startsWith("Color::Red", "Color"));

  namespacesEnd();
  assert(startsWith("shop::Book", "shop"));
}

static void test_the_longest_prefix_takes_the_next_name(void) {
  namespacesAdd("app");
  namespacesAdd("app::shop");

  assert(startsWith("app::shop::Book", "app::shop::Book"));
  assert(startsWith("app::Mode::Live", "app::Mode"));
  // Nothing follows `shop`, so it is a name under "app"
  assert(startsWith("app::shop", "app::shop"));

  namespacesEnd();
}

static void test_part_of_a_prefix_is_not_joined(void) {
  namespacesAdd("app::shop");

  assert(startsWith("app::Mode", "app"));
  assert(startsWith("shop::Book", "shop"));

  namespacesEnd();
}

static void test_spaces_keep_a_path_apart(void) {
  namespacesAdd("shop");

  assert(startsWith("shop ::Book", "shop"));
  assert(startsWith("shop:: Book", "shop"));

  namespacesEnd();
}

int main(void) {
  test_a_prefix_is_one_name_or_several_joined_by_colons();
  test_text_that_is_not_names_is_not_a_prefix();
  test_a_prefix_has_no_spaces();
  test_a_keyword_is_not_a_prefix();
  test_only_registered_prefixes_are_joined();
  test_the_longest_prefix_takes_the_next_name();
  test_part_of_a_prefix_is_not_joined();
  test_spaces_keep_a_path_apart();

  printf("namespaces: ok\n");
  return 0;
}
