#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/ast.h"
#include "../src/parser.h"
#include "../src/scanner.h"
#include "../src/source_error.h"
#include "../src/strbuf.h"
#include "../src/type_info.h"
#include "../src/typecheck.h"
#include "stdlib_source.h"

static void assertEmpty(const TypeInfo *info) {
  assert(info->exprCount == 0);
  assert(info->patCount == 0);
  assert(info->defCount == 0);
  assert(info->useCount == 0);
  assert(info->scopeCount == 0);
  assert(info->scopeNameCount == 0);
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
  assert(info.scopes == NULL);
  assert(info.scopeNames == NULL);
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

static const char *const COPIED_TICKETS =
    "struct Ticket { pub var price: i64; }\n"
    "fun main(): unit {\n"
    "  let copy_list = @list_copy;\n"
    "  let sold = [Ticket { price: 25 }];\n"
    "  @println(copy_list(sold)[0].price);\n"
    "  copy_list(sold)[0].price = 30;\n"
    "}\n";

static void assertMember(const TypeInfo *info, int position, const char *source,
                         const char *text, int shift) {
  const InfoMember *member = &info->members[position];
  int start = offsetOf(source, text, shift);

  assert(member->name.length == (int)strlen("price"));
  assert(memcmp(internedNameChars(member->name), "price", strlen("price")) ==
         0);
  assert(member->span.startOffset == start);
  assert(member->span.endOffset == start + (int)strlen("price"));
}

static void testMembersOfAValueWithAnUnknownTypeAreListed(void) {
  TypeInfo info;
  typeInfoInit(&info);

  assert(check(COPIED_TICKETS, &info));

  assert(info.memberCount == 2);
  assertMember(&info, 0, COPIED_TICKETS, ".price);", 1);
  assertMember(&info, 1, COPIED_TICKETS, "price = 30", 0);

  finish(&info);
}

static void testAMemberOfAValueWithAKnownTypeIsNotListed(void) {
  TypeInfo info;
  typeInfoInit(&info);

  assert(check("struct Ticket { pub var price: i64; }\n"
               "fun main(): unit {\n"
               "  let ticket = Ticket { price: 25 };\n"
               "  ticket.price = ticket.price + 5;\n"
               "}\n",
               &info));

  assert(info.memberCount == 0);

  finish(&info);
}

static void testTheTopLevelScopeIsAddedOnce(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoTopLevelScope(&info);
  int second = typeInfoTopLevelScope(&info);

  assert(first == second);
  assert(info.scopeCount == 1);
  assert(info.scopes[first].isTopLevel);

  typeInfoFree(&info);
}

static void testAScopeWithTheSameSpanIsAddedOnce(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoAddScope(&info, spanAt(1, 10, 20));
  int second = typeInfoAddScope(&info, spanAt(1, 10, 20));
  int other = typeInfoAddScope(&info, spanAt(1, 12, 18));

  assert(first == second);
  assert(other != first);

  typeInfoFree(&info);
}

static void testANameIsInAScopeOnce(void) {
  TypeInfo info;
  typeInfoInit(&info);
  int scope = typeInfoAddScope(&info, spanAt(1, 10, 20));
  int price = typeInfoAddDef(&info, defAt(spanAt(1, 12, 13), DEF_VARIABLE));

  typeInfoAddScopeName(&info, scope, price, 15);
  typeInfoAddScopeName(&info, scope, price, 15);

  assert(info.scopeNameCount == 1);

  typeInfoFree(&info);
}

static void testScopesAndTheirNamesSurviveGrowth(void) {
  TypeInfo info;
  typeInfoInit(&info);

  for (int i = 0; i < 100; i++) {
    int scope = typeInfoAddScope(&info, spanAt(1, i * 10, i * 10 + 9));
    int def = typeInfoAddDef(
        &info, defAt(spanAt(1, i * 10, i * 10 + 1), DEF_VARIABLE));
    typeInfoAddScopeName(&info, scope, def, i * 10 + 2);
  }

  for (int i = 0; i < 100; i++) {
    InfoScopeName name = info.scopeNames[i];

    assert(info.scopes[name.scope].span.startOffset == i * 10);
    assert(info.defs[name.def].nameSpan.startOffset == i * 10);
    assert(name.visibleFrom == i * 10 + 2);
  }

  typeInfoFree(&info);
}

// Looks for the first visible name written as `name`
typedef struct {
  const char *name;
  int def;
} NameSearch;

static void keepFirstOfName(const TypeInfo *info, int def, void *context) {
  NameSearch *search = context;

  if (search->def < 0 &&
      info->defs[def].name.length == (int)strlen(search->name) &&
      memcmp(internedNameChars(info->defs[def].name), search->name,
             strlen(search->name)) == 0)
    search->def = def;
}

// The declaration `name` refers to at `offset` of the file `fileId`, or -1 when
// the name can't be used there
static int visibleDef(const TypeInfo *info, int fileId, int offset,
                      const char *name) {
  NameSearch search = {.name = name, .def = -1};
  typeInfoForEachVisibleName(info, fileId, offset, keepFirstOfName, &search);
  return search.def;
}

// Where the declaration `name` refers to is written, when the name is used at
// the first `place` in `source`. Gives -1 when it can't be used there
static int declaredAt(const TypeInfo *info, const char *source,
                      const char *place, const char *name) {
  int def = visibleDef(info, 1, offsetOf(source, place, 0), name);
  return def < 0 ? -1 : info->defs[def].nameSpan.startOffset;
}

static void testALocalIsVisibleOnlyAfterItsDeclaration(void) {
  const char *source =
      "fun main(): unit { @println(1); let price = 100; @println(2); }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "1);", "price") == -1);
  assert(declaredAt(&info, source, "2);", "price") ==
         offsetOf(source, "price", 0));

  finish(&info);
}

