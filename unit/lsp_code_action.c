#undef NDEBUG

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/lsp_code_action.h"
#include "../src/strbuf.h"

#define PROGRAM "/home/ana/shop/main.krb"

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

// Adds the text of `source` from `from` to `to` and gives the place after it
static LspTextPosition appendUpTo(StrBuf *text, const char *from,
                                  const char *to) {
  LspTextPosition position = {0};

  sb_append_bytes(text, from, (size_t)(to - from));

  for (const char *at = text->data; *at != '\0'; at++) {
    if (*at == '\n')
      position = (LspTextPosition){position.line + 1, 0};
    else
      position.character++;
  }

  return position;
}

// The program without its marks: a selection between `«` and `»`, or a cursor
// at `‸`
static StrBuf withoutMarks(const char *source, LspTextRange *range) {
  StrBuf text;
  const char *open = strstr(source, "«");
  const char *cursor = strstr(source, "‸");

  sb_init(&text);

  if (open != NULL) {
    const char *selected = open + strlen("«");
    const char *close = strstr(selected, "»");
    assert(close != NULL);

    range->start = appendUpTo(&text, source, open);
    range->end = appendUpTo(&text, selected, close);
    sb_append(&text, close + strlen("»"));
  } else {
    assert(cursor != NULL);
    range->start = appendUpTo(&text, source, cursor);
    range->end = range->start;
    sb_append(&text, cursor + strlen("‸"));
  }

  return text;
}

// `text` with the edits, which are in the order of the text
static StrBuf edited(const char *text, const LspFileEdits *edits) {
  StrBuf result;
  int copied = 0;

  sb_init(&result);

  for (int i = 0; i < edits->count; i++) {
    const LspFileEdit *edit = &edits->items[i];
    int start = lspByteOffsetFromPosition(text, edit->range.start);

    assert(strcmp(edit->path, PROGRAM) == 0);
    assert(start >= copied);
    sb_append_bytes(&result, text + copied, (size_t)(start - copied));
    sb_append(&result, edit->newText);
    copied = lspByteOffsetFromPosition(text, edit->range.end);
  }

  sb_append(&result, text + copied);
  return result;
}

static LspActions actionsFor(char *text, LspTextRange range) {
  FileSource files = {
      .read = readProgram, .exists = programExists, .data = text};
  LspActionQuery query = {.fileSource = &files,
                          .root = "/home/ana/shop",
                          .path = PROGRAM,
                          .text = text,
                          .range = range,
                          .kinds = LSP_ACTION_QUICK_FIX | LSP_ACTION_EXTRACT};

  return lspCodeActions(&query);
}

static const LspAction *actionCalled(const LspActions *actions,
                                     const char *title) {
  for (int i = 0; i < actions->count; i++) {
    if (strcmp(actions->items[i].title, title) == 0)
      return &actions->items[i];
  }

  return NULL;
}

// Asks for actions on the marked part of `before`, and compares the program
// after the one called `title` with `after`
static void assertChange(const char *title, const char *before,
                         const char *after) {
  LspTextRange range;
  StrBuf text = withoutMarks(before, &range);
  LspActions actions = actionsFor(text.data, range);
  const LspAction *action = actionCalled(&actions, title);

  if (action == NULL)
    fprintf(stderr, "'%s' is not offered for:\n%s", title, before);

  assert(action != NULL);

  StrBuf actual = edited(text.data, &action->edits);

  if (strcmp(actual.data, after) != 0)
    fprintf(stderr, "expected:\n%sactual:\n%s", after, actual.data);

  assert(strcmp(actual.data, after) == 0);

  // The place to rename is the name after the `let`, or of the called function
  if (action->hasName) {
    const char *name =
        actual.data + lspByteOffsetFromPosition(actual.data, action->name);
    assert(strncmp(name - strlen("let "), "let ", strlen("let ")) == 0 ||
           strncmp(name, "extracted", strlen("extracted")) == 0);
  }

  sb_free(&actual);
  lspActionsFree(&actions);
  sb_free(&text);
}

static void assertNotOffered(const char *title, const char *source) {
  LspTextRange range;
  StrBuf text = withoutMarks(source, &range);
  LspActions actions = actionsFor(text.data, range);

  if (actionCalled(&actions, title) != NULL)
    fprintf(stderr, "'%s' is offered for:\n%s", title, source);

  assert(actionCalled(&actions, title) == NULL);

  lspActionsFree(&actions);
  sb_free(&text);
}

static void testTheLetGoesOnTheLineBeforeTheStatement(void) {
  assertChange("Extract variable",
               "fun total(price: i64, cups: i64, tip: i64): i64 {\n"
               "  return «price * cups» + tip;\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(total(4, 3, 2)); }\n",
               "fun total(price: i64, cups: i64, tip: i64): i64 {\n"
               "  let value: i64 = price * cups;\n"
               "  return value + tip;\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(total(4, 3, 2)); }\n");
}

static void testANumberKeepsTheTypeItHad(void) {
  assertChange("Extract variable",
               "fun half_price(price: f64): f64 {\n"
               "  return price / «2»;\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(half_price(9)); }\n",
               "fun half_price(price: f64): f64 {\n"
               "  let value: f64 = 2;\n"
               "  return price / value;\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(half_price(9)); }\n");
}

static void testAWholeStatementBecomesTheLet(void) {
  assertChange("Extract variable",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  «cups * 4»;\n"
               "  @println(\"ordered\");\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  let value: i64 = cups * 4;\n"
               "  @println(\"ordered\");\n"
               "}\n");
}

static void testTheValueOfABlockGoesUnderTheLet(void) {
  assertChange("Extract variable",
               "fun total(price: i64, cups: i64): i64 {\n"
               "  «price * cups»\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(total(4, 3)); }\n",
               "fun total(price: i64, cups: i64): i64 {\n"
               "  let value: i64 = price * cups;\n"
               "  value\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(total(4, 3)); }\n");
}

static void testALoopConditionGoesBeforeTheLoop(void) {
  assertChange("Extract variable",
               "fun main(): unit {\n"
               "  var poured = 0;\n"
               "\n"
               "  while («poured < 3») {\n"
               "    poured = poured + 1;\n"
               "    break;\n"
               "  }\n"
               "\n"
               "  @println(poured);\n"
               "}\n",
               "fun main(): unit {\n"
               "  var poured = 0;\n"
               "\n"
               "  let value: bool = poured < 3;\n"
               "  while (value) {\n"
               "    poured = poured + 1;\n"
               "    break;\n"
               "  }\n"
               "\n"
               "  @println(poured);\n"
               "}\n");
}

static void testTheConditionOfAnElseIfGoesBeforeTheWholeIf(void) {
  assertChange("Extract variable",
               "fun size_name(ml: i64): string {\n"
               "  if (ml > 400) {\n"
               "    return \"large\";\n"
               "  } else if («ml * 2» > 400) {\n"
               "    return \"medium\";\n"
               "  }\n"
               "\n"
               "  return \"small\";\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(size_name(250)); }\n",
               "fun size_name(ml: i64): string {\n"
               "  let value: i64 = ml * 2;\n"
               "  if (ml > 400) {\n"
               "    return \"large\";\n"
               "  } else if (value > 400) {\n"
               "    return \"medium\";\n"
               "  }\n"
               "\n"
               "  return \"small\";\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(size_name(250)); }\n");
}

static void testAMatchArmWithoutBracesGetsThem(void) {
  assertChange("Extract variable",
               "fun refill(ml: Option[i64]): i64 {\n"
               "  return match (ml) {\n"
               "    Option::Some(amount) => «amount * 2» + 10,\n"
               "    Option::None => 0,\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(refill(Option::Some(100))); }\n",
               "fun refill(ml: Option[i64]): i64 {\n"
               "  return match (ml) {\n"
               "    Option::Some(amount) => { let value: i64 = amount * 2; "
               "value + 10 },\n"
               "    Option::None => 0,\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(refill(Option::Some(100))); }\n");
}

static void testABranchWithoutBracesGetsThem(void) {
  assertChange(
      "Extract variable",
      "fun main(): unit {\n"
      "  var visits = 1;\n"
      "  let is_open = true;\n"
      "\n"
      "  if (is_open) visits = «visits + 1»;\n"
      "\n"
      "  @println(visits);\n"
      "}\n",
      "fun main(): unit {\n"
      "  var visits = 1;\n"
      "  let is_open = true;\n"
      "\n"
      "  if (is_open) { let value: i64 = visits + 1; visits = value; }\n"
      "\n"
      "  @println(visits);\n"
      "}\n");
}

static void testAFunctionBodyWrittenWithAnEqualsSignGetsBraces(void) {
  assertChange("Extract variable",
               "fun total(price: i64, cups: i64): i64 = «price * cups» + 1;\n"
               "\n"
               "fun main(): unit { @println(total(4, 3)); }\n",
               "fun total(price: i64, cups: i64): i64 = { let value: i64 = "
               "price * cups; value + 1 };\n"
               "\n"
               "fun main(): unit { @println(total(4, 3)); }\n");
}

