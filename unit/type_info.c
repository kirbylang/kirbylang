#include <assert.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>

#include "../src/ast.h"
#include "../src/parser.h"
#include "../src/type_info.h"
#include "../src/typecheck.h"

static void assertEmpty(const TypeInfo *info) {
  assert(info->exprCount == 0);
  assert(info->patCount == 0);
  assert(info->defCount == 0);
  assert(info->useCount == 0);
}

static void testInitIsEmpty(void) {
  TypeInfo info;
  typeInfoInit(&info);

  assertEmpty(&info);

  typeInfoFree(&info);
}

static void testFreeLeavesItEmpty(void) {
  TypeInfo info;
  typeInfoInit(&info);
  typeInfoFree(&info);

  assertEmpty(&info);
  assert(info.exprs == NULL);
  assert(info.pats == NULL);
  assert(info.defs == NULL);
  assert(info.uses == NULL);
}

static Span spanAt(int fileId, int start, int end) {
  return (Span){.fileId = fileId, .startOffset = start, .endOffset = end};
}

static InfoRef exprRef(int index) {
  return (InfoRef){.table = INFO_EXPR, .index = index};
}

static InfoDef defAt(Span nameSpan, DefKind kind) {
  return (InfoDef){.nameSpan = nameSpan,
                   .wholeSpan = nameSpan,
                   .hasPlace = true,
                   .kind = kind,
                   .parent = INFO_NO_REF};
}

static void testAddGivesNextPosition(void) {
  TypeInfo info;
  typeInfoInit(&info);

  assert(typeInfoAddExpr(&info, spanAt(1, 0, 3), INFO_NO_REF) == 0);
  assert(typeInfoAddExpr(&info, spanAt(1, 4, 5), exprRef(0)) == 1);
  assert(info.exprCount == 2);
  assert(info.exprs[0].parent.index == -1);
  assert(info.exprs[1].parent.table == INFO_EXPR);
  assert(info.exprs[1].parent.index == 0);
  assert(info.exprs[1].type == NULL);

  typeInfoFree(&info);
}

static void testSameSpanIsTheSameEntry(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoAddExpr(&info, spanAt(1, 4, 5), INFO_NO_REF);
  int again = typeInfoAddExpr(&info, spanAt(1, 4, 5), exprRef(7));

  assert(again == first);
  assert(info.exprCount == 1);
  assert(info.exprs[first].parent.index == -1);

  typeInfoFree(&info);
}

static void testSpansThatDifferAreDifferentEntries(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int base = typeInfoAddExpr(&info, spanAt(1, 4, 5), INFO_NO_REF);

  assert(typeInfoAddExpr(&info, spanAt(2, 4, 5), INFO_NO_REF) != base);
  assert(typeInfoAddExpr(&info, spanAt(1, 5, 5), INFO_NO_REF) != base);
  assert(typeInfoAddExpr(&info, spanAt(1, 4, 6), INFO_NO_REF) != base);
  assert(info.exprCount == 4);

  typeInfoFree(&info);
}

static void testLookupSurvivesGrowth(void) {
  TypeInfo info;
  typeInfoInit(&info);

  for (int i = 0; i < 1000; i++)
    assert(typeInfoAddExpr(&info, spanAt(1, i, i + 1), INFO_NO_REF) == i);

  for (int i = 0; i < 1000; i++)
    assert(typeInfoAddExpr(&info, spanAt(1, i, i + 1), INFO_NO_REF) == i);

  assert(info.exprCount == 1000);

  typeInfoFree(&info);
}

static void testSameNameSpanReplacesTheDef(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoAddDef(&info, defAt(spanAt(1, 4, 5), DEF_VARIABLE));
  int other = typeInfoAddDef(&info, defAt(spanAt(1, 6, 7), DEF_VARIABLE));
  int again = typeInfoAddDef(&info, defAt(spanAt(1, 4, 5), DEF_PARAMETER));

  assert(first == 0);
  assert(other == 1);
  assert(again == first);
  assert(info.defCount == 2);
  assert(info.defs[first].kind == DEF_PARAMETER);

  typeInfoFree(&info);
}