static void testALocalIsNotVisibleInItsOwnValue(void) {
  const char *source =
      "fun main(): unit { let price = 100; { let price = price + 5; } }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "price + 5", "price") ==
         offsetOf(source, "price = 100", 0));

  finish(&info);
}

static void testNamesOfAPatternAreNotVisibleInItsValue(void) {
  const char *source = "fun main(): unit {\n"
                       "  let tea = 1; let cake = 2;\n"
                       "  { let (tea, cake) = (cake, tea); @println(tea); }\n"
                       "}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "cake, tea);", "cake") ==
         offsetOf(source, "cake = 2", 0));
  assert(declaredAt(&info, source, "tea); @println", "tea") ==
         offsetOf(source, "tea = 1", 0));
  assert(declaredAt(&info, source, "@println(tea)", "tea") ==
         offsetOf(source, "tea, cake) =", 0));

  finish(&info);
}

static void testAnInnerNameHidesAnOuterOneUntilItsBlockEnds(void) {
  const char *source = "fun main(): unit {\n"
                       "  let price = 100;\n"
                       "  { let price = 5; @println(1); }\n"
                       "  @println(2);\n"
                       "}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "@println(1)", "price") ==
         offsetOf(source, "price = 5", 0));
  assert(declaredAt(&info, source, "@println(2)", "price") ==
         offsetOf(source, "price = 100", 0));

  finish(&info);
}

static void testAParameterIsVisibleInTheBodyOnly(void) {
  const char *source = "fun main(): unit {}\n"
                       "fun double(amount: i64): i64 { return 2 * amount; }\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "2 * amount", "amount") ==
         offsetOf(source, "amount", 0));
  assert(declaredAt(&info, source, "i64 {", "amount") == -1);
  assert(declaredAt(&info, source, "main", "amount") == -1);

  finish(&info);
}

static void testAParameterIsVisibleInAShortBody(void) {
  const char *source = "fun main(): unit {}\n"
                       "fun double(amount: i64): i64 = 2 * amount;\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "2 * amount", "amount") ==
         offsetOf(source, "amount", 0));

  finish(&info);
}

static void testALambdaParameterIsVisibleInItsBodyOnly(void) {
  const char *source =
      "fun main(): unit {\n"
      "  let double = fun (amount: i64): i64 { return 2 * amount; };\n"
      "  @println(double(4));\n"
      "}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "2 * amount", "amount") ==
         offsetOf(source, "amount", 0));
  assert(declaredAt(&info, source, "@println", "amount") == -1);

  finish(&info);
}

static void testALocalFunctionIsVisibleInItsOwnBody(void) {
  const char *source = "fun main(): unit {\n"
                       "  @println(1);\n"
                       "  fun countdown(from: i64): unit { if (from > 0) "
                       "countdown(from - 1); }\n"
                       "}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "countdown(from - 1)", "countdown") ==
         offsetOf(source, "countdown", 0));
  assert(declaredAt(&info, source, "1);", "countdown") == -1);

  finish(&info);
}

static void testAForVariableIsVisibleInTheLoopOnly(void) {
  const char *source =
      "fun main(): unit {\n"
      "  for (let cup = 0; cup < 3; cup = cup + 1) { @println(1); }\n"
      "  @println(2);\n"
      "}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  int declaration = offsetOf(source, "cup = 0", 0);

  assert(declaredAt(&info, source, "0;", "cup") == -1);
  assert(declaredAt(&info, source, "cup < 3", "cup") == declaration);
  assert(declaredAt(&info, source, "cup + 1", "cup") == declaration);
  assert(declaredAt(&info, source, "1); }", "cup") == declaration);
  assert(declaredAt(&info, source, "2);", "cup") == -1);

  finish(&info);
}

static void testANameOfAMatchArmIsVisibleInItsOwnArmOnly(void) {
  const char *source = "enum Order { Empty, Cups(i64) }\n"
                       "fun main(): unit {\n"
                       "  match (Order::Cups(2)) {\n"
                       "    Order::Cups(count) => { @println(1); }\n"
                       "    Order::Empty => { @println(2); }\n"
                       "  }\n"
                       "}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "1);", "count") ==
         offsetOf(source, "count", 0));
  assert(declaredAt(&info, source, "2); }", "count") == -1);

  finish(&info);
}