static void testAShorthandFieldIsWrittenOut(void) {
  assertChange("Extract variable",
               "struct Order { pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  let order = Order { «cups» };\n"
               "\n"
               "  @println(order.cups);\n"
               "}\n",
               "struct Order { pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  let value: i64 = cups;\n"
               "  let order = Order { cups: value };\n"
               "\n"
               "  @println(order.cups);\n"
               "}\n");
}

static void testAnExpressionInsideAStringGoesBeforeTheStatement(void) {
  assertChange("Extract variable",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  @println($\"Total: {«cups * 4»}\");\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  let value: i64 = cups * 4;\n"
               "  @println($\"Total: {value}\");\n"
               "}\n");
}

static void testANameDeclaredLaterInTheFunctionIsTaken(void) {
  assertChange("Extract variable",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  @println(«cups * 4» + 1);\n"
               "\n"
               "  let value = \"closed\";\n"
               "  @println(value);\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  let value2: i64 = cups * 4;\n"
               "  @println(value2 + 1);\n"
               "\n"
               "  let value = \"closed\";\n"
               "  @println(value);\n"
               "}\n");
}

static void testATopLevelValueGoesBeforeItsDeclaration(void) {
  assertChange("Extract variable",
               "let POT_ML: i64 = «250 * 4» + 50;\n"
               "\n"
               "fun main(): unit { @println(POT_ML); }\n",
               "let value: i64 = 250 * 4;\n"
               "let POT_ML: i64 = value + 50;\n"
               "\n"
               "fun main(): unit { @println(POT_ML); }\n");
}

static void testBlanksAroundTheSelectionAreLeftOut(void) {
  assertChange("Extract variable",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  @println(« cups * 4 »);\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  let value: i64 = cups * 4;\n"
               "  @println( value );\n"
               "}\n");
}

static void testAStatementThatSharesItsLineGetsASpace(void) {
  assertChange(
      "Extract variable", "fun main(): unit { @println(«4 * 3» + 1); }\n",
      "fun main(): unit { let value: i64 = 4 * 3; @println(value + 1); "
      "}\n");
}

static void testABranchWithAnElseKeepsItsSemicolonInside(void) {
  assertChange("Extract variable",
               "fun main(): unit {\n"
               "  var cups = 1;\n"
               "  if (cups > 3) cups = «cups * 2»; else cups = 5;\n"
               "}\n",
               "fun main(): unit {\n"
               "  var cups = 1;\n"
               "  if (cups > 3) { let value: i64 = cups * 2; cups = value; } "
               "else cups = 5;\n"
               "}\n");
}

static void testABranchThatIsAValueStaysAValue(void) {
  assertChange(
      "Extract variable",
      "fun price(cups: i64): i64 {\n"
      "  return if (cups > 3) «cups * 2» + 1 else 5;\n"
      "}\n",
      "fun price(cups: i64): i64 {\n"
      "  return if (cups > 3) { let value: i64 = cups * 2; value + 1 } "
      "else 5;\n"
      "}\n");
}

static void testALoopBodyWithoutBracesGetsThem(void) {
  assertChange(
      "Extract variable",
      "fun main(): unit {\n"
      "  var cups = 1;\n"
      "  while (cups < 9) cups = «cups * 2»;\n"
      "}\n",
      "fun main(): unit {\n"
      "  var cups = 1;\n"
      "  while (cups < 9) { let value: i64 = cups * 2; cups = value; }\n"
      "}\n");
}

static void testAWholeBranchBecomesTheLet(void) {
  assertChange("Extract variable",
               "fun pour(cups: i64): i64 = cups;\n"
               "fun main(): unit { if (true) «pour(2) + 1»; }\n",
               "fun pour(cups: i64): i64 = cups;\n"
               "fun main(): unit { if (true) { let value: i64 = pour(2) + 1; } "
               "}\n");
}

static void testAStatementInALambdaStaysInTheLambda(void) {
  assertChange("Extract variable",
               "fun main(): unit {\n"
               "  let refill = fun (cups: i64): i64 {\n"
               "    return «cups * 2» + 1;\n"
               "  };\n"
               "  @println(refill(2));\n"
               "}\n",
               "fun main(): unit {\n"
               "  let refill = fun (cups: i64): i64 {\n"
               "    let value: i64 = cups * 2;\n"
               "    return value + 1;\n"
               "  };\n"
               "  @println(refill(2));\n"
               "}\n");
}

static void testATopLevelFunctionTakesTheName(void) {
  assertChange("Extract variable",
               "fun value(): i64 = 3;\n"
               "fun main(): unit { @println(«4 * 3» + value()); }\n",
               "fun value(): i64 = 3;\n"
               "fun main(): unit { let value2: i64 = 4 * 3; @println(value2 + "
               "value()); }\n");
}

static void testANameOfAnotherFunctionIsFree(void) {
  assertChange("Extract variable",
               "fun pour(value: i64): i64 = value;\n"
               "fun main(): unit { @println(«4 * 3» + pour(1)); }\n",
               "fun pour(value: i64): i64 = value;\n"
               "fun main(): unit { let value: i64 = 4 * 3; @println(value + "
               "pour(1)); }\n");
}

static void testTheNumberInAPatternIsNotOffered(void) {
  assertNotOffered("Extract variable",
                   "fun label(cups: i64): string {\n"
                   "  return match (cups) { «0» => \"none\", _ => \"some\" };\n"
                   "}\n");
}

static void testTextInAStringThatIsAlsoANameIsNotOffered(void) {
  assertNotOffered("Extract variable", "fun main(): unit {\n"
                                       "  let tea = \"Oolong\";\n"
                                       "  @println($\"«tea» {tea}\");\n"
                                       "}\n");
}

static void testNothingSelectedIsNotOffered(void) {
  assertNotOffered("Extract variable", "fun main(): unit { let cups = ‸3; }\n");
}

static void testAnUnknownTypeIsNotOffered(void) {
  assertNotOffered("Extract variable",
                   "fun main(): unit { @println(«missing» + 1); }\n");
}

static void testPartOfASumIsNotOffered(void) {
  assertNotOffered("Extract variable",
                   "fun total(price: i64, cups: i64, tip: i64): i64 { return "
                   "price + «cups + tip»; }\n");
}

static void testTheTargetOfAnAssignmentIsNotOffered(void) {
  assertNotOffered("Extract variable",
                   "struct Order { pub var cups: i64; }\n"
                   "fun refill(order: Order): unit { «order.cups» = 4; }\n");
}

static void testACallThatGivesNoValueIsNotOffered(void) {
  assertNotOffered("Extract variable",
                   "fun main(): unit { «@println(\"open\")»; }\n");
}

static void testTheNameOfAFunctionBeingCalledIsNotOffered(void) {
  assertNotOffered("Extract variable",
                   "fun total(cups: i64): i64 = cups * 4;\n"
                   "fun main(): unit { @println(«total»(3)); }\n");
}

static void testTheIfAfterAnElseIsNotOffered(void) {
  assertNotOffered(
      "Extract variable",
      "fun size_name(ml: i64): string { if (ml > 400) { \"large\" } else «if "
      "(ml > 200) { \"medium\" } else { \"small\" }» }\n");
}

static void testWordsInsideAStringIsNotOffered(void) {
  assertNotOffered("Extract variable",
                   "fun main(): unit { @println($\"«Total» {3}\"); }\n");
}

static void testACounterInTheHeaderOfItsLoopIsNotOffered(void) {
  assertNotOffered("Extract variable",
                   "fun main(): unit { for (var cup = 0; «cup < 3»; cup = cup "
                   "+ 1) { @println(cup); } }\n");
}

// Declarations the tests of the names share
#define MENU                                                                   \
  "struct Menu { pub price: i64; }\n"                                          \
  "struct LineItem { pub cups: i64; }\n"                                       \
  "struct Match { pub cups: i64; }\n"                                          \
  "struct Order { pub cups: i64; }\n"                                          \
  "trait Priced { fun cost(self, tip: i64): i64; }\n"                          \
  "impl Priced for Order { fun cost(self, tip: i64): i64 = tip; }\n"           \
  "impl Order {\n"                                                             \
  "  pub fun new(cups: i64): Order = Order { cups };\n"                        \
  "  pub fun total(self): i64 = self.cups * 4;\n"                              \
  "  pub fun add(self, extra: i64): i64 = self.cups + extra;\n"                \
  "}\n"                                                                        \
  "fun charge(amount: i64): i64 = amount;\n"                                   \
  "fun order_number(): i64 = 7;\n"                                             \
  "fun serve(menu: Menu, is_open: bool): unit {\n"

// Extracts the marked part of `line`, a line of a function that has a `menu`
// and an `is_open`, and compares the name of the new variable
static void assertName(const char *line, const char *expected) {
  StrBuf source;
  LspTextRange range;

  sb_init(&source);
  sb_appendf(&source, "%s  %s\n}\n", MENU, line);

  StrBuf text = withoutMarks(source.data, &range);
  LspActions actions = actionsFor(text.data, range);
  const LspAction *action = actionCalled(&actions, "Extract variable");
  char start[64];

  snprintf(start, sizeof(start), "let %s: ", expected);

  if (action == NULL)
    fprintf(stderr, "nothing is offered for: %s\n", line);

  assert(action != NULL);

  const char *written = action->edits.items[0].newText;

  if (strncmp(written, start, strlen(start)) != 0)
    fprintf(stderr, "expected '%s' for: %s\nactual: %s\n", start, line,
            written);

  assert(strncmp(written, start, strlen(start)) == 0);

  lspActionsFree(&actions);
  sb_free(&text);
  sb_free(&source);
}

static void testAnArgumentIsNamedAfterItsParameter(void) {
  assertName("charge(«menu.price * 2»);", "amount");
}

static void testAnArgumentThatIsACallIsNamedAfterItsParameter(void) {
  assertName("charge(«order_number()»);", "amount");
}

static void testAnArgumentOfAMethodIsNamedAfterItsParameter(void) {
  assertName("Order.new(2).add(«menu.price * 2»);", "extra");
}

static void testTheValueOfATraitCallIsNotAnArgument(void) {
  assertName("Priced.cost(«Order.new(2)», 3);", "order");
}

static void testAnArgumentOfATraitCallIsNamedAfterItsParameter(void) {
  assertName("Priced.cost(Order.new(2), «menu.price * 2»);", "tip");
}

static void testACallIsNamedAfterItsMethod(void) {
  assertName("@println(«Order.new(2).total()» * 2);", "total");
}

static void testACallOfAFunctionGetsANumber(void) {
  assertName("@println(«order_number()» + 1);", "order_number2");
}

static void testANativeCallIsNamedWithoutItsSign(void) {
  assertName("@println(«@str_len(\"Oolong\")» + 1);", "str_len");
}

static void testACallOfNewIsNamedAfterItsType(void) {
  assertName("@println(«Order.new(2)».cups);", "order");
}

static void testAStructIsNamedInSnakeCase(void) {
  assertName("@println((«if (is_open) { LineItem { cups: 1 } } else { LineItem "
             "{ cups: 2 } }»).cups);",
             "line_item");
}

static void testAFieldIsNamedAfterItself(void) {
  assertName("@println(«menu.price» + 1);", "price");
}

static void testATypeCalledAsAKeywordGivesNoName(void) {
  assertName("@println((«Match { cups: 1 }»).cups);", "value");
}

static void testATakenParameterNameGetsANumber(void) {
  assertName("let amount = 1; charge(«menu.price * 2»);", "amount2");
}

static void testStatementsBecomeAFunctionWithParameters(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  let price = 4;\n"
               "\n"
               "  «@println(\"Receipt\");\n"
               "  @println(cups * price);»\n"
               "\n"
               "  @println(\"Thank you\");\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  let price = 4;\n"
               "\n"
               "  extracted(cups, price);\n"
               "\n"
               "  @println(\"Thank you\");\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64, price: i64): unit {\n"
               "  @println(\"Receipt\");\n"
               "  @println(cups * price);\n"
               "}\n");
}

