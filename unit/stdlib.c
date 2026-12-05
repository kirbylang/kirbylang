#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/stdlib_source.h"

static bool isNameChar(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') ||
         (c >= '0' && c <= '9') || c == '_';
}

// Every `fun NAME` in the standard library is snake_case: no lower case
// letter or digit is followed by a capital letter.
static void test_function_names_are_snake_case(const char *source) {
  for (const char *c = source; *c != '\0'; c++) {
    bool startsWord = c == source || !isNameChar(c[-1]);
    if (!startsWord || strncmp(c, "fun ", 4) != 0)
      continue;

    const char *name = c + 4;
    for (const char *p = name; isNameChar(*p); p++) {
      bool afterLowerOrDigit = p > name && ((p[-1] >= 'a' && p[-1] <= 'z') ||
                                            (p[-1] >= '0' && p[-1] <= '9'));

      if (afterLowerOrDigit && *p >= 'A' && *p <= 'Z') {
        int length = 0;
        while (isNameChar(name[length]))
          length++;
        fprintf(stderr, "stdlib function '%.*s' is not snake_case\n", length,
                name);
        assert(false);
      }
    }
  }
}

// The embedded copy must match stdlib/stdlib.krb exactly.
int main(void) {
  FILE *file = fopen(KIRBY_STDLIB_PATH, "rb");
  assert(file != NULL);

  fseek(file, 0L, SEEK_END);
  long size = ftell(file);
  rewind(file);

  char *contents = malloc((size_t)size + 1);
  assert(contents != NULL);
  size_t read = fread(contents, 1, (size_t)size, file);
  fclose(file);
  assert(read == (size_t)size);

  assert(KIRBY_STDLIB_len == (unsigned int)size);
  assert(memcmp(KIRBY_STDLIB, contents, (size_t)size) == 0);
  assert(KIRBY_STDLIB[KIRBY_STDLIB_len] == '\0');

  test_function_names_are_snake_case(KIRBY_STDLIB);

  free(contents);
  printf("stdlib tests passed\n");
  return 0;
}