static void testSelfIsVisibleInAMethodBody(void) {
  const char *source = "struct Tea { pub grams: i64; }\n"
                       "impl Tea {\n"
                       "  pub fun weight(self): i64 = 1 * self.grams;\n"
                       "  pub fun origin(): i64 = 7;\n"
                       "}\n"
                       "fun main(): unit {}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "1 * self", "self") ==
         offsetOf(source, "self", 0));
  assert(declaredAt(&info, source, "7;", "self") == -1);

  finish(&info);
}

// Checks that `Item`, declared at the first `Item` in `source`, can be used at
// the first `inside` and not at the first `outside`
static void assertItemIsVisible(const char *source, const char *inside,
                                const char *outside) {
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, inside, "Item") ==
         offsetOf(source, "Item", 0));
  assert(declaredAt(&info, source, outside, "Item") == -1);

  finish(&info);
}

static void testATypeParameterOfAFunctionIsVisibleInIt(void) {
  assertItemIsVisible("fun keep[Item](item: Item): Item = item;\n"
                      "fun main(): unit {}\n",
                      "Item = item", "main");
}

static void testATypeParameterOfALocalFunctionIsVisibleInIt(void) {
  assertItemIsVisible("fun main(): unit {\n"
                      "  fun keep[Item](item: Item): Item = item;\n"
                      "  @println(keep(1));\n"
                      "}\n",
                      "Item = item", "@println");
}

static void testATypeParameterOfAStructIsVisibleInIt(void) {
  assertItemIsVisible("struct Box[Item] { pub content: Item; }\n"
                      "fun main(): unit {}\n",
                      "Item; }", "main");
}

static void testATypeParameterOfAnEnumIsVisibleInIt(void) {
  assertItemIsVisible("enum Shelf[Item] { Bare, Holds(Item) }\n"
                      "fun main(): unit {}\n",
                      "Item) }", "main");
}

static void testATypeParameterOfATraitIsVisibleInIt(void) {
  assertItemIsVisible("trait Holder[Item] { fun content(self): Item; }\n"
                      "fun main(): unit {}\n",
                      "Item; }", "main");
}

static void testATypeParameterOfATypeAliasIsVisibleInIt(void) {
  assertItemIsVisible("type Pair[Item] = (Item, Item);\n"
                      "fun main(): unit {}\n",
                      "(Item, Item)", "main");
}

static void testATypeParameterOfAMethodIsVisibleInIt(void) {
  assertItemIsVisible("struct Tea { pub grams: i64; }\n"
                      "impl Tea {\n"
                      "  pub fun swap[Item](self, item: Item): Item = item;\n"
                      "  pub fun weight(self): i64 = self.grams;\n"
                      "}\n"
                      "fun main(): unit {}\n",
                      "Item = item", "weight");
}

static void testATypeParameterOfAnImplIsVisibleInItsMethods(void) {
  const char *source = "struct Box[Item] { pub content: Item; }\n"
                       "impl Box[Thing] {\n"
                       "  pub fun open(self): Thing = self.content;\n"
                       "}\n"
                       "fun main(): unit {}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "self.content", "Thing") ==
         offsetOf(source, "Thing", 0));
  assert(declaredAt(&info, source, "self.content", "Item") == -1);
  assert(declaredAt(&info, source, "main", "Thing") == -1);

  finish(&info);
}

static void testATypeParameterOfATraitImplIsVisibleInItsMethods(void) {
  const char *source =
      "struct Box[Item] { pub content: Item; }\n"
      "trait Opened { fun open(self): i64; }\n"
      "impl[Thing] Opened for Box[Thing] { fun open(self): i64 = 7; }\n"
      "fun main(): unit {}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(declaredAt(&info, source, "7;", "Thing") ==
         offsetOf(source, "Thing", 0));
  assert(declaredAt(&info, source, "main", "Thing") == -1);

  finish(&info);
}

static void testATopLevelNameIsVisibleBeforeItsDeclaration(void) {
  const char *source = "fun main(): unit { @println(1); }\n"
                       "struct Tea { pub grams: i64; }\n"
                       "enum Order { Empty, Paid }\n"
                       "trait Priced { fun price(self): i64; }\n"
                       "type Grams = i64;\n"
                       "fun brew(): unit {}\n"
                       "let shop = \"Leaf\";\n";
  const char *const names[] = {"Tea",   "Order", "Priced",
                               "Grams", "brew",  "shop"};
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  for (int i = 0; i < 6; i++)
    assert(declaredAt(&info, source, "1);", names[i]) ==
           offsetOf(source, names[i], 0));

  finish(&info);
}

static void testATopLevelNameIsVisibleInAnotherFile(void) {
  const char *source = "fun main(): unit {}\nfun brew(): unit {}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(visibleDef(&info, 2, 0, "brew") >= 0);

  finish(&info);
}

