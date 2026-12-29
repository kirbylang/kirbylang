#undef NDEBUG

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/lsp_completion.h"
#include "../src/strbuf.h"

#define PROGRAM "/home/ana/shop/main.krb"

// Declarations the tests share, in front of the source of each one
static const char *const SHOP =
    "struct Tea { pub name: string; grams: i64; }\n"
    "impl Tea {\n"
    "  pub fun brew(self): i64 = self.grams;\n"
    "  fun weigh(self): i64 = self.grams;\n"
    "}\n"
    "struct Box[Item] { pub content: Item; }\n"
    "enum Size { Small, Large }\n"
    "trait Priced { fun price(self): i64; }\n"
    "trait Taxed: Priced { fun tax(self): i64; }\n"
    "trait Labelled { fun label(self): string; }\n"
    "impl Priced for Tea { fun price(self): i64 = 3; }\n"
    "fun pour(cups: i64): Tea = Tea { name: \"Oolong\", grams: cups };\n";

static char *readProgram(void *data, const char *path) {
  if (strcmp(path, PROGRAM) != 0)
    return NULL;

  char *copy = malloc(strlen(data) + 1);
  assert(copy != NULL);
  return strcpy(copy, data);
}

static bool programExists(void *data, const char *path) {
  (void)data;
  return strcmp(path, PROGRAM) == 0;
}

static const char *kindName(LspCompletionKind kind) {
  switch (kind) {
  case LSP_COMPLETION_METHOD:
    return "method";
  case LSP_COMPLETION_FIELD:
    return "field";
  }

  return "unknown";
}

// Asks for suggestions at the `|` of `source`, which follows SHOP, and compares
// them with `expected`: one line for each, such as `field name: string`. When
// `only` is not NULL, a name that is not in it is left out. Each name in it has
// a space around it.
static void assertSome(const char *source, const char *only,
                       const char *expected) {
  const char *bar = strchr(source, '|');
  assert(bar != NULL);

  StrBuf text;
  sb_init(&text);
  sb_append(&text, SHOP);
  sb_append_bytes(&text, source, (size_t)(bar - source));

  LspTextPosition position = {0};

  for (const char *at = text.data; *at != '\0'; at++) {
    bool isLineEnd = *at == '\n';
    position.line += isLineEnd ? 1 : 0;
    position.character = isLineEnd ? 0 : position.character + 1;
  }

  sb_append(&text, bar + 1);

  FileSource files = {
      .read = readProgram, .exists = programExists, .data = text.data};
  LspCompletions completions =
      lspComplete(&files, "/home/ana/shop", PROGRAM, text.data, position);
  StrBuf actual;
  sb_init(&actual);
  sb_append(&actual, "");

  for (int i = 0; i < completions.count; i++) {
    const LspCompletion *item = &completions.items[i];
    char wanted[64];

    snprintf(wanted, sizeof(wanted), " %s ", item->label);

    if (only == NULL || strstr(only, wanted) != NULL)
      sb_appendf(&actual, "%s %s: %s\n", kindName(item->kind), item->label,
                 item->detail);
  }

  if (strcmp(actual.data, expected) != 0)
    fprintf(stderr, "at %s\nexpected:\n%sactual:\n%s", source, expected,
            actual.data);

  assert(strcmp(actual.data, expected) == 0);

  lspCompletionsFree(&completions);
  sb_free(&actual);
  sb_free(&text);
}

static void assertAll(const char *source, const char *expected) {
  assertSome(source, NULL, expected);
}

static const char *const TEA_FROM_OUTSIDE = "field name: string\n"
                                            "method brew: fun () => i64\n"
                                            "method price: fun () => i64\n";

static void testAStruct(void) {
  assertAll("fun main(): unit {\n  let tea = pour(1);\n  tea.|\n}\n",
            TEA_FROM_OUTSIDE);
}

static void testAHalfTypedNameDoesNotFilterTheList(void) {
  assertAll("fun main(): unit { let tea = pour(1); tea.na|; }",
            TEA_FROM_OUTSIDE);
}

static void testADotAtTheEndOfALineIsNotJoinedToTheNextLine(void) {
  assertAll("fun main(): unit {\n"
            "  let tea = pour(1);\n"
            "  tea.|\n"
            "  pour(2);\n"
            "}\n",
            TEA_FROM_OUTSIDE);
}

static void testAnAssignedMember(void) {
  assertAll("fun main(): unit { let tea = pour(1); tea.|na = \"Assam\"; }",
            TEA_FROM_OUTSIDE);
}

static void testPrivateMembersInsideTheImpl(void) {
  assertSome("impl Tea { pub fun sip(self): unit { self.| } }", " grams weigh ",
             "field grams: i64\n"
             "method weigh: fun () => i64\n");
}

