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

static void testSameSpanReplacesTheUse(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoAddUse(&info, spanAt(1, 9, 10), 0, INFO_NO_REF);
  int other = typeInfoAddUse(&info, spanAt(1, 11, 12), 0, INFO_NO_REF);
  int again = typeInfoAddUse(&info, spanAt(1, 9, 10), 3, exprRef(2));

  assert(first == 0);
  assert(other == 1);
  assert(again == first);
  assert(info.useCount == 2);
  assert(info.uses[first].def == 3);
  assert(info.uses[first].parent.index == 2);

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
  assert(info.exprs[body].parent.index == -1);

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

int main(void) {
  testInitIsEmpty();
  testAddGivesNextPosition();
  testSameSpanIsTheSameEntry();
  testSpansThatDifferAreDifferentEntries();
  testLookupSurvivesGrowth();
  testSameNameSpanReplacesTheDef();
  testSameSpanReplacesTheUse();
  testDefsAndUsesSurviveGrowth();
  testFreeLeavesItEmpty();
  testCheckWithInfoAcceptsAGoodProgram();
  testCheckWithInfoRejectsABadProgram();
  testCheckWithNoInfoGivesTheSameAnswers();
  testExpressionsAreRecordedWithTheirTypes();
  testRetypedLiteralKeepsItsFinalType();
  testExpressionWithAnErrorHasNoType();
  return 0;
}