static void testSameSpanAndDeclarationReplaceTheUse(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoAddUse(&info, spanAt(1, 9, 10), 3, INFO_NO_REF);
  int other = typeInfoAddUse(&info, spanAt(1, 11, 12), 3, INFO_NO_REF);
  int again = typeInfoAddUse(&info, spanAt(1, 9, 10), 3, exprRef(2));

  assert(first == 0);
  assert(other == 1);
  assert(again == first);
  assert(info.useCount == 2);
  assert(info.uses[first].def == 3);
  assert(info.uses[first].parent.index == 2);

  typeInfoFree(&info);
}

static void testANameOfTwoDeclarationsHasTwoUses(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int local = typeInfoAddUse(&info, spanAt(1, 9, 10), 0, INFO_NO_REF);
  int field = typeInfoAddUse(&info, spanAt(1, 9, 10), 1, INFO_NO_REF);
  int again = typeInfoAddUse(&info, spanAt(1, 9, 10), 0, exprRef(2));

  assert(local == 0);
  assert(field == 1);
  assert(again == local);
  assert(info.useCount == 2);
  assert(info.uses[local].def == 0);
  assert(info.uses[field].def == 1);

  typeInfoFree(&info);
}

static void testUsesOfOneNameSurviveGrowth(void) {
  TypeInfo info;
  typeInfoInit(&info);

  for (int i = 0; i < 500; i++) {
    assert(typeInfoAddUse(&info, spanAt(1, i, i + 1), 0, INFO_NO_REF) == 2 * i);
    assert(typeInfoAddUse(&info, spanAt(1, i, i + 1), 1, INFO_NO_REF) ==
           2 * i + 1);
  }

  for (int i = 0; i < 500; i++) {
    assert(typeInfoAddUse(&info, spanAt(1, i, i + 1), 1, INFO_NO_REF) ==
           2 * i + 1);
    assert(typeInfoAddUse(&info, spanAt(1, i, i + 1), 0, INFO_NO_REF) == 2 * i);
  }

  assert(info.useCount == 1000);

  typeInfoFree(&info);
}

static void testDefsAndUsesSurviveGrowth(void) {
  TypeInfo info;
  typeInfoInit(&info);

  for (int i = 0; i < 1000; i++) {
    assert(typeInfoAddDef(&info, defAt(spanAt(1, i, i + 1), DEF_VARIABLE)) ==
           i);
    assert(typeInfoAddUse(&info, spanAt(1, i, i + 1), i, INFO_NO_REF) == i);
  }

  for (int i = 0; i < 1000; i++) {
    assert(typeInfoAddDef(&info, defAt(spanAt(1, i, i + 1), DEF_VARIABLE)) ==
           i);
    assert(typeInfoAddUse(&info, spanAt(1, i, i + 1), i, INFO_NO_REF) == i);
  }

  assert(info.defCount == 1000);
  assert(info.useCount == 1000);

  typeInfoFree(&info);
}

// Checks `source` as a program. A NULL `info` is a plain check. The checker's
// session stays open, so the types in `info` stay valid, until finish().
static void finish(TypeInfo *info) {
  typeInfoFree(info);
  typchkSessionEnd();
}

static bool check(const char *source, TypeInfo *info) {
  size_t length = strlen(source);
  char *owned = (char *)malloc(length + 1);
  assert(owned != NULL);
  memcpy(owned, source, length + 1);

  int count = 0;
  bool hadParseError = false;
  Span end = {0};
  AstNode **ast = parse(owned, 1, &count, &hadParseError, &end);
  assert(!hadParseError);

  typchkSessionBegin();
  bool ok = typchkCheckProgramWithInfo(ast, count, info);

  astFreeAll();
  free(ast);
  free(owned);

  return ok;
}

static void testCheckWithInfoAcceptsAGoodProgram(void) {
  TypeInfo info;
  typeInfoInit(&info);

  assert(check("fun main(): unit { let n = 1 + 2; @println(n); }", &info));

  finish(&info);
}

