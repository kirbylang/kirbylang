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
  case LSP_COMPLETION_FUNCTION:
    return "function";
  case LSP_COMPLETION_FIELD:
    return "field";
  case LSP_COMPLETION_VARIABLE:
    return "variable";
  case LSP_COMPLETION_INTERFACE:
    return "trait";
  case LSP_COMPLETION_MODULE:
    return "module";
  case LSP_COMPLETION_ENUM:
    return "enum";
  case LSP_COMPLETION_KEYWORD:
    return "keyword";
  case LSP_COMPLETION_TYPE_PARAMETER:
    return "type parameter";
  case LSP_COMPLETION_ENUM_MEMBER:
    return "variant";
  case LSP_COMPLETION_STRUCT:
    return "struct";
  }

  return "unknown";
}

// Asks for suggestions at the `|` of `source`, which follows SHOP, and compares
// them with `expected`: one line for each, such as `field name: string` or
// `keyword let`. When `only` is not NULL, a name that is not in it is left out.
// Each name in it has a space around it.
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
      sb_appendf(&actual, "%s %s%s%s\n", kindName(item->kind), item->label,
                 item->detail != NULL ? ": " : "",
                 item->detail != NULL ? item->detail : "");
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

static const char *const TEA_IN_ITS_FILE = "field name: string\n"
                                           "field grams: i64\n"
                                           "method brew: fun () => i64\n"
                                           "method weigh: fun () => i64\n"
                                           "method price: fun () => i64\n";

static void testAStruct(void) {
  assertAll("fun main(): unit {\n  let tea = pour(1);\n  tea.|\n}\n",
            TEA_IN_ITS_FILE);
}

static void testAHalfTypedNameDoesNotFilterTheList(void) {
  assertAll("fun main(): unit { let tea = pour(1); tea.na|; }",
            TEA_IN_ITS_FILE);
}

static void testADotAtTheEndOfALineIsNotJoinedToTheNextLine(void) {
  assertAll("fun main(): unit {\n"
            "  let tea = pour(1);\n"
            "  tea.|\n"
            "  pour(2);\n"
            "}\n",
            TEA_IN_ITS_FILE);
}