static void testAVariableUsedAfterwardsIsReturned(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  «let subtotal = cups * 4;»\n"
               "\n"
               "  @println(subtotal);\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  let subtotal = extracted(cups);\n"
               "\n"
               "  @println(subtotal);\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): i64 {\n"
               "  let subtotal = cups * 4;\n"
               "\n"
               "  return subtotal;\n"
               "}\n");
}

static void testAReturnedVariableThatIsAssignedLaterIsAVar(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  «var total = cups * 4;»\n"
               "  total = total + 1;\n"
               "\n"
               "  @println(total);\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  var total = extracted(cups);\n"
               "  total = total + 1;\n"
               "\n"
               "  @println(total);\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): i64 {\n"
               "  var total = cups * 4;\n"
               "\n"
               "  return total;\n"
               "}\n");
}

static void testAnOuterVariableThatIsAssignedIsAssignedAgain(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  var total = 2;\n"
               "\n"
               "  «total = total + cups * 4;»\n"
               "\n"
               "  @println(total);\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  var total = 2;\n"
               "\n"
               "  total = extracted(cups, total);\n"
               "\n"
               "  @println(total);\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64, total: i64): i64 {\n"
               "  total = total + cups * 4;\n"
               "\n"
               "  return total;\n"
               "}\n");
}

static void testSeveralValuesAreReturnedAsATuple(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  var total = 2;\n"
               "\n"
               "  «total = total + cups * 4;\n"
               "  let tip = total / 10;»\n"
               "\n"
               "  @println(total);\n"
               "  @println(tip);\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "  var total = 2;\n"
               "\n"
               "  let (new_total, tip) = extracted(cups, total);\n"
               "  total = new_total;\n"
               "\n"
               "  @println(total);\n"
               "  @println(tip);\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64, total: i64): (i64, i64) {\n"
               "  total = total + cups * 4;\n"
               "  let tip = total / 10;\n"
               "\n"
               "  return (total, tip);\n"
               "}\n");
}

static void testAVariableTheNextPassOfALoopReadsIsReturned(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  var poured = 0;\n"
               "\n"
               "  while (poured < 3) {\n"
               "    «poured = poured + 1;»\n"
               "  }\n"
               "\n"
               "  @println(\"full\");\n"
               "}\n",
               "fun main(): unit {\n"
               "  var poured = 0;\n"
               "\n"
               "  while (poured < 3) {\n"
               "    poured = extracted(poured);\n"
               "  }\n"
               "\n"
               "  @println(\"full\");\n"
               "}\n"
               "\n"
               "fun extracted(poured: i64): i64 {\n"
               "  poured = poured + 1;\n"
               "\n"
               "  return poured;\n"
               "}\n");
}

static void testLinesThatAlwaysReturn(void) {
  assertChange("Extract function",
               "fun price(cups: i64): i64 {\n"
               "  «if (cups == 0) {\n"
               "    return 0;\n"
               "  }\n"
               "\n"
               "  return cups * 4;»\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(3)); }\n",
               "fun price(cups: i64): i64 {\n"
               "  return extracted(cups);\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): i64 {\n"
               "  if (cups == 0) {\n"
               "    return 0;\n"
               "  }\n"
               "\n"
               "  return cups * 4;\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(3)); }\n");
}

static void testTheLastValueOfAFunction(void) {
  assertChange("Extract function",
               "fun price(cups: i64): i64 {\n"
               "  «let subtotal = cups * 4;\n"
               "  subtotal + 1»\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(3)); }\n",
               "fun price(cups: i64): i64 {\n"
               "  extracted(cups)\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): i64 {\n"
               "  let subtotal = cups * 4;\n"
               "  subtotal + 1\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(3)); }\n");
}

static void testCommentsAndAStringOverSeveralLinesAreKept(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  if (true) {\n"
               "    «// Shown at the door\n"
               "    @println(\"Open\n"
               "  from nine\");»\n"
               "  }\n"
               "}\n",
               "fun main(): unit {\n"
               "  if (true) {\n"
               "    extracted();\n"
               "  }\n"
               "}\n"
               "\n"
               "fun extracted(): unit {\n"
               "  // Shown at the door\n"
               "  @println(\"Open\n"
               "  from nine\");\n"
               "}\n");
}

static void testTheSemicolonAfterAMatchGoesWithIt(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  «match (cups) {\n"
               "    0 => @println(\"none\"),\n"
               "    _ => @println(\"some\"),\n"
               "  }»;\n"
               "\n"
               "  @println(\"done\");\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  extracted(cups);\n"
               "\n"
               "  @println(\"done\");\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): unit {\n"
               "  match (cups) {\n"
               "    0 => @println(\"none\"),\n"
               "    _ => @println(\"some\"),\n"
               "  };\n"
               "}\n");
}

static void testATypeParameterIsCopiedWithItsBound(void) {
  assertChange(
      "Extract function",
      "fun announce[Item: Display, Count](item: Item, count: Count): unit {\n"
      "  «@println(item.to_string());»\n"
      "  @println(\"ready\");\n"
      "}\n"
      "\n"
      "fun main(): unit { announce(\"Oolong\", 2); }\n",
      "fun announce[Item: Display, Count](item: Item, count: Count): unit {\n"
      "  extracted(item);\n"
      "  @println(\"ready\");\n"
      "}\n"
      "\n"
      "fun extracted[Item: Display](item: Item): unit {\n"
      "  @println(item.to_string());\n"
      "}\n"
      "\n"
      "fun main(): unit { announce(\"Oolong\", 2); }\n");
}

static void testTheNameOfANewFunctionThatIsTakenGetsANumber(void) {
  assertChange("Extract function",
               "fun extracted(): i64 = 3;\n"
               "\n"
               "fun main(): unit {\n"
               "  «@println(\"Receipt\");»\n"
               "  @println(extracted());\n"
               "}\n",
               "fun extracted(): i64 = 3;\n"
               "\n"
               "fun main(): unit {\n"
               "  extracted2();\n"
               "  @println(extracted());\n"
               "}\n"
               "\n"
               "fun extracted2(): unit {\n"
               "  @println(\"Receipt\");\n"
               "}\n");
}

