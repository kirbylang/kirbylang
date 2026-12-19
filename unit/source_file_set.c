#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "../src/ast.h"
#include "../src/compile_source.h"
#include "../src/parser.h"
#include "../src/source_file_set.h"
#include "../src/stdlib_source.h"
#include "../src/typecheck.h"

static void testAddGivesNextId(void) {
  SourceFileSet set;
  fileSetInit(&set);

  assert(fileSetAdd(&set, "one.krb") == 0);
  assert(fileSetAdd(&set, "two.krb") == 1);
  assert(set.count == 2);
  assert(strcmp(fileSetGet(&set, 0)->name, "one.krb") == 0);
  assert(strcmp(fileSetGet(&set, 1)->name, "two.krb") == 0);

  fileSetFree(&set);
}

static void testUnknownIdHasNoFile(void) {
  SourceFileSet set;
  fileSetInit(&set);

  assert(fileSetGet(&set, 0) == NULL);
  assert(fileSetGet(&set, -1) == NULL);

  fileSetAdd(&set, "one.krb");

  assert(fileSetGet(&set, 1) == NULL);

  fileSetFree(&set);
}

static void testNameIsCopied(void) {
  SourceFileSet set;
  fileSetInit(&set);

  char name[] = "temporary.krb";
  int id = fileSetAdd(&set, name);
  strcpy(name, "changed");

  assert(strcmp(fileSetGet(&set, id)->name, "temporary.krb") == 0);

  fileSetFree(&set);
}

static void testSameNameGetsAnotherId(void) {
  SourceFileSet set;
  fileSetInit(&set);

  assert(fileSetAdd(&set, "<repl>") == 0);
  assert(fileSetAdd(&set, "<repl>") == 1);

  fileSetFree(&set);
}

static void testManyNamesKeepTheirText(void) {
  SourceFileSet set;
  fileSetInit(&set);

  for (int i = 0; i < 100; i++) {
    char name[32];
    snprintf(name, sizeof name, "file%d.krb", i);
    assert(fileSetAdd(&set, name) == i);
  }

  for (int i = 0; i < 100; i++) {
    char name[32];
    snprintf(name, sizeof name, "file%d.krb", i);
    assert(strcmp(fileSetGet(&set, i)->name, name) == 0);
  }

  fileSetFree(&set);
}

static void testParsedSpansCarryTheFileId(void) {
  const char *source = "var a = 1;\nvar b = a + 2;\n";
  int count = 0;
  bool hadError = false;
  Span end = {0};

  AstNode **ast = parse(source, 7, &count, &hadError, &end);

  assert(!hadError);
  assert(count == 2);
  assert(ast[0]->span.fileId == 7);
  assert(ast[1]->span.fileId == 7);

  astFreeAll();
  free(ast);
}

static void testStdlibSpansCarryTheFileId(void) {
  const char *source = "fun twice(x: i64): i64 { x + x }\n";
  int count = 0;
  bool hadError = false;
  Span end = {0};

  AstNode **ast = parseStdlib(source, 3, &count, &hadError, &end);

  assert(!hadError);
  assert(ast[0]->span.fileId == 3);

  astFreeAll();
  free(ast);
}

static void testCompilingGivesEverySourceItsOwnId(void) {
  typchkSessionBegin();

  SourceFileSet files;
  fileSetInit(&files);

  CompiledUnit *stdlib = compileSource(KIRBY_STDLIB, &files, SOURCE_STDLIB,
                                       STDLIB_SOURCE_NAME, NULL, true);
  assert(stdlib != NULL);

  CompiledUnit *program =
      compileSource("fun main(): unit {}\n", &files, SOURCE_ENTRY_FILE,
                    "main.krb", NULL, true);
  assert(program != NULL);

  CompiledUnit *line =
      compileSource("var x = 1;", &files, SOURCE_SNIPPET, "<repl>", NULL, true);
  assert(line != NULL);

  assert(files.count == 3);
  assert(strcmp(fileSetGet(&files, 0)->name, STDLIB_SOURCE_NAME) == 0);
  assert(strcmp(fileSetGet(&files, 1)->name, "main.krb") == 0);
  assert(strcmp(fileSetGet(&files, 2)->name, "<repl>") == 0);

  freeCompiledUnit(stdlib);
  free(stdlib);
  freeCompiledUnit(program);
  free(program);
  freeCompiledUnit(line);
  free(line);

  fileSetFree(&files);
  typchkSessionEnd();
}

static void testAFailedCompileStillGetsAnId(void) {
  typchkSessionBegin();

  SourceFileSet files;
  fileSetInit(&files);

  assert(compileSource("var x: i64 = \"a\";", &files, SOURCE_SNIPPET, "bad",
                       NULL, true) == NULL);
  assert(files.count == 1);
  assert(strcmp(fileSetGet(&files, 0)->name, "bad") == 0);

  fileSetFree(&files);
  typchkSessionEnd();
}

int main(void) {
  testAddGivesNextId();
  testUnknownIdHasNoFile();
  testNameIsCopied();
  testSameNameGetsAnotherId();
  testManyNamesKeepTheirText();
  testParsedSpansCarryTheFileId();
  testStdlibSpansCarryTheFileId();
  testCompilingGivesEverySourceItsOwnId();
  testAFailedCompileStillGetsAnId();

  printf("file set tests passed\n");
  return 0;
}