static void testAnAssignedMember(void) {
  assertAll("fun main(): unit { let tea = pour(1); tea.|na = \"Assam\"; }",
            TEA_IN_ITS_FILE);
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

static void testPrivateMembersInsideTheImplOfAnotherType(void) {
  assertSome("struct Cup { pub tea: Tea; }\n"
             "impl Cup { pub fun sip(self): unit { self.tea.| } }",
             " name grams ",
             "field name: string\n"
             "field grams: i64\n");
}

static void testNoPrivateMembersOfATypeInAModuleBlock(void) {
  assertAll("module mugs { pub struct Mug { pub size: i64; glaze: string; } }\n"
            "fun wash(mug: mugs::Mug): unit { mug.| }",
            "field size: i64\n");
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
  assertAll("fun main(): unit { pour(1).| }", TEA_IN_ITS_FILE);
}

static void testAnItemOfAList(void) {
  assertAll("fun pack(teas: [Tea]): unit { teas[0].| }", TEA_IN_ITS_FILE);
}

static void testAValueInsideAString(void) {
  assertAll("fun main(): unit { let tea = pour(1); @println($\"{tea.|}\"); }",
            TEA_IN_ITS_FILE);
}

static void testAnArgumentOfAnUnfinishedCall(void) {
  assertAll("fun main(): unit { let tea = pour(1); pour(tea.|\n}",
            TEA_IN_ITS_FILE);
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

static const char *const SIZES = "variant Small: Small\n"
                                 "variant Large: Large\n";

static void testTheVariantsOfAnEnum(void) {
  assertAll("fun main(): unit { let size = Size::|; }", SIZES);
}

static void testAHalfTypedVariant(void) {
  assertAll("fun main(): unit { let size = Size::Sm|; }", SIZES);
}

static void testAVariantAtTheEndOfALineIsNotJoinedToTheNextLine(void) {
  assertAll("fun main(): unit {\n  Size::|\n  pour(2);\n}\n", SIZES);
}

static void testAVariantShowsItsValues(void) {
  assertAll("enum Shape { Dot, Round(f64), Rect { width: f64, tall: bool } }\n"
            "fun main(): unit { Shape::| }",
            "variant Dot: Dot\n"
            "variant Round: Round(f64)\n"
            "variant Rect: Rect { width: f64, tall: bool }\n");
}

static void testTheVariantsOfAGenericEnum(void) {
  assertAll("fun main(): unit { let cup: Option[i64] = Option::|; }",
            "variant None: None\n"
            "variant Some: Some(T)\n");
}

static void testTheVariantsBehindAnAlias(void) {
  assertAll("type Amount = Option[i64];\n"
            "fun main(): unit { let cup = Amount::|; }",
            "variant None: None\n"
            "variant Some: Some(i64)\n");
}

static void testTheVariantsOfSelf(void) {
  assertAll("impl Labelled for Size {\n"
            "  fun label(self): string { let next = Self::|; \"\" }\n"
            "}\n",
            SIZES);
}

static void testTheVariantsInAPattern(void) {
  assertAll("fun serve(size: Size): unit { match (size) { Size::| } }", SIZES);
}

static void testTheVariantsInAnArmBeforeAnother(void) {
  assertAll("fun serve(size: Size): i64 {\n"
            "  match (size) {\n"
            "    Size::|\n"
            "    Size::Large => 2,\n"
            "  }\n"
            "}\n",
            SIZES);
}

// The checker reads `Size::` as the enum even here
static void testAVariableDoesNotHideAnEnumBeforeColons(void) {
  assertAll("fun main(): unit { let Size = 1; let next = Size::|; }", SIZES);
}

static void testNothingAfterTheColonsOfAStruct(void) {
  assertAll("fun main(): unit { Tea::| }", "");
}

static void testNothingAfterTheColonsOfAnUnknownName(void) {
  assertAll("fun main(): unit { Coffee::| }", "");
}

// Declarations with static methods, in front of the source of a test
#define POT                                                                    \
  "struct Pot { size: i64; }\n"                                                \
  "impl Pot {\n"                                                               \
  "  pub fun small(): Pot = Pot { size: 1 };\n"                                \
  "  fun broken(): Pot = Pot { size: 0 };\n"                                   \
  "  pub fun fill(self): unit {}\n"                                            \
  "}\n"

static void testTheStaticMethodsOfAStruct(void) {
  assertAll(POT "fun main(): unit { let pot = Pot.|; }",
            "method small: fun () => Pot\n"
            "method broken: fun () => Pot\n");
}

static void testPrivateStaticMethodsInsideTheImpl(void) {
  assertAll(POT "impl Pot { pub fun next(self): Pot { Pot.| } }",
            "method small: fun () => Pot\n"
            "method broken: fun () => Pot\n");
}

static void testTheStaticMethodsOfSelf(void) {
  assertAll(POT "impl Pot { pub fun next(self): Pot { Self.| } }",
            "method small: fun () => Pot\n"
            "method broken: fun () => Pot\n");
}

static void testTheStaticMethodsBehindAnAlias(void) {
  assertAll(POT "type Kettle = Pot;\nfun main(): unit { Kettle.| }",
            "method small: fun () => Pot\n"
            "method broken: fun () => Pot\n");
}

static void testTheStaticMethodsOfABuiltInType(void) {
  assertAll("fun main(): unit { f64.| }", "method default: fun () => f64\n");
}

static void testTheMethodsOfATrait(void) {
  assertAll("fun main(): unit { Priced.| }", "method price: fun () => i64\n");
}

static void testAVariableHidesATypeBeforeADot(void) {
  assertSome(POT "fun main(): unit { let Pot = \"x\"; Pot.| }", " small len ",
             "method len: fun () => i64\n");
}

static void testNothingForATypeParameterBeforeADot(void) {
  assertAll("fun sell[Item: Priced](item: Item): unit { Item.| }", "");
}

static void testLocalsDeclaredBeforeTheCursor(void) {
  assertSome("fun main(): unit {\n"
             "  let cup = 1;\n"
             "  let pot = |;\n"
             "  let mug = 2;\n"
             "}\n",
             " cup pot mug ", "variable cup: i64\n");
}

static void testParametersAndFunctions(void) {
  assertSome("fun fill(cup: i64): i64 = |;\n"
             "fun drain(): unit {}\n",
             " cup fill drain ",
             "variable cup: i64\n"
             "function drain: fun () => unit\n"
             "function fill: fun (i64) => i64\n");
}

static void testAHiddenNameIsListedOnce(void) {
  assertSome("fun main(): unit {\n"
             "  let cup = 1;\n"
             "  { let cup = \"tall\"; | }\n"
             "}\n",
             " cup ", "variable cup: string\n");
}

static void testTypesAndTraitsInAnExpression(void) {
  assertSome("fun main(): unit { let pot = |; }\n", " Tea Size Priced f64 ",
             "trait Priced: trait Priced\n"
             "enum Size: enum Size\n"
             "struct Tea: struct Tea\n"
             "struct f64: builtin type f64\n");
}

static void testNativesInAnExpression(void) {
  assertSome("fun main(): unit { @pri|; }\n", " @print @println ",
             "function @println: fun (T) => unit\n"
             "function @print: fun (T) => unit\n");
}

static void testSelfInAMethod(void) {
  assertSome("impl Labelled for Size { fun label(self): string { | } }\n",
             " self ", "variable self: Size\n");
}

static void testATopLevelVariableIsNotInItsOwnValue(void) {
  assertSome("let cup = |;\n"
             "let pot = 2;\n"
             "fun main(): unit {}\n",
             " cup pot ", "variable pot: i64\n");
}

static void testATopLevelVariableIsInALambdaOfItsOwnValue(void) {
  assertSome("let cup: fun () => i64 = fun (): i64 { return |; };\n"
             "fun main(): unit {}\n",
             " cup ", "variable cup: fun () => i64\n");
}

static void testAnUnderscoreIsNotListed(void) {
  assertSome("fun main(): unit { let _ = 1; let cup = |; }\n", " _ ", "");
}

static void testKeywordsInAnExpression(void) {
  assertSome("fun main(): unit { let cup = |; }\n",
             " if match fun true false return break continue let var while for "
             "else struct enum trait impl type pub never Self ",
             "keyword if\n"
             "keyword match\n"
             "keyword fun\n"
             "keyword true\n"
             "keyword false\n");
}

static void testKeywordsAtTheStartOfAStatement(void) {
  assertSome("fun main(): unit { | }\n",
             " if match fun true false return break continue let var while for "
             "else struct enum trait impl type pub never Self ",
             "keyword if\n"
             "keyword match\n"
             "keyword fun\n"
             "keyword true\n"
             "keyword false\n"
             "keyword return\n"
             "keyword let\n"
             "keyword var\n"
             "keyword while\n"
             "keyword for\n");
}

static void testKeywordsOfAStatementBeforeAnother(void) {
  assertSome("fun main(): unit {\n"
             "  |\n"
             "  pour(1);\n"
             "}\n",
             " if match fun true false return break continue let var while for "
             "else struct enum trait impl type pub never Self ",
             "keyword if\n"
             "keyword match\n"
             "keyword fun\n"
             "keyword true\n"
             "keyword false\n"
             "keyword return\n"
             "keyword let\n"
             "keyword var\n"
             "keyword while\n"
             "keyword for\n");
}

static void testBreakAndContinueInALoop(void) {
  assertSome("fun main(): unit { while (true) { | } }\n", " break continue ",
             "keyword break\n"
             "keyword continue\n");
}

static void testBreakIsNotInAFunctionInsideALoop(void) {
  assertSome(
      "fun main(): unit { while (true) { let stop = fun (): unit { | }; } }\n",
      " break continue ", "");
}

static void testElseAfterAnIf(void) {
  assertSome("fun main(): unit { if (true) {} | }\n", " else ",
             "keyword else\n");
}

static void testElseAfterAnElseIf(void) {
  assertSome("fun main(): unit { if (true) {} else if (false) {} | }\n",
             " else ", "keyword else\n");
}

static void testNoElseAfterAnElse(void) {
  assertSome("fun main(): unit { if (true) {} else {} | }\n", " else ", "");
}

static void testKeywordsInAMatchArm(void) {
  assertSome("fun main(): unit { match (1) { _ => | } }\n",
             " if match fun true false return break continue let var while for "
             "else struct enum trait impl type pub never Self ",
             "keyword if\n"
             "keyword match\n"
             "keyword fun\n"
             "keyword true\n"
             "keyword false\n"
             "keyword return\n");
}

static void testNamesInsideAString(void) {
  assertSome("fun main(): unit { let cup = 1; @println($\"{|}\"); }\n",
             " cup let ", "variable cup: i64\n");
}

static void testNamesInAnUnfinishedCall(void) {
  assertSome("fun main(): unit { let cup = 1; pour(|\n"
             "}\n",
             " cup ", "variable cup: i64\n");
}

static void testOnlyTypesInAnAnnotation(void) {
  assertSome("fun fill(cup: |): unit {}\n",
             " Tea Size Priced pour i64 string  if match fun true false return "
             "break continue let var while for else struct enum trait impl "
             "type pub never Self ",
             "enum Size: enum Size\n"
             "struct Tea: struct Tea\n"
             "struct string: builtin type string\n"
             "struct i64: builtin type i64\n"
             "keyword fun\n");
}

static void testATypeParameterInAnAnnotation(void) {
  assertSome("fun keep[Item](item: |): unit {}\n", " Item ",
             "type parameter Item: type parameter Item\n");
}

static void testNeverInAReturnType(void) {
  assertSome("fun stop(): | {}\n", " never ", "keyword never\n");
}

static void testNeverIsNotInATypeArgument(void) {
  assertSome("fun stop(): Box[|] {}\n", " never ", "");
}

static void testSelfInATypeOfAnImpl(void) {
  assertSome("impl Tea { pub fun mix(self, other: |): unit {} }\n", " Self ",
             "keyword Self\n");
}

static void testOnlyTraitsInABound(void) {
  assertSome("fun sell[Item: |](item: Item): unit {}\n", " Tea Priced i64 fun ",
             "trait Priced: trait Priced\n");
}

static void testOnlyTraitsForASupertrait(void) {
  assertSome("trait Sold: | { fun sell(self): unit; }\n", " Tea Priced ",
             "trait Priced: trait Priced\n");
}

static void testTraitsAndTypesAfterImpl(void) {
  assertSome("impl |\n", " Tea Priced pour ",
             "trait Priced: trait Priced\n"
             "struct Tea: struct Tea\n");
}

static void testOnlyTypesAfterFor(void) {
  assertSome("impl Priced for |\n", " Tea Priced i64 ",
             "struct Tea: struct Tea\n"
             "struct i64: builtin type i64\n");
}

static void testAPatternOfAnArm(void) {
  assertSome("fun main(): unit { match (Size::Small) { | } }\n",
             " Size pour true false let ",
             "enum Size: enum Size\n"
             "keyword true\n"
             "keyword false\n");
}

static void testKeywordsAtTheTopLevel(void) {
  assertSome("|\n"
             "fun main(): unit {}\n",
             NULL,
             "keyword fun\n"
             "keyword struct\n"
             "keyword enum\n"
             "keyword trait\n"
             "keyword impl\n"
             "keyword type\n"
             "keyword let\n"
             "keyword var\n"
             "keyword use\n"
             "keyword module\n"
             "keyword pub\n");
}

static void testKeywordsInAnImpl(void) {
  assertSome("impl Tea { | }\n", NULL,
             "keyword pub\n"
             "keyword fun\n");
}

static void testKeywordsAfterPubInAnImpl(void) {
  assertSome("impl Tea { pub | }\n", NULL, "keyword fun\n");
}

static void testKeywordsInATrait(void) {
  assertSome("trait Sold { | }\n", NULL, "keyword fun\n");
}

static void testKeywordsInAStruct(void) {
  assertSome("struct Pot { | }\n", NULL,
             "keyword pub\n"
             "keyword let\n"
             "keyword var\n");
}

static void testNothingForTheNameOfANewVariable(void) {
  assertSome("fun main(): unit { let | }\n", NULL, "");
}

static void testNothingForTheNameOfANewFunction(void) {
  assertSome("fun |\n", NULL, "");
}

static void testNothingForTheNameOfANewParameter(void) {
  assertSome("fun fill(|\n", NULL, "");
}

static void testNothingForTheNameOfANewStruct(void) {
  assertSome("struct |\n", NULL, "");
}

static void testNothingForTheNameOfANewMethod(void) {
  assertSome("impl Tea { pub fun | }\n", NULL, "");
}

static void testNothingForTheNameOfANewField(void) {
  assertSome("struct Pot { pub let | }\n", NULL, "");
}

static void testNothingForTheNameOfANewVariant(void) {
  assertSome("enum Pot { | }\n", NULL, "");
}

static void testNothingForANewNameInADestructuringLet(void) {
  assertSome("fun main(): unit { let (|, cup) = (1, 2); }\n", NULL, "");
}

static void testTheFieldsOfALiteral(void) {
  assertSome("struct Cup { pub size: i64; pub tea: string; pub lid: bool; }\n"
             "fun main(): unit { let cup = Cup { | }; }\n",
             NULL,
             "field size: i64\n"
             "field tea: string\n"
             "field lid: bool\n");
}

static void testAWrittenFieldIsNotSuggestedAgain(void) {
  assertSome("struct Cup { pub size: i64; pub tea: string; pub lid: bool; }\n"
             "fun main(): unit { let cup = Cup { size: 1, | }; }\n",
             NULL,
             "field tea: string\n"
             "field lid: bool\n");
}

static void testFieldsWrittenAfterTheCursorAreNotSuggested(void) {
  assertSome("struct Cup { pub size: i64; pub tea: string; pub lid: bool; }\n"
             "fun main(): unit {\n"
             "  let cup = Cup {\n"
             "    |\n"
             "    tea: \"mint\",\n"
             "    lid: true,\n"
             "  };\n"
             "}\n",
             NULL, "field size: i64\n");
}

static void testAFieldWrittenAsAShorthandIsNotSuggestedAgain(void) {
  assertSome(
      "struct Cup { pub size: i64; pub tea: string; pub lid: bool; }\n"
      "fun main(): unit { let tea = \"mint\"; let cup = Cup { tea, | }; }\n",
      NULL,
      "field size: i64\n"
      "field lid: bool\n");
}

static void testAFieldOfANestedLiteralIsNotWrittenInTheOuterOne(void) {
  assertSome(
      "struct Saucer { pub size: i64; }\n"
      "struct Set { pub saucer: Saucer; pub size: i64; }\n"
      "fun main(): unit { let set = Set { saucer: Saucer { size: 1 }, | }; }\n",
      NULL, "field size: i64\n");
}

static void testTheFieldsOfALiteralThatIsNotClosed(void) {
  assertSome("struct Cup { pub size: i64; pub tea: string; pub lid: bool; }\n"
             "fun main(): unit { let cup = Cup { size: 1, |\n",
             NULL,
             "field tea: string\n"
             "field lid: bool\n");
}

static void testTheValueOfAFieldIsAnExpression(void) {
  assertSome("struct Cup { pub size: i64; pub tea: string; pub lid: bool; }\n"
             "fun main(): unit { let sugar = 1; let cup = Cup { size: | }; }\n",
             " tea sugar ", "variable sugar: i64\n");
}

static void testTheFieldsOfAGenericStruct(void) {
  assertSome("fun main(): unit { let gift = Box { | }; }\n", NULL,
             "field content: Item\n");
}

static void testTheFieldsBehindAnAlias(void) {
  assertSome("type Text = Box[string];\n"
             "fun main(): unit { let gift = Text { | }; }\n",
             NULL, "field content: string\n");
}

static void testTheFieldsOfAVariant(void) {
  assertSome("enum Shape { Dot, Rect { width: f64, tall: bool } }\n"
             "fun main(): unit { let shape = Shape::Rect { | }; }\n",
             NULL,
             "field width: f64\n"
             "field tall: bool\n");
}

static void testNoFieldsOfAVariantWithoutNames(void) {
  assertSome("enum Shape { Dot, Rect { width: f64, tall: bool } }\n"
             "fun main(): unit { let shape = Shape::Dot { | }; }\n",
             NULL, "");
}

static void testTheFieldsOfAPattern(void) {
  assertSome("struct Cup { pub size: i64; pub tea: string; pub lid: bool; }\n"
             "fun main(): unit { let Cup { size, | } = Cup { size: 1, tea: "
             "\"\", lid: true }; }\n",
             NULL,
             "field tea: string\n"
             "field lid: bool\n");
}

static void testTheFieldsOfAVariantPattern(void) {
  assertSome("enum Shape { Dot, Rect { width: f64, tall: bool } }\n"
             "fun draw(shape: Shape): unit { match (shape) { Shape::Rect { "
             "width, | } => {} } }\n",
             NULL, "field tall: bool\n");
}

static void testAPrivateFieldInItsFileIsSuggested(void) {
  assertSome("fun main(): unit { let tea = Tea { | }; }\n", NULL,
             "field name: string\n"
             "field grams: i64\n");
}

static void testAPrivateFieldOfATypeInAModuleBlockIsNotSuggested(void) {
  assertSome("use self::mugs::Mug;\n"
             "module mugs { pub struct Mug { pub size: i64; glaze: string; } "
             "}\n"
             "fun main(): unit { let mug = Mug { | }; }\n",
             NULL, "field size: i64\n");
}

static void testAPrivateFieldInsideTheImplIsSuggested(void) {
  assertSome("impl Tea { pub fun mix(self): Tea { Tea { | } } }\n", NULL,
             "field name: string\n"
             "field grams: i64\n");
}

static void testTheFieldsOfSelf(void) {
  assertSome("impl Tea { pub fun mix(self): Tea { Self { | } } }\n", NULL,
             "field name: string\n"
             "field grams: i64\n");
}

static void testNoFieldsOfAnUnknownStruct(void) {
  assertSome("fun main(): unit { let coffee = Coffee { | }; }\n", NULL, "");
}

static void testALambdaInACallWithoutItsLastArgument(void) {
  assertAll("fun total(teas: [Tea]): unit {\n"
            "  teas.reduce(fun (total, tea, _, _) { tea.| }\n"
            "}\n",
            TEA_IN_ITS_FILE);
}

static void testALambdaInAClosedCallWithoutItsLastArgument(void) {
  assertAll("fun total(teas: [Tea]): unit {\n"
            "  teas.reduce(fun (total, tea, _, _) { tea.| });\n"
            "}\n",
            TEA_IN_ITS_FILE);
}

static void testALambdaTakesItsTypesFromTheArgumentBeforeIt(void) {
  assertAll("fun apply[Item](item: Item, step: fun (Item) => Item, times: "
            "i64): Item = item;\n"
            "fun main(): unit { apply(pour(1), fun (tea) { tea.| }) }\n",
            TEA_IN_ITS_FILE);
}

static void testAFunctionWithAnUnknownParameterType(void) {
  assertAll("fun serve(cup: Mug): unit { let tea = pour(1); tea.| }\n",
            TEA_IN_ITS_FILE);
}

static void testAFunctionWithoutAReturnType(void) {
  assertAll("fun serve(cup: i64) { let tea = pour(1); tea.| }\n",
            TEA_IN_ITS_FILE);
}

static void testAMethodOfAnUnknownType(void) {
  assertAll(
      "impl Mug { pub fun serve(self): unit { let tea = pour(1); tea.| } }\n",
      TEA_IN_ITS_FILE);
}

static void testAMethodOfAnUnknownTrait(void) {
  assertAll("impl Served for Size { fun serve(self): unit { let tea = pour(1); "
            "tea.| } }\n",
            TEA_IN_ITS_FILE);
}

static void testAMethodItsTraitDoesNotDeclare(void) {
  assertAll("impl Priced for Size { fun serve(self): unit { let tea = pour(1); "
            "tea.| } }\n",
            TEA_IN_ITS_FILE);
}

static void testALambdaWithAnUnknownParameterType(void) {
  assertAll("fun main(): unit { let serve = fun (cup: Mug): unit { let tea = "
            "pour(1); tea.| }; }\n",
            TEA_IN_ITS_FILE);
}

static void testSelfInAMethodOfAnUnknownTrait(void) {
  assertSome("impl Served for Tea { fun serve(self): unit { self.| } }",
             " name grams ",
             "field name: string\n"
             "field grams: i64\n");
}

// Asks at every place of a program, whole and cut off there, as it is while it
// is typed
static void testEveryPlaceHasAnAnswer(void) {
  const char *source =
      "trait A { fun a(self): i64; }\n"
      "impl A for Tea { fun a(self): i64 = self.grams; }\n"
      "fun f[T: A](x: T): Self { let (a, _) = (x.a(), Tea."
      "b);\n"
      "match (Size::Small) { Size::Large => $\"{a}\", _ => 1 "
      "}\n"
      "for (var i = 0; i < 2; i = i + 1) { x.b = [i][0]; } }\n";
  int length = (int)strlen(source);

  for (int i = 0; i <= length * 2 + 1; i++) {
    int offset = i / 2;
    bool isCut = i % 2 == 1;
    StrBuf text;

    sb_init(&text);
    sb_append_bytes(&text, source, (size_t)(isCut ? offset : length));
    sb_append_bytes(&text, "", 1);

    LspTextPosition position = {0};

    for (int j = 0; j < offset; j++) {
      position.line += source[j] == '\n' ? 1 : 0;
      position.character = source[j] == '\n' ? 0 : position.character + 1;
    }

    FileSource files = {
        .read = readProgram, .exists = programExists, .data = text.data};
    LspCompletions completions =
        lspComplete(&files, "/home/ana/shop", PROGRAM, text.data, position);

    for (int j = 0; j < completions.count; j++)
      assert(strstr(completions.items[j].label, "kirbyCompletion") == NULL);

    lspCompletionsFree(&completions);
    sb_free(&text);
  }
}

int main(void) {
  testAStruct();
  testAHalfTypedNameDoesNotFilterTheList();
  testADotAtTheEndOfALineIsNotJoinedToTheNextLine();
  testAnAssignedMember();
  testPrivateMembersInsideTheImpl();
  testPrivateMembersInsideALambdaOfAMethod();
  testPrivateMembersInsideAnImplOfAnAlias();
  testPrivateMembersInsideTheImplOfAnotherType();
  testNoPrivateMembersOfATypeInAModuleBlock();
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
  testTheVariantsOfAnEnum();
  testAHalfTypedVariant();
  testAVariantAtTheEndOfALineIsNotJoinedToTheNextLine();
  testAVariantShowsItsValues();
  testTheVariantsOfAGenericEnum();
  testTheVariantsBehindAnAlias();
  testTheVariantsOfSelf();
  testTheVariantsInAPattern();
  testTheVariantsInAnArmBeforeAnother();
  testAVariableDoesNotHideAnEnumBeforeColons();
  testNothingAfterTheColonsOfAStruct();
  testNothingAfterTheColonsOfAnUnknownName();
  testTheStaticMethodsOfAStruct();
  testPrivateStaticMethodsInsideTheImpl();
  testTheStaticMethodsOfSelf();
  testTheStaticMethodsBehindAnAlias();
  testTheStaticMethodsOfABuiltInType();
  testTheMethodsOfATrait();
  testAVariableHidesATypeBeforeADot();
  testNothingForATypeParameterBeforeADot();
  testLocalsDeclaredBeforeTheCursor();
  testParametersAndFunctions();
  testAHiddenNameIsListedOnce();
  testTypesAndTraitsInAnExpression();
  testNativesInAnExpression();
  testSelfInAMethod();
  testATopLevelVariableIsNotInItsOwnValue();
  testATopLevelVariableIsInALambdaOfItsOwnValue();
  testAnUnderscoreIsNotListed();
  testKeywordsInAnExpression();
  testKeywordsAtTheStartOfAStatement();
  testKeywordsOfAStatementBeforeAnother();
  testBreakAndContinueInALoop();
  testBreakIsNotInAFunctionInsideALoop();
  testElseAfterAnIf();
  testElseAfterAnElseIf();
  testNoElseAfterAnElse();
  testKeywordsInAMatchArm();
  testNamesInsideAString();
  testNamesInAnUnfinishedCall();
  testOnlyTypesInAnAnnotation();
  testATypeParameterInAnAnnotation();
  testNeverInAReturnType();
  testNeverIsNotInATypeArgument();
  testSelfInATypeOfAnImpl();
  testOnlyTraitsInABound();
  testOnlyTraitsForASupertrait();
  testTraitsAndTypesAfterImpl();
  testOnlyTypesAfterFor();
  testAPatternOfAnArm();
  testKeywordsAtTheTopLevel();
  testKeywordsInAnImpl();
  testKeywordsAfterPubInAnImpl();
  testKeywordsInATrait();
  testKeywordsInAStruct();
  testNothingForTheNameOfANewVariable();
  testNothingForTheNameOfANewFunction();
  testNothingForTheNameOfANewParameter();
  testNothingForTheNameOfANewStruct();
  testNothingForTheNameOfANewMethod();
  testNothingForTheNameOfANewField();
  testNothingForTheNameOfANewVariant();
  testNothingForANewNameInADestructuringLet();
  testTheFieldsOfALiteral();
  testAWrittenFieldIsNotSuggestedAgain();
  testFieldsWrittenAfterTheCursorAreNotSuggested();
  testAFieldWrittenAsAShorthandIsNotSuggestedAgain();
  testAFieldOfANestedLiteralIsNotWrittenInTheOuterOne();
  testTheFieldsOfALiteralThatIsNotClosed();
  testTheValueOfAFieldIsAnExpression();
  testTheFieldsOfAGenericStruct();
  testTheFieldsBehindAnAlias();
  testTheFieldsOfAVariant();
  testNoFieldsOfAVariantWithoutNames();
  testTheFieldsOfAPattern();
  testTheFieldsOfAVariantPattern();
  testAPrivateFieldInItsFileIsSuggested();
  testAPrivateFieldOfATypeInAModuleBlockIsNotSuggested();
  testAPrivateFieldInsideTheImplIsSuggested();
  testTheFieldsOfSelf();
  testNoFieldsOfAnUnknownStruct();
  testALambdaInACallWithoutItsLastArgument();
  testALambdaInAClosedCallWithoutItsLastArgument();
  testALambdaTakesItsTypesFromTheArgumentBeforeIt();
  testAFunctionWithAnUnknownParameterType();
  testAFunctionWithoutAReturnType();
  testAMethodOfAnUnknownType();
  testAMethodOfAnUnknownTrait();
  testAMethodItsTraitDoesNotDeclare();
  testALambdaWithAnUnknownParameterType();
  testSelfInAMethodOfAnUnknownTrait();
  testEveryPlaceHasAnAnswer();
  return 0;
}