static void testAReturnedTupleWithAVariableThatIsAssignedLaterIsAVar(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  «let cups = 3;\n"
               "  var tip = cups / 2;»\n"
               "  tip = tip + 1;\n"
               "\n"
               "  @println(cups + tip);\n"
               "}\n",
               "fun main(): unit {\n"
               "  var (cups, tip) = extracted();\n"
               "  tip = tip + 1;\n"
               "\n"
               "  @println(cups + tip);\n"
               "}\n"
               "\n"
               "fun extracted(): (i64, i64) {\n"
               "  let cups = 3;\n"
               "  var tip = cups / 2;\n"
               "\n"
               "  return (cups, tip);\n"
               "}\n");
}

static void testACounterThatTheBodyOfItsLoopChangesIsReturned(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  for (var cup = 0; cup < 9; cup = cup + 1) {\n"
               "    «cup = cup + 2;»\n"
               "  }\n"
               "}\n",
               "fun main(): unit {\n"
               "  for (var cup = 0; cup < 9; cup = cup + 1) {\n"
               "    cup = extracted(cup);\n"
               "  }\n"
               "}\n"
               "\n"
               "fun extracted(cup: i64): i64 {\n"
               "  cup = cup + 2;\n"
               "\n"
               "  return cup;\n"
               "}\n");
}

static void testAVariableThatIsOnlyAssignedInTheSelectionIsNotReturned(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  var total = 2;\n"
               "\n"
               "  «total = total + 1;\n"
               "  @println(total);»\n"
               "}\n",
               "fun main(): unit {\n"
               "  var total = 2;\n"
               "\n"
               "  extracted(total);\n"
               "}\n"
               "\n"
               "fun extracted(total: i64): unit {\n"
               "  total = total + 1;\n"
               "  @println(total);\n"
               "}\n");
}

static void testAnEarlyReturnAtTheEndOfAFunction(void) {
  assertChange("Extract function",
               "fun greet(cups: i64): unit {\n"
               "  @println(\"Welcome\");\n"
               "\n"
               "  «if (cups == 0) {\n"
               "    return;\n"
               "  }\n"
               "\n"
               "  @println(cups);»\n"
               "}\n"
               "\n"
               "fun main(): unit { greet(0); }\n",
               "fun greet(cups: i64): unit {\n"
               "  @println(\"Welcome\");\n"
               "\n"
               "  return extracted(cups);\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): unit {\n"
               "  if (cups == 0) {\n"
               "    return;\n"
               "  }\n"
               "\n"
               "  @println(cups);\n"
               "}\n"
               "\n"
               "fun main(): unit { greet(0); }\n");
}

static void testAnEarlyReturnBeforeTheValueOfAFunction(void) {
  assertChange("Extract function",
               "fun price(cups: i64): i64 {\n"
               "  «if (cups == 0) {\n"
               "    return 0;\n"
               "  }\n"
               "\n"
               "  cups * 4»\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(3)); }\n",
               "fun price(cups: i64): i64 {\n"
               "  extracted(cups)\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): i64 {\n"
               "  if (cups == 0) {\n"
               "    return 0;\n"
               "  }\n"
               "\n"
               "  cups * 4\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(3)); }\n");
}

static void testLinesOfALambdaThatAlwaysReturn(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  let price = fun (cups: i64): i64 {\n"
               "    «return cups * 4;»\n"
               "  };\n"
               "\n"
               "  @println(price(3));\n"
               "}\n",
               "fun main(): unit {\n"
               "  let price = fun (cups: i64): i64 {\n"
               "    return extracted(cups);\n"
               "  };\n"
               "\n"
               "  @println(price(3));\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): i64 {\n"
               "  return cups * 4;\n"
               "}\n");
}

static void testAReturnInsideALambdaStaysInTheLambda(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  «let price = fun (cups: i64): i64 { return cups * 4; };\n"
               "  @println(price(3));»\n"
               "  @println(\"done\");\n"
               "}\n",
               "fun main(): unit {\n"
               "  extracted();\n"
               "  @println(\"done\");\n"
               "}\n"
               "\n"
               "fun extracted(): unit {\n"
               "  let price = fun (cups: i64): i64 { return cups * 4; };\n"
               "  @println(price(3));\n"
               "}\n");
}

static void testAWholeLoopWithItsBreak(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  «while (true) {\n"
               "    @println(cups);\n"
               "    break;\n"
               "  }»\n"
               "}\n",
               "fun main(): unit {\n"
               "  let cups = 3;\n"
               "\n"
               "  extracted(cups);\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): unit {\n"
               "  while (true) {\n"
               "    @println(cups);\n"
               "    break;\n"
               "  }\n"
               "}\n");
}

static void testALocalFunctionBecomesAParameter(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  fun double(cups: i64): i64 = cups * 2;\n"
               "\n"
               "  «@println(double(3));»\n"
               "}\n",
               "fun main(): unit {\n"
               "  fun double(cups: i64): i64 = cups * 2;\n"
               "\n"
               "  extracted(double);\n"
               "}\n"
               "\n"
               "fun extracted(double: fun (i64) => i64): unit {\n"
               "  @println(double(3));\n"
               "}\n");
}

static void testTheNewFunctionIsIndentedAsTheCodeAroundIt(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "    if (true) {\n"
               "        «if (true) {\n"
               "            @println(\"open\");\n"
               "        }»\n"
               "    }\n"
               "}\n",
               "fun main(): unit {\n"
               "    if (true) {\n"
               "        extracted();\n"
               "    }\n"
               "}\n"
               "\n"
               "fun extracted(): unit {\n"
               "    if (true) {\n"
               "        @println(\"open\");\n"
               "    }\n"
               "}\n");
}

static void testStatementsOnOneLineGetLinesOfTheirOwn(void) {
  assertChange("Extract function",
               "fun main(): unit { let cups = 3; «@println(cups);» "
               "@println(\"done\"); }\n",
               "fun main(): unit { let cups = 3; extracted(cups); "
               "@println(\"done\"); }\n"
               "\n"
               "fun extracted(cups: i64): unit {\n"
               "  @println(cups);\n"
               "}\n");
}

static void testACommentAfterTheFunctionStaysWithIt(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  «@println(\"open\");»\n"
               "} // Runs at nine\n"
               "\n"
               "let POT_ML = 250;\n",
               "fun main(): unit {\n"
               "  extracted();\n"
               "} // Runs at nine\n"
               "\n"
               "fun extracted(): unit {\n"
               "  @println(\"open\");\n"
               "}\n"
               "\n"
               "let POT_ML = 250;\n");
}

static void testATypeParameterThatACopiedBoundNamesIsCopiedToo(void) {
  assertChange("Extract function",
               "trait Holds[T] { fun first(self): T; }\n"
               "\n"
               "fun show[Item, Shelf: Holds[Item]](shelf: Shelf): unit {\n"
               "  «let item = shelf.first();»\n"
               "  @println(\"ready\");\n"
               "}\n",
               "trait Holds[T] { fun first(self): T; }\n"
               "\n"
               "fun show[Item, Shelf: Holds[Item]](shelf: Shelf): unit {\n"
               "  extracted(shelf);\n"
               "  @println(\"ready\");\n"
               "}\n"
               "\n"
               "fun extracted[Item, Shelf: Holds[Item]](shelf: Shelf): unit {\n"
               "  let item = shelf.first();\n"
               "}\n");
}

static void testAReturnOnOnlySomePathsIsNotOffered(void) {
  assertNotOffered("Extract function", "fun price(cups: i64): i64 {\n"
                                       "  «if (cups == 0) { return 0; }»\n"
                                       "  return cups * 4;\n"
                                       "}\n");
}

static void testABreakOfALoopOutsideIsNotOffered(void) {
  assertNotOffered("Extract function", "fun main(): unit { while (true) { "
                                       "«@println(\"pouring\"); break;» } }\n");
}

static void testAVariableThatALambdaSharesIsNotOffered(void) {
  assertNotOffered("Extract function",
                   "fun main(): unit {\n"
                   "  var served = 0;\n"
                   "  let serve = fun () { served = served + 1; };\n"
                   "  «serve();\n"
                   "  @println(served);»\n"
                   "}\n");
}

static void testPartOfAStatementIsNotOffered(void) {
  assertNotOffered("Extract function",
                   "fun main(): unit { let cups = 3; «@println(cups»); }\n");
}

static void testAVariableWithNoValueYetIsNotOffered(void) {
  assertNotOffered("Extract function", "fun main(): unit {\n"
                                       "  var label: string;\n"
                                       "  «label = \"open\";»\n"
                                       "  @println(label);\n"
                                       "}\n");
}

static void testAValueAndAVariableTogetherIsNotOffered(void) {
  assertNotOffered("Extract function", "fun main(): unit {\n"
                                       "  var served = 0;\n"
                                       "  let label = {\n"
                                       "    «served = served + 1;\n"
                                       "    \"served\"»\n"
                                       "  };\n"
                                       "  @println(label);\n"
                                       "  @println(served);\n"
                                       "}\n");
}

static void testOnlyACommentIsNotOffered(void) {
  assertNotOffered("Extract function", "fun main(): unit {\n"
                                       "  «// Shown at the door»\n"
                                       "  @println(\"open\");\n"
                                       "}\n");
}

