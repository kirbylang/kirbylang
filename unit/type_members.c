#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/ast.h"
#include "../src/parser.h"
#include "../src/scanner.h"
#include "../src/strbuf.h"
#include "../src/type_info.h"
#include "../src/typecheck.h"
#include "stdlib_source.h"

// Declarations the tests share, in front of the source of each one
static const char *const SHOP =
    "struct Tea { pub name: string; grams: i64; }\n"
    "impl Tea {\n"
    "  pub fun brew(self): i64 = self.grams;\n"
    "  fun weigh(self): i64 = self.grams;\n"
    "  pub fun blend(): Tea = Tea { name: \"House\", grams: 5 };\n"
    "  fun sample(): Tea = Tea { name: \"Sample\", grams: 1 };\n"
    "}\n"
    "trait Priced { fun price(self): i64; }\n"
    "trait Taxed: Priced { fun tax(self): i64; }\n"
    "trait Weighed { fun weight(self): i64; fun empty(): i64; }\n"
    "trait Boxed { fun weight(self): i64; }\n"
    "struct Box[Item] { pub content: Item; }\n"
    "impl Box[Item] { pub fun open(self): Item = self.content; }\n"
    "impl[Item: Priced] Priced for Box[Item] {\n"
    "  fun price(self): i64 = self.content.price();\n"
    "}\n"
    "impl Priced for i64 { fun price(self): i64 = self; }\n"
    "enum Size { Small, Large }\n"
    "struct Parcel { pub label: string; }\n"
    "impl Weighed for Parcel {\n"
    "  fun weight(self): i64 = 1;\n"
    "  fun empty(): i64 = 0;\n"
    "}\n"
    "impl Boxed for Parcel { fun weight(self): i64 = 2; }\n"
    "fun main(): unit {}\n";

typedef struct {
  // The names to write, each with a space around it, or NULL for every name
  const char *only;
  StrBuf text;
} Listing;

static void addMember(InternedName name, const Member *member, void *context) {
  Listing *listing = context;
  char wanted[64];

  assert(member->status == MEMBER_FOUND ||
         member->status == MEMBER_SEVERAL_IMPLS);
  snprintf(wanted, sizeof(wanted), " %.*s ", name.length,
           internedNameChars(name));

  if (listing->only != NULL && strstr(listing->only, wanted) == NULL)
    return;

  sb_appendf(&listing->text, "%s%.*s: %s", listing->text.len == 0 ? "" : "; ",
             name.length, internedNameChars(name), typeToString(member->type));
}

// The type the checker found for the first expression written as `text` in the
// source `program`. A `;` at the end of `text` is not part of the expression
static Type *typeOfText(const TypeInfo *info, const char *program,
                        const char *text) {
  const char *at = strstr(program, text);
  assert(at != NULL);
  int start = (int)(at - program);
  int length = (int)strcspn(text, ";");

  for (int i = 0; i < info->exprCount; i++) {
    Span span = info->exprs[i].span;

    if (span.fileId == 1 && span.startOffset == start &&
        span.endOffset == start + length)
      return info->exprs[i].type;
  }

  assert(!"no expression is written as this text");
  return NULL;
}

typedef enum { INSTANCE, STATIC } ListKind;

