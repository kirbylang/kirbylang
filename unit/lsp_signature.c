#undef NDEBUG

#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/lsp_signature.h"
#include "../src/strbuf.h"

#define PROGRAM "/home/ana/shop/main.krb"

// Declarations the tests share, in front of the source of each one
static const char *const SHOP =
    "struct Tea { pub name: string; }\n"
    "impl Tea {\n"
    "  pub fun pour(self, cups: i64, hot: bool): unit {}\n"
    "  pub fun named(name: string): Tea = Tea { name };\n"
    "}\n"
    "struct Box[Item] { pub content: Item; }\n"
    "impl Box[Item] { pub fun put(self, item: Item): unit {} }\n"
    "trait Priced { fun price(self, cups: i64): i64; }\n"
    "impl Priced for Tea { fun price(self, cups: i64): i64 = cups; }\n"
    "enum Shape { Dot, Round(f64), Line(f64, bool) }\n"
    "fun add(left: i64, right: i64): i64 = left + right;\n"
    "fun later(delay: i64, step: fun () => i64): unit {}\n"
    "fun close(): unit {}\n";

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

// Asks for the signature at the `|` of `source`, which follows SHOP, and
// compares it with `expected`, where the parameter at the cursor has `<` and
// `>` around it. NULL is no signature.
static void assertSignatureOf(const char *source, bool insideStrings,
                              const char *expected) {
  const char *bar = strchr(source, '|');
  assert(bar != NULL);

  StrBuf text;
  sb_init(&text);
  sb_append(&text, SHOP);
  sb_append_bytes(&text, source, (size_t)(bar - source));

  LspTextPosition position = {0};

  for (const char *at = text.data; at < text.data + text.len; at++) {
    position.line += *at == '\n' ? 1 : 0;
    position.character = *at == '\n' ? 0 : position.character + 1;
  }

  sb_append(&text, bar + 1);

  FileSource files = {
      .read = readProgram, .exists = programExists, .data = text.data};
  LspSignatureQuery query = {.fileSource = &files,
                             .root = "/home/ana/shop",
                             .path = PROGRAM,
                             .text = text.data,
                             .position = position,
                             .insideStrings = insideStrings};
  LspSignature signature;
  bool found = lspSignature(&query, &signature);
  StrBuf actual;

  sb_init(&actual);
  sb_append(&actual, found ? "" : "nothing");

  for (int i = 0; found && signature.label[i] != '\0'; i++) {
    bool isActive = signature.active < signature.paramCount;
    LspSignatureParam active =
        isActive ? signature.params[signature.active] : (LspSignatureParam){0};

    sb_append(&actual, isActive && i == active.start ? "<" : "");
    sb_append_bytes(&actual, &signature.label[i], 1);
    sb_append(&actual, isActive && i + 1 == active.end ? ">" : "");
  }

  if (expected == NULL)
    expected = "nothing";

  if (strlen(expected) != actual.len ||
      memcmp(actual.data, expected, actual.len) != 0) {
    fprintf(stderr, "at %s\nexpected: %s\n  actual: %.*s\n", source, expected,
            (int)actual.len, actual.data);
    assert(false);
  }

  lspSignatureFree(&signature);
  sb_free(&actual);
  sb_free(&text);
}

static void assertSignature(const char *source, const char *expected) {
  assertSignatureOf(source, false, expected);
}

static void testTheFirstArgument(void) {
  assertSignature("fun main(): unit { add(|) }\n",
                  "add(<left: i64>, right: i64): i64");
}

static void testTheSecondArgument(void) {
  assertSignature("fun main(): unit { add(1, |) }\n",
                  "add(left: i64, <right: i64>): i64");
}

static void testACallThatIsNotClosed(void) {
  assertSignature("fun main(): unit {\n"
                  "  add(1, |\n"
                  "}\n",
                  "add(left: i64, <right: i64>): i64");
}

static void testACallBeforeAnotherStatement(void) {
  assertSignature("fun main(): unit {\n"
                  "  add(1, |\n"
                  "  close();\n"
                  "}\n",
                  "add(left: i64, <right: i64>): i64");
}

static void testTheMiddleOfAnArgument(void) {
  assertSignature("fun main(): unit { add(1|0, 2) }\n",
                  "add(<left: i64>, right: i64): i64");
}

static void testACallInsideACall(void) {
  assertSignature("fun main(): unit { add(add(1, 2), add(|)) }\n",
                  "add(<left: i64>, right: i64): i64");
}

static void testTheArgumentAfterACall(void) {
  assertSignature("fun main(): unit { add(add(1, 2), |) }\n",
                  "add(left: i64, <right: i64>): i64");
}

static void testAnArgumentInParentheses(void) {
  assertSignature("fun main(): unit { add((1 + |2), 2) }\n",
                  "add(<left: i64>, right: i64): i64");
}

static void testAnItemOfAListArgument(void) {
  assertSignature("fun main(): unit { @list_len([1, 2|]) }\n",
                  "@list_len(<list: [i64]>): i64");
}

static void testNothingAfterTheCall(void) {
  assertSignature("fun main(): unit { add(1, 2)|; }\n", NULL);
}

static void testNothingBeforeTheParentheses(void) {
  assertSignature("fun main(): unit { add|(1, 2); }\n", NULL);
}

static void testNothingInACondition(void) {
  assertSignature("fun main(): unit { if (|true) {} }\n", NULL);
}

static void testNothingInADeclaration(void) {
  assertSignature("fun fill(|cups: i64): unit {}\n", NULL);
}

static void testAMethod(void) {
  assertSignature(
      "fun main(): unit { let tea = Tea.named(\"mint\"); tea.pour(1, |) }\n",
      "pour(cups: i64, <hot: bool>): unit");
}