static void testAStatementInTheCommentBeforeTheSelectionIsNotOffered(void) {
  assertNotOffered("Extract function", "fun main(): unit {\n"
                                       "  // «@println(\"closed\");\n"
                                       "  @println(\"open\");»\n"
                                       "}\n");
}

static void
testAVariableAssignedLaterThatASelectedLambdaUsesIsNotOffered(void) {
  assertNotOffered("Extract function",
                   "fun main(): unit {\n"
                   "  var served = 0;\n"
                   "  «let show = fun () { @println(served); };»\n"
                   "  served = 1;\n"
                   "  show();\n"
                   "}\n");
}

static void testAReturnBeforeTheRestOfAUnitFunctionIsNotOffered(void) {
  assertNotOffered("Extract function", "fun main(): unit {\n"
                                       "  «if (true) { return; }»\n"
                                       "  @println(\"open\");\n"
                                       "}\n");
}

static void testAUnitValueAtTheEndOfALoopIsAStatement(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  var poured = 0;\n"
               "\n"
               "  while (poured < 3) {\n"
               "    «poured = poured + 1;\n"
               "    @println(poured)»\n"
               "  }\n"
               "}\n",
               "fun main(): unit {\n"
               "  var poured = 0;\n"
               "\n"
               "  while (poured < 3) {\n"
               "    poured = extracted(poured);\n"
               "  }\n"
               "}\n"
               "\n"
               "fun extracted(poured: i64): i64 {\n"
               "  poured = poured + 1;\n"
               "  @println(poured);\n"
               "\n"
               "  return poured;\n"
               "}\n");
}

static void testACommentAtTheEndOfTheSelectionIsKeptAsItIs(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  «let tip = 2; // For the kitchen»\n"
               "  @println(tip);\n"
               "}\n",
               "fun main(): unit {\n"
               "  let tip = extracted();\n"
               "  @println(tip);\n"
               "}\n"
               "\n"
               "fun extracted(): i64 {\n"
               "  let tip = 2; // For the kitchen\n"
               "\n"
               "  return tip;\n"
               "}\n");
}

static void testTheLinesOfAStringAreNotIndentedAgain(void) {
  assertChange("Extract function",
               "fun main(): unit {\n"
               "  if (true) {\n"
               "    «@println(\"Open\n"
               "    from nine\");»\n"
               "  }\n"
               "}\n",
               "fun main(): unit {\n"
               "  if (true) {\n"
               "    extracted();\n"
               "  }\n"
               "}\n"
               "\n"
               "fun extracted(): unit {\n"
               "  @println(\"Open\n"
               "    from nine\");\n"
               "}\n");
}

static void testAFunctionThatCallsItselfIsNotAParameter(void) {
  assertChange("Extract function",
               "fun count_down(cups: i64): unit {\n"
               "  «if (cups > 0) {\n"
               "    count_down(cups - 1);\n"
               "  }»\n"
               "}\n",
               "fun count_down(cups: i64): unit {\n"
               "  extracted(cups);\n"
               "}\n"
               "\n"
               "fun extracted(cups: i64): unit {\n"
               "  if (cups > 0) {\n"
               "    count_down(cups - 1);\n"
               "  }\n"
               "}\n");
}

static void testAnEarlyReturnAtTheEndOfAnInnerBlockIsNotOffered(void) {
  assertNotOffered("Extract function", "fun main(): unit {\n"
                                       "  let is_closed = true;\n"
                                       "\n"
                                       "  if (is_closed) {\n"
                                       "    «@println(\"closed\");\n"
                                       "    if (is_closed) { return; }»\n"
                                       "  }\n"
                                       "\n"
                                       "  @println(\"open\");\n"
                                       "}\n");
}

static void testSelfMakesAPrivateMethod(void) {
  assertChange("Extract method",
               "struct Order { price: i64; cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self, tip: i64): i64 {\n"
               "    «let subtotal = self.price * self.cups;»\n"
               "    return subtotal + tip;\n"
               "  }\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(\"ready\"); }\n",
               "struct Order { price: i64; cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self, tip: i64): i64 {\n"
               "    let subtotal = self.extracted();\n"
               "    return subtotal + tip;\n"
               "  }\n"
               "\n"
               "  fun extracted(self): i64 {\n"
               "    let subtotal = self.price * self.cups;\n"
               "\n"
               "    return subtotal;\n"
               "  }\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(\"ready\"); }\n");
}

static void testAMethodWithoutSelfMakesAStaticMethod(void) {
  assertChange("Extract method",
               "struct Till { cents: i64; }\n"
               "\n"
               "impl Till {\n"
               "  pub fun open(float: i64): Till {\n"
               "    «let cents = float * 100;»\n"
               "    return Till { cents };\n"
               "  }\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(\"ready\"); }\n",
               "struct Till { cents: i64; }\n"
               "\n"
               "impl Till {\n"
               "  pub fun open(float: i64): Till {\n"
               "    let cents = Self.extracted(float);\n"
               "    return Till { cents };\n"
               "  }\n"
               "\n"
               "  fun extracted(float: i64): i64 {\n"
               "    let cents = float * 100;\n"
               "\n"
               "    return cents;\n"
               "  }\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(\"ready\"); }\n");
}

static void testATraitsImplGetsItsMethodInAnImplOfTheType(void) {
  assertChange("Extract method",
               "struct Order { cups: i64; }\n"
               "\n"
               "impl Display for Order {\n"
               "  fun to_string(self): string {\n"
               "    «let label = $\"{self.cups} cups\";»\n"
               "    return label;\n"
               "  }\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(\"ready\"); }\n",
               "struct Order { cups: i64; }\n"
               "\n"
               "impl Display for Order {\n"
               "  fun to_string(self): string {\n"
               "    let label = self.extracted();\n"
               "    return label;\n"
               "  }\n"
               "}\n"
               "\n"
               "impl Order {\n"
               "  fun extracted(self): string {\n"
               "    let label = $\"{self.cups} cups\";\n"
               "\n"
               "    return label;\n"
               "  }\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(\"ready\"); }\n");
}

static void testAMethodOfAGenericStruct(void) {
  assertChange("Extract method",
               "struct Shelf[Item] { items: [Item]; }\n"
               "\n"
               "impl Shelf[Item] {\n"
               "  pub fun describe(self): string {\n"
               "    «let count = self.items.len();»\n"
               "    return $\"{count} items\";\n"
               "  }\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(\"ready\"); }\n",
               "struct Shelf[Item] { items: [Item]; }\n"
               "\n"
               "impl Shelf[Item] {\n"
               "  pub fun describe(self): string {\n"
               "    let count = self.extracted();\n"
               "    return $\"{count} items\";\n"
               "  }\n"
               "\n"
               "  fun extracted(self): i64 {\n"
               "    let count = self.items.len();\n"
               "\n"
               "    return count;\n"
               "  }\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(\"ready\"); }\n");
}

static void
testAMethodOfAGenericTraitsImplLeavesOutTheParametersAfterImpl(void) {
  assertChange("Extract method",
               "struct Shelf[Item] { items: [Item]; }\n"
               "\n"
               "impl[Item] Display for Shelf[Item] {\n"
               "  fun to_string(self): string {\n"
               "    «let count = self.items.len();»\n"
               "    return $\"{count} items\";\n"
               "  }\n"
               "}\n",
               "struct Shelf[Item] { items: [Item]; }\n"
               "\n"
               "impl[Item] Display for Shelf[Item] {\n"
               "  fun to_string(self): string {\n"
               "    let count = self.extracted();\n"
               "    return $\"{count} items\";\n"
               "  }\n"
               "}\n"
               "\n"
               "impl Shelf[Item] {\n"
               "  fun extracted(self): i64 {\n"
               "    let count = self.items.len();\n"
               "\n"
               "    return count;\n"
               "  }\n"
               "}\n");
}

static void testANameThatAnotherMethodHasGetsANumber(void) {
  assertChange("Extract method",
               "struct Order { cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self): i64 {\n"
               "    «return self.cups * 4;»\n"
               "  }\n"
               "\n"
               "  fun extracted(): i64 = 3;\n"
               "}\n",
               "struct Order { cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self): i64 {\n"
               "    return self.extracted2();\n"
               "  }\n"
               "\n"
               "  fun extracted2(self): i64 {\n"
               "    return self.cups * 4;\n"
               "  }\n"
               "\n"
               "  fun extracted(): i64 = 3;\n"
               "}\n");
}

static void testANameThatOnlyAFunctionHasIsFreeForAMethod(void) {
  assertChange("Extract method",
               "struct Order { cups: i64; }\n"
               "\n"
               "fun extracted(): i64 = 3;\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self): i64 {\n"
               "    «let total = self.cups * extracted();»\n"
               "    return total;\n"
               "  }\n"
               "}\n",
               "struct Order { cups: i64; }\n"
               "\n"
               "fun extracted(): i64 = 3;\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self): i64 {\n"
               "    let total = self.extracted();\n"
               "    return total;\n"
               "  }\n"
               "\n"
               "  fun extracted(self): i64 {\n"
               "    let total = self.cups * extracted();\n"
               "\n"
               "    return total;\n"
               "  }\n"
               "}\n");
}