static void countBerries(const TypeInfo *info, int def, void *context) {
  int *count = context;

  if (info->defs[def].name.length == 5 &&
      memcmp(internedNameChars(info->defs[def].name), "berry", 5) == 0)
    (*count)++;
}

// `stop` is a variable, so only typing the call to it shows that the `else`
// never ends. The checker then checks both branches again
static void testABlockCheckedTwiceHasEachNameOnce(void) {
  const char *source = "fun halt(): never = halt();\n"
                       "fun pick(open: bool): i64 {\n"
                       "  if (open) { let berry = 3; berry } else {\n"
                       "    let stop = fun (): never { halt(); };\n"
                       "    stop();\n"
                       "  }\n"
                       "}\n"
                       "fun main(): unit {}\n";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  int count = 0;
  typeInfoForEachVisibleName(&info, 1, offsetOf(source, "berry }", 0),
                             countBerries, &count);

  assert(count == 1);

  finish(&info);
}

typedef struct {
  const TypeInfo *info;
  int fileId;
  int missing;
  // The type whose impl the walk is in, or NULL
  const Type *insideImplOf;
} Coverage;

static void walk(Coverage *coverage, const AstNode *node);

static bool hasEntry(const Coverage *coverage, const AstNode *node,
                     bool isPattern) {
  const TypeInfo *info = coverage->info;
  int count = isPattern ? info->patCount : info->exprCount;

  for (int i = 0; i < count; i++) {
    Span span = isPattern ? info->pats[i].span : info->exprs[i].span;

    if (span.fileId == coverage->fileId &&
        span.startOffset == node->span.startOffset &&
        span.endOffset == node->span.endOffset)
      return true;
  }

  return false;
}

// True if the node starts with the name of a trait, a struct or an enum, which
// is a type and not a value
static bool namesAType(const Coverage *coverage, const AstNode *node) {
  const TypeInfo *info = coverage->info;

  for (int i = 0; i < info->useCount; i++) {
    const InfoUse *use = &info->uses[i];
    DefKind kind = info->defs[use->def].kind;

    if (use->span.fileId == coverage->fileId &&
        use->span.startOffset == node->span.startOffset &&
        (kind == DEF_STRUCT || kind == DEF_ENUM || kind == DEF_TRAIT ||
         kind == DEF_TYPE_ALIAS || kind == DEF_BUILTIN ||
         kind == DEF_GENERIC_PARAM))
      return true;
  }

  return false;
}

static void findListed(InternedName name, const Member *member, void *context) {
  NameSearch *search = context;
  (void)member;

  if (name.length == (int)strlen(search->name) &&
      memcmp(internedNameChars(name), search->name, strlen(search->name)) == 0)
    search->def = 0;
}

// Requires that a member the checker accepts on a value is in the list of the
// members of the value's type. The position of a tuple is not in it.
static void requireListedMember(Coverage *coverage, const GetNode *get) {
  const TypeInfo *info = coverage->info;
  Type *receiver = NULL;
  bool isAccepted = false;

  for (int i = 0; i < info->exprCount; i++) {
    if (info->exprs[i].span.fileId == coverage->fileId &&
        info->exprs[i].span.startOffset == get->object->span.startOffset &&
        info->exprs[i].span.endOffset == get->object->span.endOffset)
      receiver = info->exprs[i].type;
  }

  for (int i = 0; i < info->useCount; i++) {
    if (info->uses[i].span.fileId == coverage->fileId &&
        info->uses[i].span.startOffset == get->nameSpan.startOffset)
      isAccepted = true;
  }

  if (receiver == NULL || !isAccepted)
    return;

  char name[64];
  assert(get->name.length < (int)sizeof(name));
  snprintf(name, sizeof(name), "%.*s", get->name.length, get->name.start);

  NameSearch search = {.name = name, .def = -1};
  typchkForEachMember(typchkSessionEnv(), receiver, coverage->insideImplOf,
                      findListed, &search);

  if (search.def < 0) {
    fprintf(stderr, "'%s' at %d:%d of file %d is not a member of %s\n", name,
            get->nameSpan.startLine + 1, get->nameSpan.startColumn + 1,
            coverage->fileId, typeToString(receiver));
    coverage->missing++;
  }
}

static void requireEntry(Coverage *coverage, const AstNode *node,
                         bool isPattern) {
  if (hasEntry(coverage, node, isPattern) ||
      (node->kind == NODE_VARIABLE && namesAType(coverage, node)))
    return;

  fprintf(stderr, "no entry for the %s at %d:%d of file %d\n",
          isPattern ? "pattern" : "expression", node->span.startLine + 1,
          node->span.startColumn + 1, coverage->fileId);
  coverage->missing++;
}

// A call of a variant, of a trait's method as in `Priced.total(item)` or of a
// built-in such as `@println` names a declaration, not a value
static void walkCallee(Coverage *coverage, const AstNode *callee) {
  if (callee->kind == NODE_VARIANT)
    return;

  if (callee->kind == NODE_VARIABLE && callee->as.variable.name.start[0] == '@')
    return;

  if (callee->kind == NODE_GET && !hasEntry(coverage, callee, false) &&
      namesAType(coverage, callee->as.get.object))
    return;

  walk(coverage, callee);
}

