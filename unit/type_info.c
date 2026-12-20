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

  // The body of a function is inside the function's declaration
  assert(info.exprs[body].parent.table == INFO_DEF);

  const InfoDef *main_ = &info.defs[info.exprs[body].parent.index];

  assert(main_->kind == DEF_FUNCTION);
  assert(strcmp(typeToString(main_->type), "fun () => unit") == 0);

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

static void testAFunctionIsTheParentOfItsParametersAndBody(void) {
  const char *source = "fun main(): unit { fun inner(p: i64): i64 = p; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef main_ = typeInfoFindAt(&info, 1, offsetOf(source, "main", 0));
  InfoRef inner = typeInfoFindAt(&info, 1, offsetOf(source, "inner", 0));
  InfoRef param = typeInfoFindAt(&info, 1, offsetOf(source, "p: i64", 0));

  assert(main_.table == INFO_DEF && inner.table == INFO_DEF);
  assert(info.defs[main_.index].kind == DEF_FUNCTION);
  assert(info.defs[inner.index].kind == DEF_FUNCTION);

  // A function that is declared inside another is in the other's body
  int mainBody = findExpr(&info, source, "{ fun inner(p: i64): i64 = p; }");
  assert(info.defs[inner.index].parent.table == INFO_EXPR);
  assert(info.defs[inner.index].parent.index == mainBody);
  assert(info.exprs[mainBody].parent.table == INFO_DEF);
  assert(info.exprs[mainBody].parent.index == main_.index);

  assert(info.defs[param.index].parent.table == INFO_DEF);
  assert(info.defs[param.index].parent.index == inner.index);

  int value = findExprAt(&info, offsetOf(source, "= p", 2), 1);
  assert(info.exprs[value].parent.table == INFO_DEF);
  assert(info.exprs[value].parent.index == inner.index);

  finish(&info);
}

// Adds a second use at the span of the use of `a`, which refers to `b`, as a
// shorthand's name does. Gives the positions of the two uses and of `b`.
static void addUseOfAAsB(TypeInfo *info, const char *source, int *first,
                         int *second, int *bDef) {
  int offset = offsetOf(source, "a; }", 0);
  InfoRef use = typeInfoFindAt(info, 1, offset);
  InfoRef b = typeInfoFindAt(info, 1, offsetOf(source, "b = a", 0));

  assert(use.table == INFO_USE && b.table == INFO_DEF);
  *first = use.index;
  *bDef = b.index;
  *second =
      typeInfoAddUse(info, info->uses[use.index].span, b.index, INFO_NO_REF);
}

static void testFindUsesAtGivesEveryUseOfTheName(void) {
  const char *source = "fun main(): unit { let a = 1; let b = a; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  int first, second, bDef;
  int uses[4];

  addUseOfAAsB(&info, source, &first, &second, &bDef);
  assert(first != second);

  int count =
      typeInfoFindUsesAt(&info, 1, offsetOf(source, "a; }", 0), uses, 4);

  assert(count == 2);
  assert(uses[0] == first);
  assert(uses[1] == second);
  assert(info.uses[uses[1]].def == bDef);

  finish(&info);
}

static void testFindUsesAtStopsAtTheRoomItIsGiven(void) {
  const char *source = "fun main(): unit { let a = 1; let b = a; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  int first, second, bDef;
  int uses[1];

  addUseOfAAsB(&info, source, &first, &second, &bDef);

  assert(typeInfoFindUsesAt(&info, 1, offsetOf(source, "a; }", 0), uses, 1) ==
         1);
  assert(uses[0] == first);

  finish(&info);
}

static void testFindUsesAtGivesNothingWhereThereIsNoUse(void) {
  const char *source = "fun main(): unit { let a = 1; let b = a; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  int uses[4];

  // On the declaration of `a`, which is not a use of itself
  assert(typeInfoFindUsesAt(&info, 1, offsetOf(source, "a = 1", 0), uses, 4) ==
         0);
  // On `let`
  assert(typeInfoFindUsesAt(&info, 1, offsetOf(source, "let a", 0), uses, 4) ==
         0);

  finish(&info);
}