static void testCheckWithInfoRejectsABadProgram(void) {
  TypeInfo info;
  typeInfoInit(&info);

  assert(!check("fun main(): unit { let n: bool = 1; }", &info));

  finish(&info);
}

static void testCheckWithNoInfoGivesTheSameAnswers(void) {
  assert(check("fun main(): unit { let n = 1 + 2; @println(n); }", NULL));
  typchkSessionEnd();
  assert(!check("fun main(): unit { let n: bool = 1; }", NULL));
  typchkSessionEnd();
}

// The position of the entry that covers `length` bytes from `start`, or -1
static int findExprAt(const TypeInfo *info, int start, int length) {
  int found = -1;

  for (int i = 0; i < info->exprCount; i++) {
    if (info->exprs[i].span.startOffset == start &&
        info->exprs[i].span.endOffset == start + length) {
      assert(found == -1);
      found = i;
    }
  }

  return found;
}

// The position of the entry whose span covers `text`, which must occur once
static int findExpr(const TypeInfo *info, const char *source,
                    const char *text) {
  const char *at = strstr(source, text);
  assert(at != NULL);
  return findExprAt(info, (int)(at - source), (int)strlen(text));
}

static void testExpressionsAreRecordedWithTheirTypes(void) {
  const char *source = "fun main(): unit { let n = 1 + 2; @println(n); }";
  TypeInfo info;
  typeInfoInit(&info);

  assert(check(source, &info));

  int sum = findExpr(&info, source, "1 + 2");
  assert(sum >= 0);
  assert(info.exprs[sum].type != NULL);
  assert(strcmp(typeToString(info.exprs[sum].type), "i64") == 0);

  int body = findExpr(&info, source, "{ let n = 1 + 2; @println(n); }");
  assert(body >= 0);
  assert(info.exprs[sum].parent.table == INFO_EXPR);
  assert(info.exprs[sum].parent.index == body);

  finish(&info);
}

static void testRetypedLiteralKeepsItsFinalType(void) {
  const char *source = "fun main(): unit { let b: u8 = 200; let c = b + 1; }";
  TypeInfo info;
  typeInfoInit(&info);

  assert(check(source, &info));

  int start = (int)(strstr(source, "+ 1") - source) + 2;
  int one = findExprAt(&info, start, 1);

  assert(one >= 0);
  assert(strcmp(typeToString(info.exprs[one].type), "u8") == 0);

  finish(&info);
}

static void testExpressionWithAnErrorHasNoType(void) {
  const char *source = "fun main(): unit { let a = 1 + \"x\"; }";
  TypeInfo info;
  typeInfoInit(&info);

  assert(!check(source, &info));

  int sum = findExpr(&info, source, "1 + \"x\"");
  assert(sum >= 0);
  assert(info.exprs[sum].type == NULL);

  int one = findExpr(&info, source, "\"x\"");
  assert(one >= 0);
  assert(info.exprs[one].type != NULL);

  finish(&info);
}

// The offset of the first `text` in `source`, plus `shift`
static int offsetOf(const char *source, const char *text, int shift) {
  const char *at = strstr(source, text);
  assert(at != NULL);
  return (int)(at - source) + shift;
}

static InfoRef findAtText(const TypeInfo *info, const char *source,
                          const char *text) {
  return typeInfoFindAt(info, 1, offsetOf(source, text, 0));
}

static void testTheBodyOfAFunctionIsInsideTheFunction(void) {
  const char *source = "fun main(): unit { @println(1); }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  int body = findExpr(&info, source, "{ @println(1); }");
  InfoRef function = findAtText(&info, source, "main");

  assert(function.table == INFO_DEF);
  assert(info.exprs[body].parent.table == INFO_DEF);
  assert(info.exprs[body].parent.index == function.index);

  finish(&info);
}

static void testAParameterIsInsideItsFunction(void) {
  const char *source = "fun main(): unit {}\n"
                       "fun double(amount: i64): i64 = amount * 2;";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef function = findAtText(&info, source, "double");
  InfoRef parameter = findAtText(&info, source, "amount: i64");

  assert(info.defs[parameter.index].kind == DEF_PARAMETER);
  assert(info.defs[parameter.index].parent.table == INFO_DEF);
  assert(info.defs[parameter.index].parent.index == function.index);

  finish(&info);
}

