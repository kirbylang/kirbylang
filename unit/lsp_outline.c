#undef NDEBUG

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/lsp_outline.h"

static const char *SHOP =
    "trait Priced { fun price(self): i64; }\n"
    "\n"
    "struct Tea[T] {\n"
    "  pub let label: T;\n"
    "  var grams: i64;\n"
    "}\n"
    "\n"
    "impl[T] Priced for Tea[T] {\n"
    "  fun price(self): i64 = self.grams * 3;\n"
    "}\n"
    "\n"
    "enum Payment { Cash, Card(string), Voucher { cents: i64 } }\n"
    "\n"
    "type Prices = [i64];\n"
    "\n"
    "let (OPENING_HOUR, CLOSING_HOUR) = (9, 17);\n"
    "var teas_sold = 0;\n"
    "\n"
    "fun total(prices: Prices): i64 {\n"
    "  var sum = 0;\n"
    "  for (var i = 0; i < @list_len(prices); i = i + 1) {\n"
    "    sum = sum + prices[i];\n"
    "  }\n"
    "  return sum;\n"
    "}\n";

static char *noFile(void *data, const char *path) {
  (void)data;
  (void)path;
  return NULL;
}

static bool nothingExists(void *data, const char *path) {
  (void)data;
  (void)path;
  return false;
}

static const FileSource noFiles = {.read = noFile, .exists = nothingExists};

static bool isBefore(LspTextPosition first, LspTextPosition second) {
  return first.line < second.line ||
         (first.line == second.line && first.character < second.character);
}

static bool holds(LspTextRange outer, LspTextRange inner) {
  return !isBefore(inner.start, outer.start) && !isBefore(outer.end, inner.end);
}

static void assertRangesAreNested(const LspOutline *outline) {
  for (int i = 0; i < outline->count; i++) {
    const LspOutlineEntry *entry = &outline->items[i];

    assert(entry->name[0] != '\0');
    assert(holds(entry->range, entry->nameRange));
    assert(entry->parent < i);

    if (entry->parent >= 0)
      assert(holds(outline->items[entry->parent].range, entry->range));
  }
}

static void test_an_entry_holds_its_name_and_the_entries_under_it(void) {
  LspOutline outline = lspOutline(&noFiles, NULL, SHOP);

  assert(outline.count == 16);
  assertRangesAreNested(&outline);

  lspOutlineFree(&outline);
}

static void test_ranges_stay_nested_while_the_file_is_typed(void) {
  size_t length = strlen(SHOP);
  char *typed = malloc(length + 1);
  assert(typed != NULL);

  for (size_t count = 0; count <= length; count++) {
    memcpy(typed, SHOP, count);
    typed[count] = '\0';

    LspOutline outline = lspOutline(&noFiles, NULL, typed);

    assertRangesAreNested(&outline);
    lspOutlineFree(&outline);
  }

  free(typed);
}

int main(void) {
  test_an_entry_holds_its_name_and_the_entries_under_it();
  test_ranges_stay_nested_while_the_file_is_typed();

  printf("All LSP outline tests passed\n");
  return 0;
}