static void
testTheTypeParametersOfTheMethodAreCopiedAndThoseOfTheImplAreNot(void) {
  assertChange(
      "Extract method",
      "struct Shelf[Item] { items: [Item]; }\n"
      "\n"
      "impl Shelf[Item] {\n"
      "  pub fun label[Note: Display](self, first: Item, note: Note): string "
      "{\n"
      "    «let kept = first;\n"
      "    let text = note.to_string();»\n"
      "    return text;\n"
      "  }\n"
      "}\n",
      "struct Shelf[Item] { items: [Item]; }\n"
      "\n"
      "impl Shelf[Item] {\n"
      "  pub fun label[Note: Display](self, first: Item, note: Note): string "
      "{\n"
      "    let text = Self.extracted(first, note);\n"
      "    return text;\n"
      "  }\n"
      "\n"
      "  fun extracted[Note: Display](first: Item, note: Note): string {\n"
      "    let kept = first;\n"
      "    let text = note.to_string();\n"
      "\n"
      "    return text;\n"
      "  }\n"
      "}\n");
}

static void testALambdaInTheSelectionCanUseSelf(void) {
  assertChange("Extract method",
               "struct Order { cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun serve(self): unit {\n"
               "    «let show = fun () { @println(self.cups); };\n"
               "    show();»\n"
               "  }\n"
               "}\n",
               "struct Order { cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun serve(self): unit {\n"
               "    self.extracted();\n"
               "  }\n"
               "\n"
               "  fun extracted(self): unit {\n"
               "    let show = fun () { @println(self.cups); };\n"
               "    show();\n"
               "  }\n"
               "}\n");
}

static void testAMethodWhoseBodyIsWrittenWithAnEqualsSign(void) {
  assertChange("Extract method",
               "struct Order { cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self): i64 = {\n"
               "    «let total = self.cups * 4;»\n"
               "    total\n"
               "  };\n"
               "}\n",
               "struct Order { cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self): i64 = {\n"
               "    let total = self.extracted();\n"
               "    total\n"
               "  };\n"
               "\n"
               "  fun extracted(self): i64 {\n"
               "    let total = self.cups * 4;\n"
               "\n"
               "    return total;\n"
               "  }\n"
               "}\n");
}

static void testATraitsImplForABuiltInTypeIsNotOffered(void) {
  assertNotOffered("Extract method", "trait Priced { fun price(self): i64; }\n"
                                     "\n"
                                     "impl Priced for i64 {\n"
                                     "  fun price(self): i64 {\n"
                                     "    «let price = self * 4;»\n"
                                     "    return price;\n"
                                     "  }\n"
                                     "}\n");
}

static void testAFieldTakesTheNameOfAMethodToo(void) {
  assertChange("Extract method",
               "struct Order { cups: i64; extracted: bool; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self): i64 {\n"
               "    «return self.cups * 4;»\n"
               "  }\n"
               "}\n",
               "struct Order { cups: i64; extracted: bool; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun total(self): i64 {\n"
               "    return self.extracted2();\n"
               "  }\n"
               "\n"
               "  fun extracted2(self): i64 {\n"
               "    return self.cups * 4;\n"
               "  }\n"
               "}\n");
}

static void testAMethodOnTheLineOfItsImpl(void) {
  assertChange(
      "Extract method",
      "struct Order { cups: i64; }\n"
      "\n"
      "impl Order { pub fun total(self): i64 { «return self.cups * 4;» } }\n",
      "struct Order { cups: i64; }\n"
      "\n"
      "impl Order { pub fun total(self): i64 { return self.extracted(); }\n"
      "\n"
      "  fun extracted(self): i64 {\n"
      "    return self.cups * 4;\n"
      "  } }\n");
}

static void testLinesThatNeedABoundOfOnlyTheTraitsImplIsNotOffered(void) {
  assertNotOffered("Extract method",
                   "struct Shelf[Item] { item: Item; }\n"
                   "\n"
                   "impl[Item: Display] Display for Shelf[Item] {\n"
                   "  fun to_string(self): string {\n"
                   "    «let label = self.item.to_string();»\n"
                   "    return label;\n"
                   "  }\n"
                   "}\n");
}

static void testAnEmptyMatchGetsAnArmForEachVariant(void) {
  assertChange(
      "Fill in missing arms",
      "enum Size { Small, Cup(i64), Custom { ml: i64, label: string } }\n"
      "\n"
      "fun describe(size: Size): string {\n"
      "  return match (size) {‸\n"
      "  };\n"
      "}\n"
      "\n"
      "fun main(): unit { @println(\"ready\"); }\n",
      "enum Size { Small, Cup(i64), Custom { ml: i64, label: string } }\n"
      "\n"
      "fun describe(size: Size): string {\n"
      "  return match (size) {\n"
      "    Size::Small => @panic(\"not filled in\"),\n"
      "    Size::Cup(_) => @panic(\"not filled in\"),\n"
      "    Size::Custom { ml: _, label: _ } => @panic(\"not filled in\"),\n"
      "  };\n"
      "}\n"
      "\n"
      "fun main(): unit { @println(\"ready\"); }\n");
}

static void testOnlyTheMissingArmsAreAdded(void) {
  assertChange("Fill in missing arms",
               "enum Size { Small, Medium, Large }\n"
               "\n"
               "fun price(size: Size): i64 {\n"
               "  return match (size) {\n"
               "    Size::Medium => 4,‸\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(Size::Medium)); }\n",
               "enum Size { Small, Medium, Large }\n"
               "\n"
               "fun price(size: Size): i64 {\n"
               "  return match (size) {\n"
               "    Size::Medium => 4,\n"
               "    Size::Small => @panic(\"not filled in\"),\n"
               "    Size::Large => @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(Size::Medium)); }\n");
}

static void testALastArmWithoutACommaGetsOne(void) {
  assertChange("Fill in missing arms",
               "fun label(is_open: bool): string {\n"
               "  return match (is_open) {\n"
               "    true => \"open\"‸\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(label(true)); }\n",
               "fun label(is_open: bool): string {\n"
               "  return match (is_open) {\n"
               "    true => \"open\",\n"
               "    false => @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(label(true)); }\n");
}

static void testNumbersGetOneArmForTheRest(void) {
  assertChange("Fill in missing arms",
               "fun label(cups: i64): string {\n"
               "  return match (cups) {\n"
               "    0 => \"none\",‸\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(label(0)); }\n",
               "fun label(cups: i64): string {\n"
               "  return match (cups) {\n"
               "    0 => \"none\",\n"
               "    _ => @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(label(0)); }\n");
}

static void testATupleGetsEachCombinationThatIsLeft(void) {
  assertChange("Fill in missing arms",
               "enum Size { Small, Large }\n"
               "\n"
               "fun price(size: Size, is_iced: bool): i64 {\n"
               "  return match ((size, is_iced)) {\n"
               "    (Size::Small, false) => 3,‸\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(Size::Small, false)); }\n",
               "enum Size { Small, Large }\n"
               "\n"
               "fun price(size: Size, is_iced: bool): i64 {\n"
               "  return match ((size, is_iced)) {\n"
               "    (Size::Small, false) => 3,\n"
               "    (Size::Large, _) => @panic(\"not filled in\"),\n"
               "    (Size::Small, true) => @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(price(Size::Small, false)); }\n");
}

static void testAGenericEnumIsWrittenWithoutItsTypeArguments(void) {
  assertChange("Fill in missing arms",
               "fun amount(ml: Option[i64]): i64 {\n"
               "  return match (ml) {\n"
               "    Option::Some(poured) => poured,‸\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(amount(Option::Some(250))); }\n",
               "fun amount(ml: Option[i64]): i64 {\n"
               "  return match (ml) {\n"
               "    Option::Some(poured) => poured,\n"
               "    Option::None => @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n"
               "\n"
               "fun main(): unit { @println(amount(Option::Some(250))); }\n");
}

static void testTheInnerMatchOfTwoIsFilledIn(void) {
  assertChange("Fill in missing arms",
               "enum Size { Small, Large }\n"
               "\n"
               "fun price(size: Size, is_iced: bool): i64 {\n"
               "  return match (size) {\n"
               "    Size::Small => match (is_iced) {\n"
               "      true => 4,‸\n"
               "    },\n"
               "  };\n"
               "}\n",
               "enum Size { Small, Large }\n"
               "\n"
               "fun price(size: Size, is_iced: bool): i64 {\n"
               "  return match (size) {\n"
               "    Size::Small => match (is_iced) {\n"
               "      true => 4,\n"
               "      false => @panic(\"not filled in\"),\n"
               "    },\n"
               "  };\n"
               "}\n");
}

static void testAnOuterMatchIsFilledInFromAnInnerOneThatIsComplete(void) {
  assertChange(
      "Fill in missing arms",
      "enum Size { Small, Large }\n"
      "\n"
      "fun price(size: Size, is_iced: bool): i64 {\n"
      "  return match (size) {\n"
      "    Size::Small => match (is_iced) { true => 4, false => ‸3 },\n"
      "  };\n"
      "}\n",
      "enum Size { Small, Large }\n"
      "\n"
      "fun price(size: Size, is_iced: bool): i64 {\n"
      "  return match (size) {\n"
      "    Size::Small => match (is_iced) { true => 4, false => 3 },\n"
      "    Size::Large => @panic(\"not filled in\"),\n"
      "  };\n"
      "}\n");
}