static void testTheValueOfAShortFunctionIsInsideTheFunction(void) {
  const char *source = "fun main(): unit {}\n"
                       "fun double(amount: i64): i64 = amount * 2;";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef function = findAtText(&info, source, "double");
  int value = findExpr(&info, source, "amount * 2");

  assert(info.exprs[value].parent.table == INFO_DEF);
  assert(info.exprs[value].parent.index == function.index);

  finish(&info);
}

static void testAFunctionInsideAFunctionIsInsideItsBody(void) {
  const char *source =
      "fun main(): unit { fun double(amount: i64): i64 = amount * 2; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef inner = findAtText(&info, source, "double");
  int body =
      findExpr(&info, source, "{ fun double(amount: i64): i64 = amount * 2; }");

  assert(info.defs[inner.index].kind == DEF_FUNCTION);
  assert(info.defs[inner.index].parent.table == INFO_EXPR);
  assert(info.defs[inner.index].parent.index == body);

  finish(&info);
}

static const char *const TWO_LETS =
    "fun main(): unit { let price = 100; let total = price; }";

// Adds a second use over the use of `price`, which refers to `total`, as the
// name in a shorthand does. Gives the two uses and the declaration of `total`.
static void addSecondUseOfPrice(TypeInfo *info, int *firstUse, int *secondUse,
                                int *totalDeclaration) {
  InfoRef use = findAtText(info, TWO_LETS, "price; }");
  InfoRef total = findAtText(info, TWO_LETS, "total = price");

  assert(use.table == INFO_USE && total.table == INFO_DEF);
  *firstUse = use.index;
  *totalDeclaration = total.index;
  *secondUse = typeInfoAddUse(info, info->uses[use.index].span, total.index,
                              INFO_NO_REF);
}

static void testFindUsesAtGivesEveryUseOverTheSameName(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(TWO_LETS, &info));

  int firstUse, secondUse, totalDeclaration;
  int found[4];

  addSecondUseOfPrice(&info, &firstUse, &secondUse, &totalDeclaration);

  int count =
      typeInfoFindUsesAt(&info, 1, offsetOf(TWO_LETS, "price; }", 0), found, 4);

  assert(count == 2);
  assert(found[0] == firstUse);
  assert(found[1] == secondUse);
  assert(info.uses[found[1]].def == totalDeclaration);

  finish(&info);
}

static void testFindUsesAtStopsAtTheRoomItIsGiven(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(TWO_LETS, &info));

  int firstUse, secondUse, totalDeclaration;
  int found[1];

  addSecondUseOfPrice(&info, &firstUse, &secondUse, &totalDeclaration);

  int count =
      typeInfoFindUsesAt(&info, 1, offsetOf(TWO_LETS, "price; }", 0), found, 1);

  assert(count == 1);
  assert(found[0] == firstUse);

  finish(&info);
}

static void testFindUsesAtGivesNothingOnADeclaration(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(TWO_LETS, &info));

  int found[4];

  assert(typeInfoFindUsesAt(&info, 1, offsetOf(TWO_LETS, "price = 100", 0),
                            found, 4) == 0);

  finish(&info);
}

static void testFindUsesAtGivesNothingOnAKeyword(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(TWO_LETS, &info));

  int found[4];

  assert(typeInfoFindUsesAt(&info, 1, offsetOf(TWO_LETS, "let price", 0), found,
                            4) == 0);

  finish(&info);
}

static void testAFieldIsInsideItsStruct(void) {
  const char *source = "struct Account { pub var balance: i64; }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef account = findAtText(&info, source, "Account");
  InfoRef balance = findAtText(&info, source, "balance");

  assert(info.defs[balance.index].kind == DEF_FIELD);
  assert(info.defs[balance.index].parent.table == INFO_DEF);
  assert(info.defs[balance.index].parent.index == account.index);

  finish(&info);
}