static void walkBlock(Coverage *coverage, const BlockNode *block) {
  for (int i = 0; i < block->count; i++)
    walk(coverage, block->stmts[i]);

  walk(coverage, block->value);
}

static void walkFunction(Coverage *coverage, const FunctionNode *function) {
  if (function->isTraitSignature || function->isNative)
    return;

  if (function->exprBody != NULL)
    walk(coverage, function->exprBody);
  else
    walkBlock(coverage, &function->body);
}

// The type an impl is for, or NULL for a list, array or tuple
static const Type *implTarget(const Coverage *coverage, const ImplNode *impl) {
  const TypeInfo *info = coverage->info;

  for (int i = 0; i < info->useCount; i++) {
    const InfoUse *use = &info->uses[i];

    if (impl->targetKind == IMPL_TARGET_NAME &&
        use->span.fileId == coverage->fileId &&
        use->span.startOffset == impl->targetNameSpan.startOffset)
      return info->defs[use->def].type;
  }

  return NULL;
}

static void walkAll(Coverage *coverage, AstNode *const *nodes, int count) {
  for (int i = 0; i < count; i++)
    walk(coverage, nodes[i]);
}

static void walk(Coverage *coverage, const AstNode *node) {
  if (node == NULL || node->kind == NODE_ERROR)
    return;

  switch (node->kind) {
  case NODE_LITERAL:
  case NODE_VARIABLE:
  case NODE_SELF:
  case NODE_VARIANT:
    requireEntry(coverage, node, false);
    break;
  case NODE_UNARY:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.unary.operand);
    break;
  case NODE_BINARY:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.binary.left);
    walk(coverage, node->as.binary.right);
    break;
  case NODE_GROUPING:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.grouping.inner);
    break;
  case NODE_ASSIGN:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.assign.value);
    break;
  case NODE_AND:
  case NODE_OR:
  case NODE_OR_ELSE:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.logical.left);
    walk(coverage, node->as.logical.right);
    break;
  case NODE_CALL:
    requireEntry(coverage, node, false);
    walkCallee(coverage, node->as.call.callee);
    walkAll(coverage, node->as.call.args, node->as.call.argCount);
    break;
  case NODE_GET:
    requireEntry(coverage, node, false);
    requireListedMember(coverage, &node->as.get);
    walk(coverage, node->as.get.object);
    break;
  case NODE_SET:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.set.object);
    walk(coverage, node->as.set.value);
    break;
  case NODE_INDEX_GET:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.indexGet.object);
    walk(coverage, node->as.indexGet.index);
    break;
  case NODE_INDEX_SET:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.indexSet.object);
    walk(coverage, node->as.indexSet.index);
    walk(coverage, node->as.indexSet.value);
    break;
  case NODE_EXPR_STMT:
    walk(coverage, node->as.exprStmt.expr);
    break;
  case NODE_VAR_DECL:
    walk(coverage, node->as.varDecl.initializer);
    break;
  case NODE_BLOCK:
    requireEntry(coverage, node, false);
    walkBlock(coverage, &node->as.block);
    break;
  case NODE_IF:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.if_.condition);
    walk(coverage, node->as.if_.thenBranch);
    walk(coverage, node->as.if_.elseBranch);
    break;
  case NODE_WHILE:
    walk(coverage, node->as.while_.condition);
    walk(coverage, node->as.while_.body);
    break;
  case NODE_FOR:
    walk(coverage, node->as.for_.init);
    walk(coverage, node->as.for_.condition);
    walk(coverage, node->as.for_.increment);
    walk(coverage, node->as.for_.body);
    break;
  case NODE_RETURN:
    walk(coverage, node->as.return_.value);
    break;
  case NODE_FUNCTION:
    if (node->as.function.isLambda)
      requireEntry(coverage, node, false);
    walkFunction(coverage, &node->as.function);
    break;
  case NODE_STRUCT_INIT:
    requireEntry(coverage, node, false);
    for (int i = 0; i < node->as.structInit.fieldCount; i++)
      walk(coverage, node->as.structInit.fields[i].value);
    break;
  case NODE_IMPL:
    coverage->insideImplOf = implTarget(coverage, &node->as.impl);
    for (int i = 0; i < node->as.impl.methodCount; i++)
      walkFunction(coverage, node->as.impl.methods[i]);
    coverage->insideImplOf = NULL;
    break;
  case NODE_ARRAY:
    requireEntry(coverage, node, false);
    walkAll(coverage, node->as.array.items, node->as.array.count);
    break;
  case NODE_TUPLE:
    requireEntry(coverage, node, false);
    walkAll(coverage, node->as.tuple.items, node->as.tuple.count);
    break;
  case NODE_INTERP_STRING:
    requireEntry(coverage, node, false);
    for (int i = 0; i < node->as.interpString.count; i++)
      walk(coverage, node->as.interpString.parts[i].expr);
    break;
  case NODE_CAST:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.cast.expr);
    break;
  case NODE_MATCH:
    requireEntry(coverage, node, false);
    walk(coverage, node->as.match_.value);
    for (int i = 0; i < node->as.match_.armCount; i++) {
      walk(coverage, node->as.match_.arms[i].pattern);
      walk(coverage, node->as.match_.arms[i].body);
    }
    break;
  case NODE_PATTERN_DECL:
    walk(coverage, node->as.patternDecl.pattern);
    walk(coverage, node->as.patternDecl.initializer);
    break;
  case NODE_PATTERN_NAME:
  case NODE_PATTERN_WILDCARD:
  case NODE_PATTERN_LITERAL:
    requireEntry(coverage, node, true);
    break;
  case NODE_PATTERN_VARIANT:
    requireEntry(coverage, node, true);
    walkAll(coverage, node->as.patternVariant.items,
            node->as.patternVariant.itemCount);
    break;
  case NODE_PATTERN_STRUCT:
    requireEntry(coverage, node, true);
    for (int i = 0; i < node->as.patternStruct.fieldCount; i++)
      walk(coverage, node->as.patternStruct.fields[i].pattern);
    break;
  case NODE_PATTERN_TUPLE:
    requireEntry(coverage, node, true);
    walkAll(coverage, node->as.patternTuple.items, node->as.patternTuple.count);
    break;
  case NODE_PATTERN_ARRAY:
    requireEntry(coverage, node, true);
    walkAll(coverage, node->as.patternArray.items, node->as.patternArray.count);
    break;
  default:
    break;
  }
}