static void testAFieldIsInsideItsStruct(void) {
  const char *source = "struct Point { pub var x: i64; }\n"
                       "fun main(): unit { let p = Point { x: 1 }; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef point = typeInfoFindAt(&info, 1, offsetOf(source, "Point {", 0));
  InfoRef field = typeInfoFindAt(&info, 1, offsetOf(source, "x: i64", 0));

  assert(point.table == INFO_DEF && field.table == INFO_DEF);
  assert(info.defs[point.index].kind == DEF_STRUCT);
  assert(info.defs[field.index].kind == DEF_FIELD);
  assert(info.defs[point.index].parent.index == -1);
  assert(info.defs[field.index].parent.table == INFO_DEF);
  assert(info.defs[field.index].parent.index == point.index);

  finish(&info);
}

static void testATraitMethodIsInsideItsTrait(void) {
  const char *source = "trait Priced { fun total(self): i64; }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef trait = typeInfoFindAt(&info, 1, offsetOf(source, "Priced", 0));
  InfoRef method = typeInfoFindAt(&info, 1, offsetOf(source, "total", 0));

  assert(trait.table == INFO_DEF && method.table == INFO_DEF);
  assert(info.defs[trait.index].kind == DEF_TRAIT);
  assert(info.defs[method.index].kind == DEF_METHOD);
  assert(info.defs[trait.index].parent.index == -1);
  assert(info.defs[method.index].parent.table == INFO_DEF);
  assert(info.defs[method.index].parent.index == trait.index);

  finish(&info);
}

static void testAMethodIsInsideItsStructAndItsBodyInsideIt(void) {
  const char *source = "struct Point { pub var x: i64; }\n"
                       "impl Point { pub fun get(self): i64 { return 1; } }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef point = typeInfoFindAt(&info, 1, offsetOf(source, "Point {", 0));
  InfoRef method = typeInfoFindAt(&info, 1, offsetOf(source, "get", 0));
  InfoRef body = typeInfoFindAt(&info, 1, offsetOf(source, "{ return", 0));

  assert(method.table == INFO_DEF);
  assert(info.defs[method.index].kind == DEF_METHOD);
  assert(info.defs[method.index].parent.table == INFO_DEF);
  assert(info.defs[method.index].parent.index == point.index);
  assert(body.table == INFO_EXPR);
  assert(info.exprs[body.index].parent.table == INFO_DEF);
  assert(info.exprs[body.index].parent.index == method.index);

  finish(&info);
}

static void testAVariantIsInsideItsEnumAndItsValueInsideTheVariant(void) {
  const char *source = "enum Shape { Dot, Rect { width: f64 } }\n"
                       "impl Shape { pub fun id(self): i64 { return 1; } }\n"
                       "fun main(): unit {}";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef shape = typeInfoFindAt(&info, 1, offsetOf(source, "Shape {", 0));
  InfoRef rect = typeInfoFindAt(&info, 1, offsetOf(source, "Rect", 0));
  InfoRef width = typeInfoFindAt(&info, 1, offsetOf(source, "width", 0));
  InfoRef method = typeInfoFindAt(&info, 1, offsetOf(source, "id(self)", 0));

  assert(info.defs[shape.index].kind == DEF_ENUM);
  assert(info.defs[shape.index].parent.index == -1);
  assert(info.defs[rect.index].kind == DEF_VARIANT);
  assert(info.defs[rect.index].parent.index == shape.index);
  assert(info.defs[width.index].kind == DEF_FIELD);
  assert(info.defs[width.index].parent.index == rect.index);
  assert(info.defs[method.index].kind == DEF_METHOD);
  assert(info.defs[method.index].parent.index == shape.index);

  finish(&info);
}

static void testAPatternWithTheSameSpanIsAddedOnce(void) {
  TypeInfo info;
  typeInfoInit(&info);

  int first = typeInfoAddPat(&info, spanAt(1, 0, 3), INFO_NO_REF);
  info.pats[first].type = NULL;

  assert(first == 0);
  assert(typeInfoAddPat(&info, spanAt(1, 0, 3), exprRef(0)) == 0);
  assert(typeInfoAddPat(&info, spanAt(1, 4, 5), INFO_NO_REF) == 1);
  assert(info.patCount == 2);
  assert(info.pats[0].parent.index == -1);

  typeInfoFree(&info);
}

static void testAPatternIsTheParentOfItsPartsAndNames(void) {
  const char *source = "fun main(): unit { let (a, (b, c)) = (1, (2, 3)); }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef outer = typeInfoFindAt(&info, 1, offsetOf(source, "(a,", 0));
  InfoRef inner = typeInfoFindAt(&info, 1, offsetOf(source, "(b,", 0));
  InfoRef name = typeInfoFindAt(&info, 1, offsetOf(source, "b,", 0));
  InfoRef a = typeInfoFindAt(&info, 1, offsetOf(source, "a,", 0));

  assert(outer.table == INFO_PAT);
  assert(inner.table == INFO_PAT);
  assert(info.pats[inner.index].parent.table == INFO_PAT);
  assert(info.pats[inner.index].parent.index == outer.index);
  assert(name.table == INFO_DEF);
  assert(info.defs[name.index].parent.table == INFO_PAT);
  assert(info.defs[name.index].parent.index == inner.index);
  assert(info.defs[a.index].parent.index == outer.index);

  finish(&info);
}

static void testFindAtGivesADeclarationForItsName(void) {
  const char *source = "fun main(): unit { let a = 1; let b = a + 2; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef hit = typeInfoFindAt(&info, 1, offsetOf(source, "a = 1", 0));

  assert(hit.table == INFO_DEF);
  assert(info.defs[hit.index].nameSpan.startOffset ==
         offsetOf(source, "a = 1", 0));

  finish(&info);
}

static void testFindAtGivesAUseBeforeItsExpression(void) {
  const char *source = "fun main(): unit { let a = 1; let b = a + 2; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef hit = typeInfoFindAt(&info, 1, offsetOf(source, "a + 2", 0));

  assert(hit.table == INFO_USE);
  assert(info.defs[info.uses[hit.index].def].nameSpan.startOffset ==
         offsetOf(source, "a = 1", 0));

  finish(&info);
}

static void testFindAtGivesTheSmallestExpression(void) {
  const char *source = "fun main(): unit { let a = 1; let b = a + 2; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  InfoRef plus = typeInfoFindAt(&info, 1, offsetOf(source, "+ 2", 0));
  InfoRef two = typeInfoFindAt(&info, 1, offsetOf(source, "2;", 0));
  InfoRef space = typeInfoFindAt(&info, 1, offsetOf(source, " let a", 0));

  assert(plus.table == INFO_EXPR);
  assert(info.exprs[plus.index].span.startOffset ==
         offsetOf(source, "a + 2", 0));
  assert(info.exprs[plus.index].span.endOffset == offsetOf(source, "a + 2", 5));
  assert(two.table == INFO_EXPR);
  assert(info.exprs[two.index].span.endOffset -
             info.exprs[two.index].span.startOffset ==
         1);
  assert(space.table == INFO_EXPR);
  assert(info.exprs[space.index].span.startOffset ==
         offsetOf(source, "{ let a", 0));

  finish(&info);
}

static void testFindAtEndOfASpanIsOutsideIt(void) {
  const char *source = "fun main(): unit { let a = 1; let b = a + 2; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  // The space after the use of `a` is in `a + 2`, not in the use
  InfoRef hit = typeInfoFindAt(&info, 1, offsetOf(source, "a + 2", 1));

  assert(hit.table == INFO_EXPR);

  finish(&info);
}

static void testFindAtGivesNothingOutsideEveryEntry(void) {
  const char *source = "fun main(): unit { let a = 1; let b = a + 2; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(check(source, &info));

  assert(typeInfoFindAt(&info, 1, 0).index == -1);
  assert(typeInfoFindAt(&info, 1, (int)strlen(source)).index == -1);
  assert(typeInfoFindAt(&info, 1, 9999).index == -1);
  // Another file has no entry here
  assert(typeInfoFindAt(&info, 7, offsetOf(source, "a + 2", 0)).index == -1);

  finish(&info);
}

static void testFindAtSkipsEntriesWithoutAType(void) {
  const char *source = "fun main(): unit { let a = 1 + \"x\"; let b = a; }";
  TypeInfo info;
  typeInfoInit(&info);
  assert(!check(source, &info));

  // `a` has no type, so neither it nor its use answers. The use is in `a`,
  // whose expression has no type either, and the block above it does.
  InfoRef declaration = typeInfoFindAt(&info, 1, offsetOf(source, "a = 1", 0));
  InfoRef use = typeInfoFindAt(&info, 1, offsetOf(source, "a; }", 0));

  assert(declaration.table == INFO_EXPR);
  assert(use.table == INFO_EXPR);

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
  testAFunctionIsTheParentOfItsParametersAndBody();
  testFindUsesAtGivesEveryUseOfTheName();
  testFindUsesAtStopsAtTheRoomItIsGiven();
  testFindUsesAtGivesNothingWhereThereIsNoUse();
  testAFieldIsInsideItsStruct();
  testAMethodIsInsideItsStructAndItsBodyInsideIt();
  testAVariantIsInsideItsEnumAndItsValueInsideTheVariant();
  testAPatternWithTheSameSpanIsAddedOnce();
  testAPatternIsTheParentOfItsPartsAndNames();
  testATraitMethodIsInsideItsTrait();
  testFindAtGivesADeclarationForItsName();
  testFindAtGivesAUseBeforeItsExpression();
  testFindAtGivesTheSmallestExpression();
  testFindAtEndOfASpanIsOutsideIt();
  testFindAtGivesNothingOutsideEveryEntry();
  testFindAtSkipsEntriesWithoutAType();
  return 0;
}