static void testAStructIsInsideNothing(void) {
  const char *source = "struct Account { pub var balance: i64; }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef account = findAtText(&info, source, "Account");

  assert(info.defs[account.index].kind == DEF_STRUCT);
  assert(info.defs[account.index].parent.index == -1);

  finish(&info);
}

static void testATraitMethodIsInsideItsTrait(void) {
  const char *source = "trait Priced { fun total(self): i64; }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef trait = findAtText(&info, source, "Priced");
  InfoRef method = findAtText(&info, source, "total");

  assert(info.defs[method.index].kind == DEF_METHOD);
  assert(info.defs[method.index].parent.table == INFO_DEF);
  assert(info.defs[method.index].parent.index == trait.index);

  finish(&info);
}

static void testAMethodIsInsideItsStruct(void) {
  const char *source =
      "struct Counter { pub var count: i64; }\n"
      "impl Counter { pub fun next(self): i64 { return 1; } }\n"
      "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef counter = findAtText(&info, source, "Counter {");
  InfoRef method = findAtText(&info, source, "next");

  assert(info.defs[method.index].kind == DEF_METHOD);
  assert(info.defs[method.index].parent.table == INFO_DEF);
  assert(info.defs[method.index].parent.index == counter.index);

  finish(&info);
}

static void testTheBodyOfAMethodIsInsideTheMethod(void) {
  const char *source =
      "struct Counter { pub var count: i64; }\n"
      "impl Counter { pub fun next(self): i64 { return 1; } }\n"
      "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef method = findAtText(&info, source, "next");
  int body = findExpr(&info, source, "{ return 1; }");

  assert(info.exprs[body].parent.table == INFO_DEF);
  assert(info.exprs[body].parent.index == method.index);

  finish(&info);
}

static void testAVariantIsInsideItsEnum(void) {
  const char *source = "enum Shape { Dot, Rect { width: f64 } }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef shape = findAtText(&info, source, "Shape");
  InfoRef rect = findAtText(&info, source, "Rect");

  assert(info.defs[shape.index].kind == DEF_ENUM);
  assert(info.defs[rect.index].kind == DEF_VARIANT);
  assert(info.defs[rect.index].parent.index == shape.index);

  finish(&info);
}

static void testTheValueOfAVariantIsInsideTheVariant(void) {
  const char *source = "enum Shape { Dot, Rect { width: f64 } }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef rect = findAtText(&info, source, "Rect");
  InfoRef width = findAtText(&info, source, "width");

  assert(info.defs[width.index].kind == DEF_FIELD);
  assert(info.defs[width.index].parent.index == rect.index);

  finish(&info);
}

static void testAMethodOfAnEnumIsInsideTheEnum(void) {
  const char *source = "enum Shape { Dot, Rect { width: f64 } }\n"
                       "impl Shape { pub fun sides(self): i64 { return 1; } }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef shape = findAtText(&info, source, "Shape {");
  InfoRef method = findAtText(&info, source, "sides");

  assert(info.defs[method.index].kind == DEF_METHOD);
  assert(info.defs[method.index].parent.index == shape.index);

  finish(&info);
}

static void testAPatternWithTheSameSpanIsAddedOnce(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoAddPat(&info, spanAt(1, 0, 3), INFO_NO_REF);
  int again = typeInfoAddPat(&info, spanAt(1, 0, 3), exprRef(0));

  assert(again == first);
  assert(info.patCount == 1);

  typeInfoFree(&info);
}

static void testAPatternWithAnotherSpanIsAnotherEntry(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoAddPat(&info, spanAt(1, 0, 3), INFO_NO_REF);
  int other = typeInfoAddPat(&info, spanAt(1, 4, 5), INFO_NO_REF);

  assert(first == 0);
  assert(other == 1);
  assert(info.patCount == 2);

  typeInfoFree(&info);
}

static const char *const NESTED_PATTERN =
    "fun main(): unit { let (width, (height, depth)) = (1, (2, 3)); }";

static void testAPatternInsideAPatternIsInsideIt(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(NESTED_PATTERN, &info));

  InfoRef outer = findAtText(&info, NESTED_PATTERN, "(width,");
  InfoRef inner = findAtText(&info, NESTED_PATTERN, "(height,");

  assert(outer.table == INFO_PAT && inner.table == INFO_PAT);
  assert(info.pats[inner.index].parent.table == INFO_PAT);
  assert(info.pats[inner.index].parent.index == outer.index);

  finish(&info);
}

static void testANameInANestedPatternIsInsideTheInnerPattern(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(NESTED_PATTERN, &info));

  InfoRef inner = findAtText(&info, NESTED_PATTERN, "(height,");
  InfoRef height = findAtText(&info, NESTED_PATTERN, "height,");

  assert(height.table == INFO_DEF);
  assert(info.defs[height.index].parent.table == INFO_PAT);
  assert(info.defs[height.index].parent.index == inner.index);

  finish(&info);
}