static void ignoreError(const SourceError *error, void *data) {
  (void)error;
  (void)data;
}

// How many expressions and patterns of the stdlib, or of `source`, lack an
// entry, plus the accepted members that are not in their type's list. A source
// that doesn't parse is checked like one that does
static int missingIn(const char *source, bool parses) {
  TypeInfo info;
  typeInfoInit(&info);
  typchkSessionBegin();

  int count = 0;
  bool hadError = false;
  Span end = {0};
  AstNode **stdlib = parseStdlib(KIRBY_STDLIB, 0, &count, &hadError, &end);
  stdlib = astOpenBlocks(stdlib, &count);
  assert(!hadError);
  assert(typchkCheckStdlibWithInfo(stdlib, count, &info));

  Coverage coverage = {.info = &info, .fileId = 0};
  walkAll(&coverage, stdlib, count);

  AstNode **program = parse(source, 1, &count, &hadError, &end);
  assert(hadError != parses);
  sourceErrorSetSink(ignoreError, NULL);
  bool checked = typchkCheckProgramWithInfo(program, count, &info);
  sourceErrorSetSink(NULL, NULL);
  assert(checked || !parses);

  coverage.fileId = 1;
  walkAll(&coverage, program, count);

  free(stdlib);
  free(program);
  astFreeAll();
  typchkSessionEnd();
  typeInfoFree(&info);
  return coverage.missing;
}

static const char *SHOP =
    "trait Priced { fun price(self): i64; }\n"
    "struct Tea { pub var grams: i64; }\n"
    "impl Priced for Tea { fun price(self): i64 = self.grams * 2; }\n"
    "enum Order { Empty, Cups(i64, string) }\n"
    "fun total[Item](items: [Item], extras: (Item, i64)): i64 {\n"
    "  extras.1 + items.len()\n"
    "}\n"
    "fun main(): unit {\n"
    "  let tea = Tea { grams: 50 };\n"
    "  let cost = Priced.price(tea);\n"
    "  let owed = -128;\n"
    "  let nothing = total([], (\"mint\", 2));\n"
    "  let order = Order::Cups(2, \"Ana\");\n"
    "  match (order) {\n"
    "    Order::Cups(count, name) => { let line = $\"{name}: {count}\"; }\n"
    "    Order::Empty => {}\n"
    "  }\n"
    "  if (cost > 10 && !(owed > 0)) { tea.grams = 40; } else { {} }\n"
    "  let prices = [cost, owed];\n"
    "  prices[0] = prices[1] as i64;\n"
    "  let (first, _) = (prices[0], true);\n"
    "  for (let i = 0; i < 2; i = i + 1) { if (i == 1) break; }\n"
    "  let double = fun (n: i64): i64 { return n * 2; };\n"
    "  double(first);\n"
    "}\n";

static void testEveryExpressionPatternAndMemberIsFound(void) {
  assert(missingIn(SHOP, true) == 0);
}

static void testEveryExpressionOfABrokenProgramHasAnEntry(void) {
  assert(missingIn("struct Tea { pub var grams: i64; }\n"
                   "fun brew(cups: ): i64 = cups;\n"
                   "fun main(): unit {\n"
                   "  let tea = Tea { grams: 50 };\n"
                   "  let total = tea.grams +\n"
                   "  let owed = brew(tea.grams,);\n"
                   "  let cup = Te { grams: tea.grams };\n"
                   "  tea.size = owed + 1;\n"
                   "  tea.\n"
                   "}\n",
                   false) == 0);
}