static void testALastArmThatEndsInABraceNeedsNoComma(void) {
  assertChange("Fill in missing arms",
               "fun label(is_open: bool): string {\n"
               "  return match (is_open) {\n"
               "    true => {\n"
               "      \"open\"\n"
               "    }‸\n"
               "  };\n"
               "}\n",
               "fun label(is_open: bool): string {\n"
               "  return match (is_open) {\n"
               "    true => {\n"
               "      \"open\"\n"
               "    }\n"
               "    false => @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n");
}

static void testACommentAfterTheLastArmStaysWithIt(void) {
  assertChange("Fill in missing arms",
               "fun label(is_open: bool): string {\n"
               "  return match (is_open) {\n"
               "    true => \"open\" // From nine‸\n"
               "  };\n"
               "}\n",
               "fun label(is_open: bool): string {\n"
               "  return match (is_open) {\n"
               "    true => \"open\", // From nine\n"
               "    false => @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n");
}

static void testAMatchOnOneLineGetsLinesForTheNewArms(void) {
  assertChange("Fill in missing arms",
               "fun label(is_open: bool): string {\n"
               "    return match (is_open) { true => \"open\"‸ };\n"
               "}\n",
               "fun label(is_open: bool): string {\n"
               "    return match (is_open) { true => \"open\",\n"
               "        false => @panic(\"not filled in\"),\n"
               "    };\n"
               "}\n");
}

static void testAMatchThatCoversEverythingIsNotOffered(void) {
  assertNotOffered(
      "Fill in missing arms",
      "fun label(is_open: bool): string {\n"
      "  return match (is_open) { true => \"open\", _ => \"closed\"‸ };\n"
      "}\n");
}

static void testACursorBeforeTheMatchIsNotOffered(void) {
  assertNotOffered("Fill in missing arms",
                   "fun label(is_open: bool): string {\n"
                   "  @println(‸1);\n"
                   "  return match (is_open) { true => \"open\" };\n"
                   "}\n");
}

static void testAnEmptyMatchInAFunctionThatDoesNotReturnYet(void) {
  assertChange("Fill in missing arms",
               "fun price(is_iced: bool): i64 {\n"
               "  let cents: i64 = match (is_iced) {‸};\n"
               "}\n",
               "fun price(is_iced: bool): i64 {\n"
               "  let cents: i64 = match (is_iced) {\n"
               "    true => @panic(\"not filled in\"),\n"
               "    false => @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n");
}

static void testAnEmptyMatchInAMatchThatIsNotComplete(void) {
  assertChange("Fill in missing arms",
               "enum Size { Small, Large }\n"
               "\n"
               "fun price(size: Size, is_iced: bool): i64 {\n"
               "  return match (size) {\n"
               "    Size::Small => match (is_iced) {‸},\n"
               "  };\n"
               "}\n",
               "enum Size { Small, Large }\n"
               "\n"
               "fun price(size: Size, is_iced: bool): i64 {\n"
               "  return match (size) {\n"
               "    Size::Small => match (is_iced) {\n"
               "      true => @panic(\"not filled in\"),\n"
               "      false => @panic(\"not filled in\"),\n"
               "    },\n"
               "  };\n"
               "}\n");
}

static void testTheMissingFieldsAreAddedInTheirOrder(void) {
  assertChange(
      "Fill in missing fields",
      "struct Order { pub item: string; pub cups: i64; pub note: string; }\n"
      "\n"
      "fun main(): unit {\n"
      "  let order = Order { cups: 2‸ };\n"
      "}\n",
      "struct Order { pub item: string; pub cups: i64; pub note: string; }\n"
      "\n"
      "fun main(): unit {\n"
      "  let order = Order { cups: 2, item: @panic(\"not filled in\"), note: "
      "@panic(\"not filled in\") };\n"
      "}\n");
}

static void testAVariableOfTheSameNameAndTypeIsUsed(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let cups = 2;\n"
               "  let order = Order { item: \"Oolong\"‸ };\n"
               "\n"
               "  @println(order.cups);\n"
               "}\n",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let cups = 2;\n"
               "  let order = Order { item: \"Oolong\", cups };\n"
               "\n"
               "  @println(order.cups);\n"
               "}\n");
}

static void testAVariableOfAnotherTypeIsNotUsed(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let cups = \"two\";\n"
               "  let order = Order { item: \"Oolong\"‸ };\n"
               "}\n",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let cups = \"two\";\n"
               "  let order = Order { item: \"Oolong\", cups: @panic(\"not "
               "filled in\") };\n"
               "}\n");
}

static void testFieldsOnLinesOfTheirOwnStayThatWay(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let order = Order {\n"
               "    item: \"Oolong\",‸\n"
               "  };\n"
               "}\n",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let order = Order {\n"
               "    item: \"Oolong\",\n"
               "    cups: @panic(\"not filled in\"),\n"
               "  };\n"
               "}\n");
}

static void testTheFieldsOfAnEmptyLiteral(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let order = Order {‸};\n"
               "}\n",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let order = Order { item: @panic(\"not filled in\"), cups: "
               "@panic(\"not filled in\") };\n"
               "}\n");
}

static void testAGenericStruct(void) {
  assertChange("Fill in missing fields",
               "struct Shelf[Item] { pub item: Item; pub count: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let item = \"Oolong\";\n"
               "  let shelf = Shelf { count: 2‸ };\n"
               "\n"
               "  @println(shelf.item);\n"
               "}\n",
               "struct Shelf[Item] { pub item: Item; pub count: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  let item = \"Oolong\";\n"
               "  let shelf = Shelf { count: 2, item };\n"
               "\n"
               "  @println(shelf.item);\n"
               "}\n");
}

static void testAPrivateFieldInAnImplOfTheType(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub item: string; cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun of(item: string): Order = Self { item‸ };\n"
               "}\n",
               "struct Order { pub item: string; cups: i64; }\n"
               "\n"
               "impl Order {\n"
               "  pub fun of(item: string): Order = Self { item, cups: "
               "@panic(\"not filled in\") };\n"
               "}\n");
}

static void testAPrivateFieldInTheSameFile(void) {
  assertChange(
      "Fill in missing fields",
      "struct Order { cups: i64; }\n"
      "\n"
      "fun main(): unit { let order = Order {‸}; }\n",
      "struct Order { cups: i64; }\n"
      "\n"
      "fun main(): unit { let order = Order { cups: @panic(\"not filled "
      "in\") }; }\n");
}

static void testALiteralOfAnAlias(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub item: string; }\n"
               "type Purchase = Order;\n"
               "\n"
               "fun main(): unit { let order = Purchase {‸ }; }\n",
               "struct Order { pub item: string; }\n"
               "type Purchase = Order;\n"
               "\n"
               "fun main(): unit { let order = Purchase { item: @panic(\"not "
               "filled in\") }; }\n");
}

static void testAVariableWithNoValueYetIsNotUsed(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  var cups: i64;\n"
               "  let order = Order {‸};\n"
               "  cups = 2;\n"
               "}\n",
               "struct Order { pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "  var cups: i64;\n"
               "  let order = Order { cups: @panic(\"not filled in\") };\n"
               "  cups = 2;\n"
               "}\n");
}

static void testTheInnerLiteralOfTwoIsFilledIn(void) {
  assertChange(
      "Fill in missing fields",
      "struct Tea { pub name: string; }\n"
      "struct Order { pub tea: Tea; pub cups: i64; }\n"
      "\n"
      "fun main(): unit {\n"
      "  let order = Order { tea: Tea {‸} };\n"
      "}\n",
      "struct Tea { pub name: string; }\n"
      "struct Order { pub tea: Tea; pub cups: i64; }\n"
      "\n"
      "fun main(): unit {\n"
      "  let order = Order { tea: Tea { name: @panic(\"not filled in\") } };\n"
      "}\n");
}

static void testAnEmptyLiteralOverTwoLines(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "    let order = Order {‸\n"
               "    };\n"
               "}\n",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit {\n"
               "    let order = Order {\n"
               "        item: @panic(\"not filled in\"),\n"
               "        cups: @panic(\"not filled in\"),\n"
               "    };\n"
               "}\n");
}

static void testACommaAfterTheLastFieldIsKept(void) {
  assertChange("Fill in missing fields",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit { let order = Order { cups: 2,‸ }; }\n",
               "struct Order { pub item: string; pub cups: i64; }\n"
               "\n"
               "fun main(): unit { let order = Order { cups: 2, item: "
               "@panic(\"not filled in\") }; }\n");
}

static void testAMissingPrivateFieldOfAnotherModuleIsNotOffered(void) {
  assertNotOffered(
      "Fill in missing fields",
      "module shop { pub struct Order { pub item: string; cups: i64; } }\n"
      "\n"
      "fun main(): unit { let order = shop::Order { item: \"Oolong\"‸ }; }\n");
}