static void testANameBesideANestedPatternIsInsideTheOuterPattern(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(NESTED_PATTERN, &info));

  InfoRef outer = findAtText(&info, NESTED_PATTERN, "(width,");
  InfoRef width = findAtText(&info, NESTED_PATTERN, "width,");

  assert(info.defs[width.index].parent.table == INFO_PAT);
  assert(info.defs[width.index].parent.index == outer.index);

  finish(&info);
}

static const char *const PRICE_AND_TOTAL =
    "fun main(): unit { let price = 100; let total = price + 20; }";

static void testFindAtOnANameGivesItsDeclaration(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  InfoRef found = findAtText(&info, PRICE_AND_TOTAL, "price = 100");

  assert(found.table == INFO_DEF);
  assert(info.defs[found.index].nameSpan.startOffset ==
         offsetOf(PRICE_AND_TOTAL, "price = 100", 0));

  finish(&info);
}

static void testFindAtOnAUseGivesTheUseNotItsExpression(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  InfoRef found = findAtText(&info, PRICE_AND_TOTAL, "price + 20");

  assert(found.table == INFO_USE);
  assert(info.defs[info.uses[found.index].def].nameSpan.startOffset ==
         offsetOf(PRICE_AND_TOTAL, "price = 100", 0));

  finish(&info);
}

static void testFindAtOnAnOperatorGivesTheWholeOperation(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  InfoRef found = findAtText(&info, PRICE_AND_TOTAL, "+ 20");

  assert(found.table == INFO_EXPR);
  assert(info.exprs[found.index].span.startOffset ==
         offsetOf(PRICE_AND_TOTAL, "price + 20", 0));
  assert(info.exprs[found.index].span.endOffset ==
         offsetOf(PRICE_AND_TOTAL, "price + 20", 10));

  finish(&info);
}

static void testFindAtOnALiteralGivesTheLiteral(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  InfoRef found = findAtText(&info, PRICE_AND_TOTAL, "20;");

  assert(found.table == INFO_EXPR);
  assert(info.exprs[found.index].span.endOffset -
             info.exprs[found.index].span.startOffset ==
         2);

  finish(&info);
}

static void testFindAtBetweenStatementsGivesTheBlock(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  InfoRef found = findAtText(&info, PRICE_AND_TOTAL, " let total");

  assert(found.table == INFO_EXPR);
  assert(info.exprs[found.index].span.startOffset ==
         offsetOf(PRICE_AND_TOTAL, "{ let price", 0));

  finish(&info);
}

static void testFindAtTheEndOfASpanIsOutsideIt(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  // The space after the use of `price` belongs to `price + 20`
  InfoRef found =
      typeInfoFindAt(&info, 1, offsetOf(PRICE_AND_TOTAL, "price + 20", 5));

  assert(found.table == INFO_EXPR);

  finish(&info);
}

static void testFindAtBeforeTheFirstEntryGivesNothing(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  assert(typeInfoFindAt(&info, 1, 0).index == -1);

  finish(&info);
}

static void testFindAtTheEndOfTheSourceGivesNothing(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  assert(typeInfoFindAt(&info, 1, (int)strlen(PRICE_AND_TOTAL)).index == -1);

  finish(&info);
}