static bool covers(Span span, int fileId, int offset) {
  return span.fileId == fileId && span.startOffset <= offset &&
         offset < span.endOffset;
}

// True if the name at `offset` is a declaration, a use of one, or a member of a
// value with an unknown type
static bool isRecordedName(const TypeInfo *info, int fileId, int offset) {
  for (int i = 0; i < info->defCount; i++) {
    if (info->defs[i].hasPlace &&
        covers(info->defs[i].nameSpan, fileId, offset))
      return true;
  }

  for (int i = 0; i < info->useCount; i++) {
    if (covers(info->uses[i].span, fileId, offset))
      return true;
  }

  for (int i = 0; i < info->memberCount; i++) {
    if (covers(info->members[i].span, fileId, offset))
      return true;
  }

  return false;
}

// How many uses in the file `fileId` name a declaration that the scopes do not
// give for that name at that place. Members and variants are not in a scope,
// and `Self` stands for a type with another name
static int usesTheScopesMiss(const TypeInfo *info, int fileId,
                             const char *source) {
  int missing = 0;

  for (int i = 0; i < info->useCount; i++) {
    const InfoUse *use = &info->uses[i];
    const InfoDef *def = &info->defs[use->def];
    int length = use->span.endOffset - use->span.startOffset;

    if (use->span.fileId != fileId || def->kind == DEF_VARIANT ||
        def->kind == DEF_FIELD || def->kind == DEF_METHOD ||
        def->kind == DEF_BUILTIN)
      continue;

    char name[64];
    assert(length < (int)sizeof(name));
    memcpy(name, source + use->span.startOffset, (size_t)length);
    name[length] = '\0';

    if (strcmp(name, "Self") == 0 ||
        visibleDef(info, fileId, use->span.startOffset, name) == use->def)
      continue;

    fprintf(stderr, "the scopes do not give '%s' at %d:%d of file %d\n", name,
            use->span.startLine + 1, use->span.startColumn + 1, fileId);
    missing++;
  }

  return missing;
}

// How many names of `source` are not recorded, or are not found in the scopes.
// `_` names nothing, and `Self` has no declaration in a trait or a built-in
// type's impl
static int unrecordedNames(const char *source) {
  TypeInfo info;
  typeInfoInit(&info);
  typchkSessionBegin();

  int count = 0;
  bool hadError = false;
  Span end = {0};
  AstNode **stdlib = parseStdlib(KIRBY_STDLIB, 0, &count, &hadError, &end);
  stdlib = astOpenBlocks(stdlib, &count);
  assert(!hadError);
  assert(typchkCheckStdlibWithInfo(stdlib, count, &info));

  AstNode **program = parse(source, 1, &count, &hadError, &end);
  assert(!hadError);
  assert(typchkCheckProgramWithInfo(program, count, &info));

  Scanner scanner;
  initScanner(&scanner, source);
  int missing = 0;

  for (Token token = scanToken(&scanner); token.type != TOKEN_EOF;
       token = scanToken(&scanner)) {
    if (token.type != TOKEN_IDENTIFIER || token.start[0] == '@' ||
        (token.length == 1 && token.start[0] == '_') ||
        (token.length == 4 && memcmp(token.start, "Self", 4) == 0) ||
        isRecordedName(&info, 1, (int)(token.start - source)))
      continue;

    fprintf(stderr, "no record of the name '%.*s' on line %d\n", token.length,
            token.start, token.line + 1);
    missing++;
  }

  missing += usesTheScopesMiss(&info, 0, KIRBY_STDLIB);
  missing += usesTheScopesMiss(&info, 1, source);

  free(stdlib);
  free(program);
  astFreeAll();
  finish(&info);
  return missing;
}

static const char *const BOX_OFFICE =
    "trait Priced { fun price_for(self, seats: i64): i64; }\n"
    "impl Priced for i64 { fun price_for(self, seats: i64): i64 = seats; }\n"
    "enum Zone { Floor, Balcony }\n"
    "struct Booking { pub var zone: Zone; }\n"
    "fun keep[Value](value: Value): Value = value;\n"
    "fun main(): unit {\n"
    "  let price_rule: fun (i64) => i64 = keep;\n"
    "  let booking = Booking { zone: Zone::Floor };\n"
    "  let matches = booking.zone.equals(Zone::Balcony);\n"
    "  @println(@typeof(Booking) + @typeof(Zone));\n"
    "  let copy_list = @list_copy;\n"
    "  let copied = copy_list([booking]);\n"
    "  copied[0].zone = Zone::Balcony;\n"
    "  @println(copied[0].zone.label);\n"
    "  @println(price_rule(25.price_for(2)));\n"
    "}\n";

static void testEveryNameIsRecorded(void) {
  assert(unrecordedNames(SHOP) == 0);
  assert(unrecordedNames(BOX_OFFICE) == 0);
}