static void testALiteralWithEveryFieldIsNotOffered(void) {
  assertNotOffered("Fill in missing fields",
                   "struct Order { pub cups: i64; }\n"
                   "\n"
                   "fun main(): unit { let order = Order { cups: 2‸ }; }\n");
}

static void testAVariableThatFitsIsUsedNextToOneThatDoesNot(void) {
  assertChange(
      "Fill in missing fields",
      "struct Order { pub item: string; pub cups: i64; }\n"
      "\n"
      "fun main(): unit {\n"
      "  let item = \"Oolong\";\n"
      "  let cups = \"two\";\n"
      "  let order = Order {‸};\n"
      "}\n",
      "struct Order { pub item: string; pub cups: i64; }\n"
      "\n"
      "fun main(): unit {\n"
      "  let item = \"Oolong\";\n"
      "  let cups = \"two\";\n"
      "  let order = Order { item, cups: @panic(\"not filled in\") };\n"
      "}\n");
}

static void testATopLevelValueWhichCanNotCallAnythingIsNotOffered(void) {
  assertNotOffered("Fill in missing fields", "struct Order { pub cups: i64; }\n"
                                             "\n"
                                             "let ORDER = Order {‸};\n");
}

int main(void) {
  testTheLetGoesOnTheLineBeforeTheStatement();
  testANumberKeepsTheTypeItHad();
  testAWholeStatementBecomesTheLet();
  testTheValueOfABlockGoesUnderTheLet();
  testALoopConditionGoesBeforeTheLoop();
  testTheConditionOfAnElseIfGoesBeforeTheWholeIf();
  testAMatchArmWithoutBracesGetsThem();
  testABranchWithoutBracesGetsThem();
  testAFunctionBodyWrittenWithAnEqualsSignGetsBraces();
  testAShorthandFieldIsWrittenOut();
  testAnExpressionInsideAStringGoesBeforeTheStatement();
  testANameDeclaredLaterInTheFunctionIsTaken();
  testATopLevelValueGoesBeforeItsDeclaration();
  testBlanksAroundTheSelectionAreLeftOut();
  testAStatementThatSharesItsLineGetsASpace();
  testABranchWithAnElseKeepsItsSemicolonInside();
  testABranchThatIsAValueStaysAValue();
  testALoopBodyWithoutBracesGetsThem();
  testAWholeBranchBecomesTheLet();
  testAStatementInALambdaStaysInTheLambda();
  testATopLevelFunctionTakesTheName();
  testANameOfAnotherFunctionIsFree();
  testTheNumberInAPatternIsNotOffered();
  testTextInAStringThatIsAlsoANameIsNotOffered();
  testNothingSelectedIsNotOffered();
  testAnUnknownTypeIsNotOffered();
  testPartOfASumIsNotOffered();
  testTheTargetOfAnAssignmentIsNotOffered();
  testACallThatGivesNoValueIsNotOffered();
  testTheNameOfAFunctionBeingCalledIsNotOffered();
  testTheIfAfterAnElseIsNotOffered();
  testWordsInsideAStringIsNotOffered();
  testACounterInTheHeaderOfItsLoopIsNotOffered();
  testAnArgumentIsNamedAfterItsParameter();
  testAnArgumentThatIsACallIsNamedAfterItsParameter();
  testAnArgumentOfAMethodIsNamedAfterItsParameter();
  testTheValueOfATraitCallIsNotAnArgument();
  testAnArgumentOfATraitCallIsNamedAfterItsParameter();
  testACallIsNamedAfterItsMethod();
  testACallOfAFunctionGetsANumber();
  testANativeCallIsNamedWithoutItsSign();
  testACallOfNewIsNamedAfterItsType();
  testAStructIsNamedInSnakeCase();
  testAFieldIsNamedAfterItself();
  testATypeCalledAsAKeywordGivesNoName();
  testATakenParameterNameGetsANumber();

  testStatementsBecomeAFunctionWithParameters();
  testAVariableUsedAfterwardsIsReturned();
  testAReturnedVariableThatIsAssignedLaterIsAVar();
  testAnOuterVariableThatIsAssignedIsAssignedAgain();
  testSeveralValuesAreReturnedAsATuple();
  testAVariableTheNextPassOfALoopReadsIsReturned();
  testLinesThatAlwaysReturn();
  testTheLastValueOfAFunction();
  testCommentsAndAStringOverSeveralLinesAreKept();
  testTheSemicolonAfterAMatchGoesWithIt();
  testATypeParameterIsCopiedWithItsBound();
  testTheNameOfANewFunctionThatIsTakenGetsANumber();
  testAReturnedTupleWithAVariableThatIsAssignedLaterIsAVar();
  testACounterThatTheBodyOfItsLoopChangesIsReturned();
  testAVariableThatIsOnlyAssignedInTheSelectionIsNotReturned();
  testAnEarlyReturnAtTheEndOfAFunction();
  testAnEarlyReturnBeforeTheValueOfAFunction();
  testLinesOfALambdaThatAlwaysReturn();
  testAReturnInsideALambdaStaysInTheLambda();
  testAWholeLoopWithItsBreak();
  testALocalFunctionBecomesAParameter();
  testTheNewFunctionIsIndentedAsTheCodeAroundIt();
  testStatementsOnOneLineGetLinesOfTheirOwn();
  testACommentAfterTheFunctionStaysWithIt();
  testATypeParameterThatACopiedBoundNamesIsCopiedToo();
  testAReturnOnOnlySomePathsIsNotOffered();
  testABreakOfALoopOutsideIsNotOffered();
  testAVariableThatALambdaSharesIsNotOffered();
  testPartOfAStatementIsNotOffered();
  testAVariableWithNoValueYetIsNotOffered();
  testAValueAndAVariableTogetherIsNotOffered();
  testOnlyACommentIsNotOffered();
  testAStatementInTheCommentBeforeTheSelectionIsNotOffered();
  testAVariableAssignedLaterThatASelectedLambdaUsesIsNotOffered();
  testAReturnBeforeTheRestOfAUnitFunctionIsNotOffered();
  testAUnitValueAtTheEndOfALoopIsAStatement();
  testACommentAtTheEndOfTheSelectionIsKeptAsItIs();
  testTheLinesOfAStringAreNotIndentedAgain();
  testAFunctionThatCallsItselfIsNotAParameter();
  testAnEarlyReturnAtTheEndOfAnInnerBlockIsNotOffered();

  testSelfMakesAPrivateMethod();
  testAMethodWithoutSelfMakesAStaticMethod();
  testATraitsImplGetsItsMethodInAnImplOfTheType();
  testAMethodOfAGenericStruct();
  testAMethodOfAGenericTraitsImplLeavesOutTheParametersAfterImpl();
  testANameThatAnotherMethodHasGetsANumber();
  testANameThatOnlyAFunctionHasIsFreeForAMethod();
  testTheTypeParametersOfTheMethodAreCopiedAndThoseOfTheImplAreNot();
  testALambdaInTheSelectionCanUseSelf();
  testAMethodWhoseBodyIsWrittenWithAnEqualsSign();
  testATraitsImplForABuiltInTypeIsNotOffered();
  testAFieldTakesTheNameOfAMethodToo();
  testAMethodOnTheLineOfItsImpl();
  testLinesThatNeedABoundOfOnlyTheTraitsImplIsNotOffered();

  testAnEmptyMatchGetsAnArmForEachVariant();
  testOnlyTheMissingArmsAreAdded();
  testALastArmWithoutACommaGetsOne();
  testNumbersGetOneArmForTheRest();
  testATupleGetsEachCombinationThatIsLeft();
  testAGenericEnumIsWrittenWithoutItsTypeArguments();
  testTheInnerMatchOfTwoIsFilledIn();
  testAnOuterMatchIsFilledInFromAnInnerOneThatIsComplete();
  testALastArmThatEndsInABraceNeedsNoComma();
  testACommentAfterTheLastArmStaysWithIt();
  testAMatchOnOneLineGetsLinesForTheNewArms();
  testAMatchThatCoversEverythingIsNotOffered();
  testACursorBeforeTheMatchIsNotOffered();
  testAnEmptyMatchInAFunctionThatDoesNotReturnYet();
  testAnEmptyMatchInAMatchThatIsNotComplete();

  testTheMissingFieldsAreAddedInTheirOrder();
  testAVariableOfTheSameNameAndTypeIsUsed();
  testAVariableOfAnotherTypeIsNotUsed();
  testFieldsOnLinesOfTheirOwnStayThatWay();
  testTheFieldsOfAnEmptyLiteral();
  testAGenericStruct();
  testAPrivateFieldInAnImplOfTheType();
  testAPrivateFieldInTheSameFile();
  testALiteralOfAnAlias();
  testAVariableWithNoValueYetIsNotUsed();
  testTheInnerLiteralOfTwoIsFilledIn();
  testAnEmptyLiteralOverTwoLines();
  testACommaAfterTheLastFieldIsKept();
  testAMissingPrivateFieldOfAnotherModuleIsNotOffered();
  testALiteralWithEveryFieldIsNotOffered();
  testAVariableThatFitsIsUsedNextToOneThatDoesNot();
  testATopLevelValueWhichCanNotCallAnythingIsNotOffered();

  return 0;
}