static void testFindAtPastTheSourceGivesNothing(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  assert(typeInfoFindAt(&info, 1, 9999).index == -1);

  finish(&info);
}

static void testFindAtInAnotherFileGivesNothing(void) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(PRICE_AND_TOTAL, &info));

  assert(typeInfoFindAt(&info, 7, offsetOf(PRICE_AND_TOTAL, "price + 20", 0))
             .index == -1);

  finish(&info);
}

static void testFindAtSkipsADeclarationWithoutAType(void) {
  const char *source =
      "fun main(): unit { let total = 1 + \"x\"; let doubled = total; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(!check(source, &info));

  // `total` has no type, so the block around it answers instead
  InfoRef found = findAtText(&info, source, "total = 1");

  assert(found.table == INFO_EXPR);

  finish(&info);
}

static void testFindAtSkipsAUseWithoutAType(void) {
  const char *source =
      "fun main(): unit { let total = 1 + \"x\"; let doubled = total; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(!check(source, &info));

  InfoRef found = findAtText(&info, source, "total; }");

  assert(found.table == INFO_EXPR);

  finish(&info);
}

int main(void) {
  testInitIsEmpty();
  testAddGivesNextPosition();
  testSameSpanIsTheSameEntry();
  testSpansThatDifferAreDifferentEntries();
  testLookupSurvivesGrowth();
  testSameNameSpanReplacesTheDef();
  testSameSpanAndDeclarationReplaceTheUse();
  testANameOfTwoDeclarationsHasTwoUses();
  testUsesOfOneNameSurviveGrowth();
  testDefsAndUsesSurviveGrowth();
  testFreeLeavesItEmpty();
  testCheckWithInfoAcceptsAGoodProgram();
  testCheckWithInfoRejectsABadProgram();
  testCheckWithNoInfoGivesTheSameAnswers();
  testExpressionsAreRecordedWithTheirTypes();
  testRetypedLiteralKeepsItsFinalType();
  testExpressionWithAnErrorHasNoType();
  testTheBodyOfAFunctionIsInsideTheFunction();
  testAParameterIsInsideItsFunction();
  testTheValueOfAShortFunctionIsInsideTheFunction();
  testAFunctionInsideAFunctionIsInsideItsBody();
  testFindUsesAtGivesEveryUseOverTheSameName();
  testFindUsesAtStopsAtTheRoomItIsGiven();
  testFindUsesAtGivesNothingOnADeclaration();
  testFindUsesAtGivesNothingOnAKeyword();
  testAFieldIsInsideItsStruct();
  testAStructIsInsideNothing();
  testATraitMethodIsInsideItsTrait();
  testAMethodIsInsideItsStruct();
  testTheBodyOfAMethodIsInsideTheMethod();
  testAVariantIsInsideItsEnum();
  testTheValueOfAVariantIsInsideTheVariant();
  testAMethodOfAnEnumIsInsideTheEnum();
  testAPatternWithTheSameSpanIsAddedOnce();
  testAPatternWithAnotherSpanIsAnotherEntry();
  testAPatternInsideAPatternIsInsideIt();
  testANameInANestedPatternIsInsideTheInnerPattern();
  testANameBesideANestedPatternIsInsideTheOuterPattern();
  testFindAtOnANameGivesItsDeclaration();
  testFindAtOnAUseGivesTheUseNotItsExpression();
  testFindAtOnAnOperatorGivesTheWholeOperation();
  testFindAtOnALiteralGivesTheLiteral();
  testFindAtBetweenStatementsGivesTheBlock();
  testFindAtTheEndOfASpanIsOutsideIt();
  testFindAtBeforeTheFirstEntryGivesNothing();
  testFindAtTheEndOfTheSourceGivesNothing();
  testFindAtPastTheSourceGivesNothing();
  testFindAtInAnotherFileGivesNothing();
  testFindAtSkipsADeclarationWithoutAType();
  testFindAtSkipsAUseWithoutAType();
  return 0;
}