// Compares the cases that the matches of `source` leave out, each on a line
static void assertCases(const char *source, const char *expected) {
  TypeInfo info;
  int count = 0;
  bool hadError = false;
  Span end = {0};
  StrBuf actual;

  typeInfoInit(&info);
  sb_init(&actual);
  sourceErrorSetSink(ignoreError, NULL);

  AstNode **ast = parse(source, 1, &count, &hadError, &end);

  typchkSessionBegin();
  typchkCheckProgramWithInfo(ast, count, &info);
  sourceErrorSetSink(NULL, NULL);

  for (int i = 0; i < info.matchCount; i++) {
    for (int j = 0; j < info.matches[i].missingCount; j++)
      sb_appendf(&actual, "%s\n", info.matches[i].missing[j]);
  }

  if (strcmp(actual.data, expected) != 0)
    fprintf(stderr, "expected:\n%sactual:\n%s", expected, actual.data);

  assert(strcmp(actual.data, expected) == 0);

  astFreeAll();
  free(ast);
  sb_free(&actual);
  finish(&info);
}

static void testAMatchThatCoversEverythingHasNoEntry(void) {
  assertCases("fun price(is_iced: bool): i64 = match (is_iced) {\n"
              "  true => 4,\n"
              "  false => 3,\n"
              "};\n",
              "");
}

static void testAMatchHasAnEntryForWhatItLeavesOut(void) {
  assertCases("enum Size { Small, Medium, Large }\n"
              "fun price(size: Size): i64 = match (size) { Size::Medium => 4 "
              "};\n",
              "Size::Small\nSize::Large\n");
}

static void testAMatchWithNoArmsHasAnEntryThoughItDoesNotParse(void) {
  assertCases("enum Size { Small, Cup(i64), Custom { ml: i64, name: string } "
              "}\n"
              "fun price(size: Size): i64 = match (size) {};\n",
              "Size::Small\nSize::Cup(_)\nSize::Custom { ml: _, name: _ }\n");
}

static void testAMissingVariantOfAGenericEnumHasNoTypeArguments(void) {
  assertCases("enum Refill[Item] { Full(Item), Empty }\n"
              "fun price(refill: Refill[i64]): i64 = match (refill) {\n"
              "  Refill::Full(ml) => ml,\n"
              "};\n",
              "Refill::Empty\n");
}

static void testAMissingStructOfAnythingIsAWildcard(void) {
  assertCases("struct Cup { pub ml: i64; pub name: string; }\n"
              "fun price(cup: Cup): i64 = match (cup) {\n"
              "  Cup { ml: 0, name } => 0,\n"
              "};\n",
              "_\n");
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
  testEveryExpressionPatternAndMemberIsFound();
  testEveryExpressionOfABrokenProgramHasAnEntry();
  testMembersOfAValueWithAnUnknownTypeAreListed();
  testAMemberOfAValueWithAKnownTypeIsNotListed();
  testTheTopLevelScopeIsAddedOnce();
  testAScopeWithTheSameSpanIsAddedOnce();
  testANameIsInAScopeOnce();
  testScopesAndTheirNamesSurviveGrowth();
  testALocalIsVisibleOnlyAfterItsDeclaration();
  testALocalIsNotVisibleInItsOwnValue();
  testNamesOfAPatternAreNotVisibleInItsValue();
  testAnInnerNameHidesAnOuterOneUntilItsBlockEnds();
  testAParameterIsVisibleInTheBodyOnly();
  testAParameterIsVisibleInAShortBody();
  testALambdaParameterIsVisibleInItsBodyOnly();
  testALocalFunctionIsVisibleInItsOwnBody();
  testAForVariableIsVisibleInTheLoopOnly();
  testANameOfAMatchArmIsVisibleInItsOwnArmOnly();
  testSelfIsVisibleInAMethodBody();
  testATypeParameterOfAFunctionIsVisibleInIt();
  testATypeParameterOfALocalFunctionIsVisibleInIt();
  testATypeParameterOfAStructIsVisibleInIt();
  testATypeParameterOfAnEnumIsVisibleInIt();
  testATypeParameterOfATraitIsVisibleInIt();
  testATypeParameterOfATypeAliasIsVisibleInIt();
  testATypeParameterOfAMethodIsVisibleInIt();
  testATypeParameterOfAnImplIsVisibleInItsMethods();
  testATypeParameterOfATraitImplIsVisibleInItsMethods();
  testATopLevelNameIsVisibleBeforeItsDeclaration();
  testATopLevelNameIsVisibleInAnotherFile();
  testABlockCheckedTwiceHasEachNameOnce();
  testEveryNameIsRecorded();
  testAMatchThatCoversEverythingHasNoEntry();
  testAMatchHasAnEntryForWhatItLeavesOut();
  testAMatchWithNoArmsHasAnEntryThoughItDoesNotParse();
  testAMissingVariantOfAGenericEnumHasNoTypeArguments();
  testAMissingStructOfAnythingIsAWildcard();
  return 0;
}