static void testPrivateMembersInsideALambdaOfAMethod(void) {
  assertSome("impl Tea {\n"
             "  pub fun sip(self): unit { let taste = fun (): unit { self.| }; "
             "}\n"
             "}\n",
             " grams ", "field grams: i64\n");
}

static void testPrivateMembersInsideAnImplOfAnAlias(void) {
  assertSome("type Drink = Tea;\n"
             "impl Drink { pub fun sip(self): unit { self.| } }",
             " grams ", "field grams: i64\n");
}

static void testNoPrivateMembersInsideTheImplOfAnotherType(void) {
  assertSome("struct Cup { pub tea: Tea; }\n"
             "impl Cup { pub fun sip(self): unit { self.tea.| } }",
             " name grams ", "field name: string\n");
}

static void testSelfInAnImplOfATrait(void) {
  assertSome("impl Labelled for Tea { fun label(self): string { self.| } }",
             " grams label ",
             "field grams: i64\n"
             "method label: fun () => string\n");
}

static void testAGenericStruct(void) {
  assertAll("fun open(gift: Box[string]): unit { gift.| }",
            "field content: string\n");
}

static void testAnEnum(void) {
  assertAll("fun serve(size: Size): unit { size.| }",
            "method equals: fun (Size) => bool\n");
}

static void testAString(void) {
  assertSome("fun main(): unit { \"mint\".| }", " len ",
             "method len: fun () => i64\n");
}

static void testANumber(void) {
  assertSome("fun main(): unit { let cups = 2; cups.| }", " equals ",
             "method equals: fun (i64) => bool\n");
}

static void testAList(void) {
  assertSome("fun pack(teas: [Tea]): unit { teas.| }", " push ",
             "method push: fun (Tea) => unit\n");
}

static void testAnArray(void) {
  assertSome("fun pack(teas: [Tea; 2]): unit { teas.| }", " len push ",
             "method len: fun () => i64\n");
}

static void testATuple(void) {
  assertSome("fun pack(pair: (Tea, i64)): unit { pair.| }", " 0 1 2 ",
             "field 0: Tea\n"
             "field 1: i64\n");
}

static void testATypeParameterWithABound(void) {
  assertAll("fun sell[Item: Priced](item: Item): unit { item.| }",
            "method price: fun () => i64\n");
}

static void testATypeParameterWithASupertraitAndTwoBounds(void) {
  assertAll("fun sell[Item: Taxed + Labelled](item: Item): unit { item.| }",
            "method tax: fun () => i64\n"
            "method price: fun () => i64\n"
            "method label: fun () => string\n");
}

static void testTheResultOfACall(void) {
  assertAll("fun main(): unit { pour(1).| }", TEA_FROM_OUTSIDE);
}

static void testAnItemOfAList(void) {
  assertAll("fun pack(teas: [Tea]): unit { teas[0].| }", TEA_FROM_OUTSIDE);
}

static void testAValueInsideAString(void) {
  assertAll("fun main(): unit { let tea = pour(1); @println($\"{tea.|}\"); }",
            TEA_FROM_OUTSIDE);
}

static void testAnArgumentOfAnUnfinishedCall(void) {
  assertAll("fun main(): unit { let tea = pour(1); pour(tea.|\n}",
            TEA_FROM_OUTSIDE);
}

static void testNothingForAValueWithAnUnknownType(void) {
  assertAll("fun main(): unit { let tea = pout(1); tea.| }", "");
}

static void testNothingInAComment(void) {
  assertAll("fun main(): unit { let tea = pour(1); // tea.|\n}", "");
}

static void testNothingInAString(void) {
  assertAll("fun main(): unit { let tea = pour(1); @println(\"tea.|\"); }", "");
}

static void testNothingAfterADigit(void) {
  assertAll("fun main(): unit { let cups = 1|; }", "");
}

int main(void) {
  testAStruct();
  testAHalfTypedNameDoesNotFilterTheList();
  testADotAtTheEndOfALineIsNotJoinedToTheNextLine();
  testAnAssignedMember();
  testPrivateMembersInsideTheImpl();
  testPrivateMembersInsideALambdaOfAMethod();
  testPrivateMembersInsideAnImplOfAnAlias();
  testNoPrivateMembersInsideTheImplOfAnotherType();
  testSelfInAnImplOfATrait();
  testAGenericStruct();
  testAnEnum();
  testAString();
  testANumber();
  testAList();
  testAnArray();
  testATuple();
  testATypeParameterWithABound();
  testATypeParameterWithASupertraitAndTwoBounds();
  testTheResultOfACall();
  testAnItemOfAList();
  testAValueInsideAString();
  testAnArgumentOfAnUnfinishedCall();
  testNothingForAValueWithAnUnknownType();
  testNothingInAComment();
  testNothingInAString();
  testNothingAfterADigit();
  return 0;
}