// Checks SHOP followed by `source`, then compares the members of a type with
// `expected`. The type is that of the expression `receiver`, or the struct,
// enum or built-in type of that name for static members. `insideImplOf` names
// the struct or enum whose impl the members are used in, or is NULL.
static void assertMembers(const char *source, const char *receiver,
                          ListKind kind, const char *insideImplOf,
                          const char *only, const char *expected) {
  TypeInfo info;
  typeInfoInit(&info);
  typchkSessionBegin();

  int count = 0;
  bool hadError = false;
  Span end = {0};
  AstNode **stdlib = parseStdlib(KIRBY_STDLIB, 0, &count, &hadError, &end);
  stdlib = astOpenBlocks(stdlib, &count);
  assert(typchkCheckStdlibWithInfo(stdlib, count, &info));

  char *program = (char *)malloc(strlen(SHOP) + strlen(source) + 1);
  assert(program != NULL);
  strcpy(program, SHOP);
  strcat(program, source);

  AstNode **ast = parse(program, 1, &count, &hadError, &end);
  assert(!hadError);
  assert(typchkCheckProgramWithInfo(ast, count, &info));

  TypeEnv *env = typchkSessionEnv();
  Type *inside =
      insideImplOf == NULL
          ? NULL
          : typchkTypeEnvLookupDeclared(env, tokenFromCString(insideImplOf));
  Listing listing = {.only = only};
  sb_init(&listing.text);

  if (kind == STATIC) {
    Type *type = typchkTypeEnvLookupDeclared(env, tokenFromCString(receiver));
    typchkForEachStaticMember(env, type != NULL ? type : typeF64(), inside,
                              addMember, &listing);
  } else {
    typchkForEachMember(env, typeOfText(&info, program, receiver), inside,
                        addMember, &listing);
  }

  const char *actual = listing.text.len == 0 ? "" : listing.text.data;

  if (strcmp(actual, expected) != 0)
    fprintf(stderr, "expected: %s\n  actual: %s\n", expected, actual);

  assert(strcmp(actual, expected) == 0);

  sb_free(&listing.text);
  free(program);
  free(ast);
  free(stdlib);
  astFreeAll();
  typeInfoFree(&info);
  typchkSessionEnd();
}

static void testAStructHasItsPublicFieldsAndMethods(void) {
  assertMembers("fun serve(cup: Tea): unit { cup; }", "cup;", INSTANCE, NULL,
                NULL, "name: string; brew: fun () => i64");
}

static void testAStructHasItsPrivateMembersInsideItsImpl(void) {
  assertMembers("fun serve(cup: Tea): unit { cup; }", "cup;", INSTANCE, "Tea",
                NULL,
                "name: string; grams: i64; brew: fun () => i64; "
                "weigh: fun () => i64");
}

static void testAStructKeepsItsPrivateMembersFromAnotherImpl(void) {
  assertMembers("fun serve(cup: Tea): unit { cup; }", "cup;", INSTANCE, "Box",
                NULL, "name: string; brew: fun () => i64");
}

static void testAGenericStructHasItsTypeArguments(void) {
  assertMembers("fun serve(gift: Box[string]): unit { gift; }", "gift;",
                INSTANCE, NULL, NULL,
                "content: string; open: fun () => string");
}

static void testATraitMethodWhoseBoundIsMetIsAMember(void) {
  assertMembers("fun serve(gift: Box[i64]): unit { gift; }", "gift;", INSTANCE,
                NULL, NULL,
                "content: i64; open: fun () => i64; price: fun () => i64");
}

static void testAMethodThatTwoTraitsGiveIsNotAMember(void) {
  assertMembers("fun serve(parcel: Parcel): unit { parcel; }", "parcel;",
                INSTANCE, NULL, NULL, "label: string");
}

// The arguments of a call pick the impl
static void testAMethodOfATraitWithSeveralImplsIsAMember(void) {
  assertMembers("trait Holds[Item] { fun add(self, item: Item): unit; }\n"
                "struct Shelf { pub width: i64; }\n"
                "impl Holds[i64] for Shelf { fun add(self, item: i64): unit {} "
                "}\n"
                "impl Holds[string] for Shelf {\n"
                "  fun add(self, item: string): unit {}\n"
                "}\n"
                "fun serve(shelf: Shelf): unit { shelf; }",
                "shelf;", INSTANCE, NULL, NULL,
                "width: i64; add: fun (i64) => unit");
}

static void testAnEnumHasEquals(void) {
  assertMembers("fun serve(size: Size): unit { size; }", "size;", INSTANCE,
                NULL, NULL, "equals: fun (Size) => bool");
}

static void testATypeParameterHasTheMethodsOfItsBounds(void) {
  assertMembers("fun serve[Item: Priced](item: Item): unit { item; }", "item;",
                INSTANCE, NULL, NULL, "price: fun () => i64");
}

static void testATypeParameterHasTheMethodsOfASupertrait(void) {
  assertMembers("fun serve[Item: Taxed](item: Item): unit { item; }", "item;",
                INSTANCE, NULL, NULL,
                "tax: fun () => i64; price: fun () => i64");
}

