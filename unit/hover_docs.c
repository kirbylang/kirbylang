#undef NDEBUG

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "../src/hover_docs.h"
#include "../src/stdlib_source.h"

static bool stdlibDeclaresNative(const char *name) {
  char declaration[128];

  for (const char *after = "(["; *after != '\0'; after++) {
    snprintf(declaration, sizeof declaration, "native fun %s%c", name, *after);

    if (strstr(KIRBY_STDLIB, declaration) != NULL)
      return true;
  }

  return false;
}

static void test_a_known_name_has_a_description(void) {
  const char *text = hoverDocFor("match", 5);

  assert(text != NULL);
  assert(strstr(text, "Run the first arm") == text);
}

static void test_only_the_given_length_of_the_name_is_compared(void) {
  assert(hoverDocFor("matches", 5) != NULL);
  assert(hoverDocFor("match", 4) == NULL);
  assert(hoverDocFor("matcher", 7) == NULL);
}

static void test_an_unknown_name_has_no_description(void) {
  assert(hoverDocFor("counter", 7) == NULL);
}

static void test_every_native_the_stdlib_declares_has_a_description(void) {
  const char *cursor = KIRBY_STDLIB;
  const char *marker = "native fun @";
  int declared = 0;

  while ((cursor = strstr(cursor, marker)) != NULL) {
    const char *name = cursor + strlen("native fun ");
    int length = 0;

    while (name[length] != '(' && name[length] != '[')
      length++;

    assert(hoverDocFor(name, length) != NULL);
    declared++;
    cursor += strlen(marker);
  }

  assert(declared > 0);
}

static void test_every_description_of_a_native_names_a_real_native(void) {
  int natives = 0;

  for (int i = 0; i < KIRBY_HOVER_DOCS_count; i++) {
    const char *name = KIRBY_HOVER_DOCS[i].name;

    if (name[0] != '@')
      continue;

    natives++;
    assert(stdlibDeclaresNative(name));
  }

  assert(natives > 0);
}

int main(void) {
  test_a_known_name_has_a_description();
  test_only_the_given_length_of_the_name_is_compared();
  test_an_unknown_name_has_no_description();
  test_every_native_the_stdlib_declares_has_a_description();
  test_every_description_of_a_native_names_a_real_native();
  puts("All hover_docs tests passed");
  return 0;
}