static void testAStaticMethod(void) {
  assertSignature("fun main(): unit { Tea.named(|) }\n",
                  "named(<name: string>): Tea");
}

static void testAMethodOfAGenericStruct(void) {
  assertSignature("fun fill(box: Box[string]): unit { box.put(|) }\n",
                  "put(<item: string>): unit");
}

static void testAMethodOfAList(void) {
  assertSignature("fun fill(teas: [Tea]): unit { teas.push(|) }\n",
                  "push(<item: Tea>): unit");
}

static void testAMethodOfABound(void) {
  assertSignature(
      "fun sell[Item: Priced](item: Item): unit { item.price(|) }\n",
      "price(<cups: i64>): i64");
}

static void testATraitCallStartsWithTheValue(void) {
  assertSignature("fun main(): unit { Priced.price(|) }\n",
                  "price(<self>, cups: i64): i64");
}

static void testTheSecondArgumentOfATraitCall(void) {
  assertSignature("fun main(): unit { let tea = Tea.named(\"mint\"); "
                  "Priced.price(tea, |) }\n",
                  "price(self, <cups: i64>): i64");
}

static void testAVariant(void) {
  assertSignature("fun main(): unit { let shape = Shape::Line(1.0, |) }\n",
                  "Line(f64, <bool>)");
}

static void testANative(void) {
  assertSignature("fun main(): unit { @str_index_of(\"mint\", |) }\n",
                  "@str_index_of(text: string, <part: string>): Option[i64]");
}

static void testAPrintNative(void) {
  assertSignature("fun main(): unit { @println(|) }\n",
                  "@println(<value: T>): unit");
}

static void testAVariableThatHoldsAFunction(void) {
  assertSignature("fun main(): unit { let sum = add; sum(1, |) }\n",
                  "sum(i64, <i64>): i64");
}

static void testAParameterThatHoldsAFunction(void) {
  assertSignature("fun run(step: fun (i64) => bool): unit { step(|) }\n",
                  "step(<i64>): bool");
}

static void testAFunctionFromAList(void) {
  assertSignature("fun run(steps: [fun (i64) => bool]): unit { steps[0](|) }\n",
                  "(<i64>): bool");
}

static void testNothingInTheBodyOfALambdaArgument(void) {
  assertSignature("fun main(): unit { later(1, fun (): i64 { | }) }\n", NULL);
}

static void testACallInTheBodyOfALambdaArgument(void) {
  assertSignature("fun main(): unit { later(1, fun (): i64 { add(1, |) }) }\n",
                  "add(left: i64, <right: i64>): i64");
}

static void testNothingInALiteralArgument(void) {
  assertSignature("fun main(): unit { add(1, Tea { | }) }\n", NULL);
}

static void testACommaInAStringIsNotCounted(void) {
  assertSignature("fun main(): unit { @str_index_of(\"mint, sage\", |) }\n",
                  "@str_index_of(text: string, <part: string>): Option[i64]");
}

static void testNothingWhileTypingInAString(void) {
  assertSignature("fun main(): unit { @println(\"mint, |\") }\n", NULL);
}

static void testACallInsideAString(void) {
  assertSignature("fun main(): unit { @println($\"{add(1, |)}\") }\n",
                  "add(left: i64, <right: i64>): i64");
}

static void testNothingForTheValueInAString(void) {
  assertSignature("fun main(): unit { @println($\"{1|}\") }\n", NULL);
}

static void testTooManyArgumentsMarkNothing(void) {
  assertSignature("fun main(): unit { add(1, 2, |) }\n",
                  "add(left: i64, right: i64): i64");
}

static void testAFunctionWithoutParameters(void) {
  assertSignature("fun main(): unit { close(|) }\n", "close(): unit");
}

static void testNothingForAnUnknownFunction(void) {
  assertSignature("fun main(): unit { brew(|) }\n", NULL);
}

static void testNothingForAValueThatIsNotAFunction(void) {
  assertSignature("fun main(): unit { let cups = 1; cups(|) }\n", NULL);
}

static void testAStringWhenTheUserAsks(void) {
  assertSignatureOf("fun main(): unit { @println(\"mint, |\") }\n", true,
                    "@println(<value: string>): unit");
}

int main(void) {
  testTheFirstArgument();
  testTheSecondArgument();
  testACallThatIsNotClosed();
  testACallBeforeAnotherStatement();
  testTheMiddleOfAnArgument();
  testACallInsideACall();
  testTheArgumentAfterACall();
  testAnArgumentInParentheses();
  testAnItemOfAListArgument();
  testNothingAfterTheCall();
  testNothingBeforeTheParentheses();
  testNothingInACondition();
  testNothingInADeclaration();
  testAMethod();
  testAStaticMethod();
  testAMethodOfAGenericStruct();
  testAMethodOfAList();
  testAMethodOfABound();
  testATraitCallStartsWithTheValue();
  testTheSecondArgumentOfATraitCall();
  testAVariant();
  testANative();
  testAPrintNative();
  testAVariableThatHoldsAFunction();
  testAParameterThatHoldsAFunction();
  testAFunctionFromAList();
  testNothingInTheBodyOfALambdaArgument();
  testACallInTheBodyOfALambdaArgument();
  testNothingInALiteralArgument();
  testACommaInAStringIsNotCounted();
  testNothingWhileTypingInAString();
  testACallInsideAString();
  testNothingForTheValueInAString();
  testTooManyArgumentsMarkNothing();
  testAFunctionWithoutParameters();
  testNothingForAnUnknownFunction();
  testNothingForAValueThatIsNotAFunction();
  testAStringWhenTheUserAsks();
  return 0;
}