static void testATypeParameterHasNoMethodThatTwoBoundsGive(void) {
  assertMembers("fun serve[Item: Weighed + Boxed + Priced](item: Item): unit "
                "{ item; }",
                "item;", INSTANCE, NULL, NULL, "price: fun () => i64");
}

static void testATypeParameterWithNoBoundHasNoMembers(void) {
  assertMembers("fun serve[Item](item: Item): unit { item; }", "item;",
                INSTANCE, NULL, NULL, "");
}

static void testAStringHasItsStdlibMethods(void) {
  assertMembers("fun serve(name: string): unit { name; }", "name;", INSTANCE,
                NULL, " len equals ",
                "len: fun () => i64; equals: fun (string) => bool");
}

static void testANumberHasTheMethodsOfAProgramsTrait(void) {
  assertMembers("fun serve(cost: i64): unit { cost; }", "cost;", INSTANCE, NULL,
                " price default ", "price: fun () => i64");
}

static void testAListHasItsItemType(void) {
  assertMembers("fun serve(cups: [string]): unit { cups; }", "cups;", INSTANCE,
                NULL, " push ", "push: fun (string) => unit");
}

static void testAListHasNoMethodWhoseBoundItsItemsDoNotMeet(void) {
  assertMembers("fun serve(cups: [Tea]): unit { cups; }", "cups;", INSTANCE,
                NULL, " len contains to_string ", "len: fun () => i64");
}

static void testAnArrayHasItsStdlibMethods(void) {
  assertMembers("fun serve(cups: [i64; 2]): unit { cups; }", "cups;", INSTANCE,
                NULL, " len push ", "len: fun () => i64");
}

static void testATupleHasTheMethodsOfItsTraits(void) {
  assertMembers("fun serve(pair: (i64, i64)): unit { pair; }", "pair;",
                INSTANCE, NULL, " equals ", "equals: fun ((i64, i64)) => bool");
}

static void testAStructHasItsPublicStaticMethods(void) {
  assertMembers("", "Tea", STATIC, NULL, NULL, "blend: fun () => Tea");
}

static void testAStructHasItsPrivateStaticMethodsInsideItsImpl(void) {
  assertMembers("", "Tea", STATIC, "Tea", NULL,
                "blend: fun () => Tea; sample: fun () => Tea");
}

static void testAStructHasTheStaticMethodsOfItsTraits(void) {
  assertMembers("", "Parcel", STATIC, NULL, NULL, "empty: fun () => i64");
}

static void testANumberTypeHasTheStaticMethodsOfItsTraits(void) {
  assertMembers("", "f64", STATIC, NULL, NULL, "default: fun () => f64");
}

int main(void) {
  testAStructHasItsPublicFieldsAndMethods();
  testAStructHasItsPrivateMembersInsideItsImpl();
  testAStructKeepsItsPrivateMembersFromAnotherImpl();
  testAGenericStructHasItsTypeArguments();
  testATraitMethodWhoseBoundIsMetIsAMember();
  testAMethodThatTwoTraitsGiveIsNotAMember();
  testAMethodOfATraitWithSeveralImplsIsAMember();
  testAnEnumHasEquals();
  testATypeParameterHasTheMethodsOfItsBounds();
  testATypeParameterHasTheMethodsOfASupertrait();
  testATypeParameterHasNoMethodThatTwoBoundsGive();
  testATypeParameterWithNoBoundHasNoMembers();
  testAStringHasItsStdlibMethods();
  testANumberHasTheMethodsOfAProgramsTrait();
  testAListHasItsItemType();
  testAListHasNoMethodWhoseBoundItsItemsDoNotMeet();
  testAnArrayHasItsStdlibMethods();
  testATupleHasTheMethodsOfItsTraits();
  testAStructHasItsPublicStaticMethods();
  testAStructHasItsPrivateStaticMethodsInsideItsImpl();
  testAStructHasTheStaticMethodsOfItsTraits();
  testANumberTypeHasTheStaticMethodsOfItsTraits();
  return 0;
}
