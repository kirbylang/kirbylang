#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/check_program.h"
#include "../src/common.h"
#include "../src/compile_source.h"
#include "../src/source_error.h"
#include "../src/stdlib_source.h"
#include "../src/type_info.h"

typedef struct {
  const char *path;
  const char *text;
} FakeFile;

typedef struct {
  const FakeFile *files;
  int count;
} FakeFolder;

static const FakeFile *find(FakeFolder *folder, const char *path) {
  for (int i = 0; i < folder->count; i++) {
    if (strcmp(folder->files[i].path, path) == 0)
      return &folder->files[i];
  }

  return NULL;
}

static char *fakeRead(void *data, const char *path) {
  const FakeFile *file = find(data, path);

  if (file == NULL)
    return NULL;

  char *copy = malloc(strlen(file->text) + 1);
  assert(copy != NULL);
  strcpy(copy, file->text);
  return copy;
}

static bool fakeExists(void *data, const char *path) {
  return find(data, path) != NULL;
}

typedef struct {
  int count;
  char path[64];
  char message[128];
  int line;
} Reported;

static void receive(const SourceError *error, void *data) {
  Reported *reported = data;

  if (reported->count++ == 0) {
    snprintf(reported->path, sizeof reported->path, "%s", error->path);
    snprintf(reported->message, sizeof reported->message, "%s", error->message);
    reported->line = error->startLine;
  }
}

static const char *CLEAN = "fun main(): unit { let total: i64 = 3; }\n";

static bool check(FakeFolder *folder, const char *root, const char *path,
                  bool withLibs, ProjectError *error, Reported *reported) {
  FileSource fileSource = {fakeRead, fakeExists, folder, NULL};
  *reported = (Reported){0};
  sourceErrorSetSink(receive, reported);
  bool ok =
      checkProgram(&fileSource, root, path, SOURCE_ENTRY_FILE, withLibs, error);
  sourceErrorSetSink(NULL, NULL);
  return ok;
}

static void test_a_correct_program_passes(void) {
  FakeFile list[] = {{"main.krb", CLEAN}};
  FakeFolder folder = {.files = list, .count = 1};
  ProjectError error;
  Reported reported;

  assert(check(&folder, NULL, "main.krb", false, &error, &reported));
  assert(reported.count == 0);
}

static void test_an_error_in_the_program_goes_to_the_sink_with_its_place(void) {
  FakeFile list[] = {
      {"shop/main.krb",
       "fun main(): unit {\n  let total: i64 = \"three\";\n}\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  ProjectError error = {0};
  Reported reported;

  assert(!check(&folder, NULL, "shop/main.krb", false, &error, &reported));
  assert(reported.count == 1);
  assert(strcmp(reported.path, "shop/main.krb") == 0);
  assert(reported.line == 1);
  assert(error.exitCode == EXIT_CODE_COMPILER_ERR);
  assert(error.message[0] == '\0');
}

static void test_an_undefined_name_is_an_error(void) {
  FakeFile list[] = {{"main.krb", "fun main(): unit { @println(nope); }\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  ProjectError error = {0};
  Reported reported;

  assert(!check(&folder, NULL, "main.krb", false, &error, &reported));
  assert(strcmp(reported.message, "Undefined variable 'nope'.") == 0);
}

static void test_a_missing_program_file_is_reported(void) {
  FakeFolder folder = {0};
  ProjectError error = {0};
  Reported reported;

  assert(!check(&folder, NULL, "gone.krb", false, &error, &reported));
  assert(error.exitCode == EXIT_CODE_OS_ERR);
  assert(strcmp(error.message, "Could not open file \"gone.krb\".") == 0);
}

static void test_forcing_the_libs_gives_any_file_its_libs(void) {
  FakeFile list[] = {
      {"/work/kirby.project.toml", "libs = [\"src/till.krb\"]\n"},
      {"/work/src/till.krb", "fun total(): i64 { return 3; }\n"},
      {"/work/tools/count.krb", "fun main(): unit { @println(total()); }\n"}};
  FakeFolder folder = {.files = list, .count = 3};
  ProjectError error = {0};
  Reported reported;

  assert(check(&folder, "/work", "/work/tools/count.krb", true, &error,
               &reported));
}

static void test_a_broken_lib_stops_the_check_before_the_program(void) {
  FakeFile list[] = {
      {"/work/kirby.project.toml", "libs = [\"src/till.krb\"]\n"},
      {"/work/src/till.krb", "fun total(: i64 {}\n"},
      {"/work/bin/main.krb", "fun main(): unit { let a: i64 = \"x\"; }\n"}};
  FakeFolder folder = {.files = list, .count = 3};
  ProjectError error = {0};
  Reported reported;

  assert(
      !check(&folder, "/work", "/work/bin/main.krb", true, &error, &reported));
  assert(strcmp(reported.path, "src/till.krb") == 0);
  assert(strcmp(error.message, "Could not load the project's libs.") == 0);
}

static void test_checking_again_gives_the_same_answers(void) {
  FakeFile good[] = {{"main.krb", CLEAN}};
  FakeFile bad[] = {{"main.krb", "fun main(): unit { @println(nope); }\n"}};
  FakeFolder goodFolder = {.files = good, .count = 1};
  FakeFolder badFolder = {.files = bad, .count = 1};
  ProjectError error;
  Reported reported;

  for (int round = 0; round < 5; round++) {
    assert(check(&goodFolder, NULL, "main.krb", false, &error, &reported));
    assert(reported.count == 0);
    assert(!check(&badFolder, NULL, "main.krb", false, &error, &reported));
    assert(reported.count == 1);
  }
}

static const char *TILL_LIB = "fun total(): i64 { return 3; }\n";
static const char *USES_TOTAL = "fun main(): unit { @println(total()); }\n";

// Checks a program the project's libs may or may not reach
static bool checkWithProject(const char *project, const char *programPath) {
  FakeFile list[] = {{"/work/kirby.project.toml", project},
                     {"/work/src/till.krb", TILL_LIB},
                     {programPath, USES_TOTAL}};
  FakeFolder folder = {.files = list, .count = 3};
  ProjectError error = {0};
  Reported reported;

  return check(&folder, "/work", programPath, false, &error, &reported);
}

static void
test_the_main_program_of_a_project_gets_its_libs_without_being_on_disk(void) {
  assert(checkWithProject("libs = [\"src/till.krb\"]\n", "/work/bin/main.krb"));
}

static void
test_an_example_of_a_project_gets_its_libs_without_being_on_disk(void) {
  assert(checkWithProject("libs = [\"src/till.krb\"]\n",
                          "/work/examples/receipt.krb"));
}

static void test_a_main_program_named_in_the_project_file_gets_its_libs(void) {
  assert(
      checkWithProject("bin = \"app/start.krb\"\nlibs = [\"src/till.krb\"]\n",
                       "/work/app/start.krb"));
}

static void
test_an_examples_folder_named_with_a_slash_at_the_end_gets_its_libs(void) {
  assert(checkWithProject("examples = \"demos/\"\nlibs = [\"src/till.krb\"]\n",
                          "/work/demos/receipt.krb"));
}

static void
test_a_file_that_is_not_a_program_of_the_project_does_not_get_its_libs(void) {
  assert(!checkWithProject("libs = [\"src/till.krb\"]\n",
                           "/work/tools/count.krb"));
}

static void
test_a_file_named_like_the_start_of_the_main_programs_name_does_not_get_its_libs(
    void) {
  assert(!checkWithProject(
      "bin = \"bin/main.krb.old\"\nlibs = [\"src/till.krb\"]\n",
      "/work/bin/main.krb"));
}

static void
test_a_file_in_a_folder_inside_the_examples_folder_does_not_get_its_libs(void) {
  assert(!checkWithProject("libs = [\"src/till.krb\"]\n",
                           "/work/examples/old/receipt.krb"));
}

static void test_a_lib_does_not_get_the_libs(void) {
  assert(!checkWithProject("libs = [\"src/till.krb\", \"src/stock.krb\"]\n",
                           "/work/src/stock.krb"));
}

/* What the reader sees of the checked file */
typedef struct {
  int calls;
  int fileId;
  char programName[32];
  char stdlibName[32];
  int defCount;
  int otherFileDefCount;
  int exprCount;
  char firstDefType[32];
} Seen;

static void copyName(char *to, const SourceFileSet *files, int id) {
  const SourceFile *file = fileSetGet(files, id);

  snprintf(to, 32, "%s", file == NULL ? "(none)" : file->name);
}

static void read(const TypeInfo *info, int fileId, const SourceFileSet *files,
                 void *data) {
  Seen *seen = data;

  seen->calls++;
  seen->fileId = fileId;
  copyName(seen->programName, files, fileId);
  copyName(seen->stdlibName, files, 0);

  for (int i = 0; i < info->exprCount; i++) {
    if (info->exprs[i].span.fileId == fileId)
      seen->exprCount++;
  }

  for (int i = 0; i < info->defCount; i++) {
    const InfoDef *def = &info->defs[i];

    if (!def->hasPlace || def->nameSpan.fileId != fileId) {
      seen->otherFileDefCount++;
      continue;
    }

    if (seen->defCount == 0 && def->type != NULL)
      snprintf(seen->firstDefType, sizeof seen->firstDefType, "%s",
               typeToString(def->type));

    seen->defCount++;
  }
}

static bool checkWithInfo(FakeFolder *folder, const char *path,
                          ProjectError *error, TypeInfo *info, Seen *seen) {
  FileSource fileSource = {fakeRead, fakeExists, folder, NULL};
  *seen = (Seen){0};
  sourceErrorSetSink(receive, &(Reported){0});
  bool ok = checkProgramWithInfo(&fileSource, NULL, path, SOURCE_ENTRY_FILE,
                                 false, error, false, info, read, seen);
  sourceErrorSetSink(NULL, NULL);
  return ok;
}

static Seen readCleanProgram(void) {
  FakeFile list[] = {{"main.krb", CLEAN}};
  FakeFolder folder = {.files = list, .count = 1};
  ProjectError error;
  TypeInfo info;
  Seen seen;

  typeInfoInit(&info);
  assert(checkWithInfo(&folder, "main.krb", &error, &info, &seen));
  typeInfoFree(&info);
  return seen;
}

static void test_the_reader_is_called_once_for_a_checked_file(void) {
  Seen seen = readCleanProgram();

  assert(seen.calls == 1);
}

static void test_the_reader_sees_the_declarations_of_the_checked_file(void) {
  Seen seen = readCleanProgram();

  /* `main`, which is recorded first, and `total` */
  assert(seen.defCount == 2);
  assert(strcmp(seen.firstDefType, "fun () => unit") == 0);
}

static void test_the_reader_sees_the_declarations_of_the_stdlib_too(void) {
  Seen seen = readCleanProgram();

  assert(seen.otherFileDefCount > 0);
}

static void test_the_reader_sees_the_expressions_of_the_checked_file(void) {
  Seen seen = readCleanProgram();

  assert(seen.exprCount > 0);
}

static void test_the_reader_is_given_the_id_of_the_checked_file(void) {
  Seen seen = readCleanProgram();

  /* The standard library is the first file, so the program is not file 0 */
  assert(seen.fileId > 0);
}

static void test_the_reader_can_name_the_checked_file(void) {
  Seen seen = readCleanProgram();

  assert(strcmp(seen.programName, "main.krb") == 0);
}

static void test_the_reader_can_name_the_stdlib_file(void) {
  Seen seen = readCleanProgram();

  assert(strcmp(seen.stdlibName, STDLIB_SOURCE_NAME) == 0);
}

static void test_the_reader_is_called_when_the_program_has_an_error(void) {
  FakeFile list[] = {{"main.krb", "fun main(): unit {\n  let price = 1;\n  let "
                                  "label: string = price;\n}\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  ProjectError error;
  TypeInfo info;
  Seen seen;

  typeInfoInit(&info);
  assert(!checkWithInfo(&folder, "main.krb", &error, &info, &seen));
  assert(seen.calls == 1);
  assert(seen.defCount == 3);
  typeInfoFree(&info);
}

static void test_the_reader_is_not_called_for_a_missing_file(void) {
  FakeFolder folder = {.files = NULL, .count = 0};
  ProjectError error = {0};
  TypeInfo info;
  Seen seen;

  typeInfoInit(&info);
  assert(!checkWithInfo(&folder, "main.krb", &error, &info, &seen));
  assert(seen.calls == 0);
  typeInfoFree(&info);
}

/* What a use at one place refers to */
typedef struct {
  bool inStdlib;
  int offset;
  int count;
  DefKind kind;
  int defFileId;
  int defStart;
  char defText[32];
  bool hasParent;
  DefKind parentKind;
  char parentName[16];
  bool hasOwner;
  char owner[16];
} Probe;

static void probe(const TypeInfo *info, int fileId, const SourceFileSet *files,
                  void *data) {
  (void)files;
  Probe *found = data;
  int uses[4];

  found->count = typeInfoFindUsesAt(info, found->inStdlib ? 0 : fileId,
                                    found->offset, uses, 4);

  if (found->count == 0)
    return;

  const InfoDef *def = &info->defs[info->uses[uses[0]].def];

  found->kind = def->kind;
  found->defFileId = def->nameSpan.fileId;
  found->defStart = def->nameSpan.startOffset;
  snprintf(found->defText, sizeof found->defText, "%.*s",
           def->nameSpan.endOffset - def->nameSpan.startOffset,
           KIRBY_STDLIB + def->nameSpan.startOffset);

  if (def->parent.table == INFO_DEF && def->parent.index >= 0) {
    const InfoDef *parent = &info->defs[def->parent.index];

    found->hasParent = true;
    found->parentKind = parent->kind;
    snprintf(found->parentName, sizeof found->parentName, "%.*s",
             parent->name.length, internedNameChars(parent->name));
  }

  if (def->owner != NULL) {
    found->hasOwner = true;
    snprintf(found->owner, sizeof found->owner, "%s", def->owner);
  }
}

/* Checks a program that is only `main`, and probes the use of the first
 * `word` in the statement it holds */
static Probe probeCall(const char *statement, const char *word) {
  char text[256];

  snprintf(text, sizeof text, "fun main(): unit { %s }\n", statement);

  FakeFile list[] = {{"main.krb", text}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectError error;
  TypeInfo info;
  Probe found = {.offset = (int)(strstr(text, word) - text)};

  typeInfoInit(&info);
  sourceErrorSetSink(receive, &(Reported){0});
  assert(checkProgramWithInfo(&fileSource, NULL, "main.krb", SOURCE_ENTRY_FILE,
                              false, &error, false, &info, probe, &found));
  sourceErrorSetSink(NULL, NULL);
  typeInfoFree(&info);
  return found;
}

/* Probes a use inside the standard library. `before` is the text the use
 * follows, and the use starts right after it. */
static Probe probeStdlib(const char *before) {
  FakeFile list[] = {{"main.krb", CLEAN}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectError error;
  TypeInfo info;
  const char *start = strstr(KIRBY_STDLIB, before);

  assert(start != NULL);

  Probe found = {.inStdlib = true,
                 .offset = (int)(start - KIRBY_STDLIB) + (int)strlen(before)};

  typeInfoInit(&info);
  sourceErrorSetSink(receive, &(Reported){0});
  assert(checkProgramWithInfo(&fileSource, NULL, "main.krb", SOURCE_ENTRY_FILE,
                              false, &error, false, &info, probe, &found));
  sourceErrorSetSink(NULL, NULL);
  typeInfoFree(&info);
  return found;
}

static void test_a_string_method_call_refers_to_the_stdlib_method(void) {
  Probe found = probeCall("let size = \"abc\".len();", "len");

  assert(found.count == 1);
  assert(found.kind == DEF_METHOD);
  assert(found.defFileId == 0);
  assert(strcmp(found.defText, "len") == 0);
  assert(found.hasParent && found.parentKind == DEF_BUILTIN);
  assert(strcmp(found.parentName, "string") == 0);
  assert(!found.hasOwner);
}

static void test_a_number_trait_method_call_refers_to_the_stdlib_method(void) {
  Probe found = probeCall("let text = 5.to_string();", "to_string");

  assert(found.count == 1);
  assert(found.kind == DEF_METHOD);
  assert(found.defFileId == 0);
  assert(strcmp(found.defText, "to_string") == 0);
  assert(found.hasParent && found.parentKind == DEF_BUILTIN);
  assert(strcmp(found.parentName, "i64") == 0);
}

static void test_a_static_primitive_call_refers_to_the_stdlib_method(void) {
  Probe found = probeCall("let start = i64.default();", "default");

  assert(found.count == 1);
  assert(found.kind == DEF_METHOD);
  assert(found.defFileId == 0);
  assert(strcmp(found.defText, "default") == 0);
  assert(found.hasParent && strcmp(found.parentName, "i64") == 0);
}

static void test_a_list_method_names_the_type_the_impl_is_written_for(void) {
  Probe found =
      probeCall("let prices: [i64] = [1, 2]; let count = prices.len();", "len");

  assert(found.count == 1);
  assert(found.kind == DEF_METHOD);
  assert(!found.hasParent);
  assert(found.hasOwner && strcmp(found.owner, "[T]") == 0);
}

static void test_an_array_method_names_the_type_the_impl_is_written_for(void) {
  Probe found = probeCall("let prices: [i64; 2] = [1, 2]; "
                          "let latest_first = prices.reverse();",
                          "reverse");

  assert(found.count == 1);
  assert(found.kind == DEF_METHOD);
  assert(found.hasOwner && strcmp(found.owner, "[T; N]") == 0);
}

static void test_a_tuple_method_names_the_type_the_impl_is_written_for(void) {
  Probe found = probeCall("let text = (1, \"rent\").to_string();", "to_string");

  assert(found.count == 1);
  assert(found.kind == DEF_METHOD);
  assert(found.hasOwner && strcmp(found.owner, "(A, B)") == 0);
}

static void test_the_item_of_a_list_impl_is_a_use_of_its_parameter(void) {
  Probe found = probeStdlib("impl[T] [");

  assert(found.count == 1);
  assert(found.kind == DEF_GENERIC_PARAM);
  assert(strcmp(found.defText, "T") == 0);
}

static void test_the_item_of_an_array_impl_is_a_use_of_its_parameter(void) {
  Probe item = probeStdlib("impl[T, const N] [");

  assert(item.count == 1);
  assert(item.kind == DEF_GENERIC_PARAM);
  assert(strcmp(item.defText, "T") == 0);
}

static void test_the_length_of_an_array_impl_is_a_use_of_its_parameter(void) {
  const char *header = "impl[T, const N] [T; N] {";
  Probe length = probeStdlib("impl[T, const N] [T; ");
  const char *declared = strstr(KIRBY_STDLIB, header);

  assert(length.count == 1);
  assert(length.kind == DEF_GENERIC_PARAM);
  assert(strcmp(length.defText, "N") == 0);
  assert(length.defStart ==
         (int)(declared - KIRBY_STDLIB) + (int)strlen("impl[T, const "));
}

static void test_the_length_of_an_array_type_is_a_use_of_its_parameter(void) {
  Probe found = probeStdlib("pub fun copy(self): [T; ");

  assert(found.count == 1);
  assert(found.kind == DEF_GENERIC_PARAM);
  assert(strcmp(found.defText, "N") == 0);
}

static void
test_the_first_item_of_a_tuple_impl_is_a_use_of_its_parameter(void) {
  Probe first = probeStdlib("impl[A: Display, B: Display] Display for (");

  assert(first.count == 1);
  assert(first.kind == DEF_GENERIC_PARAM);
  assert(strcmp(first.defText, "A") == 0);
}

static void
test_the_second_item_of_a_tuple_impl_is_a_use_of_its_parameter(void) {
  Probe second = probeStdlib("impl[A: Display, B: Display] Display for (A, ");

  assert(second.count == 1);
  assert(second.kind == DEF_GENERIC_PARAM);
  assert(strcmp(second.defText, "B") == 0);
}

static const FakeFile SHOP_LIBS[] = {
    {"kirby.project.toml",
     "libs = [[\"till\", \"till.krb\"], \"stock.krb\"]\n"},
    {"till.krb", "fun opening_float(): i64 = 20;\n"},
    {"stock.krb", "fun float_twice(): i64 = till::opening_float() * 2;\n"},
};

static bool checkLib(const FakeFile *list, int count, const char *path,
                     ProjectError *error, Reported *reported) {
  FakeFolder folder = {.files = list, .count = count};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  *reported = (Reported){0};
  sourceErrorSetSink(receive, reported);
  bool ok =
      checkProgram(&fileSource, NULL, path, SOURCE_LIBRARY_FILE, false, error);
  sourceErrorSetSink(NULL, NULL);
  return ok;
}

static void test_a_library_is_checked_with_the_other_libraries(void) {
  ProjectError error = {0};
  Reported reported;

  assert(checkLib(SHOP_LIBS, 3, "stock.krb", &error, &reported));
  assert(reported.count == 0);
}

static void test_a_library_is_compiled_under_its_own_prefix(void) {
  FakeFile list[] = {
      {"kirby.project.toml", "libs = [[\"till\", \"till.krb\"]]\n"},
      {"till.krb", "fun opening_float(): i64 = 20;\n"
                   "fun float_twice(): i64 = till::opening_float() * 2;\n"},
  };
  ProjectError error = {0};
  Reported reported;

  assert(checkLib(list, 2, "till.krb", &error, &reported));
}

static void test_a_library_can_use_a_name_from_a_later_library(void) {
  FakeFile list[] = {
      {"kirby.project.toml", "libs = [\"till.krb\", \"stock.krb\"]\n"},
      {"till.krb", "fun shelf_total(): i64 = shelf_count();\n"},
      {"stock.krb", "fun shelf_count(): i64 = 4;\n"},
  };
  ProjectError error = {0};
  Reported reported;

  assert(checkLib(list, 3, "till.krb", &error, &reported));
}

static void test_a_library_reports_the_errors_of_the_others(void) {
  FakeFile list[] = {
      {"kirby.project.toml", "libs = [\"till.krb\", \"stock.krb\"]\n"},
      {"till.krb", "fun opening_float(): i64 = 20;\n"},
      {"stock.krb", "fun half_written(\n"},
  };
  ProjectError error = {0};
  Reported reported;

  assert(!checkLib(list, 3, "till.krb", &error, &reported));
  assert(reported.count == 1);
  assert(error.message[0] == '\0');
}

static void test_a_file_outside_a_project_uses_a_module_error(void) {
  FakeFile list[] = {
      {"notes.krb", "use shop::cart;\nfun main(): unit {}\n"},
  };
  FakeFolder folder = {.files = list, .count = 1};
  ProjectError error = {0};
  Reported reported;

  assert(!check(&folder, NULL, "notes.krb", false, &error, &reported));
  assert(reported.count == 1);
  assert(strcmp(reported.message,
                "Unknown project 'shop'. There is no kirby.project.toml at or "
                "above the file or the current folder.") == 0);
}

static void test_a_file_outside_the_libraries_is_checked_on_its_own(void) {
  FakeFile list[] = {
      {"kirby.project.toml", "libs = [\"till.krb\"]\n"},
      {"till.krb", "fun opening_float(): i64 = 20;\n"},
      {"notes.krb", "fun float_note(): i64 = opening_float();\n"},
  };
  ProjectError error = {0};
  Reported reported;

  assert(!checkLib(list, 3, "notes.krb", &error, &reported));
  assert(strcmp(reported.message, "Undefined variable 'opening_float'.") == 0);
}

/* The expression around another one. `of` is the text of the inner one. */
typedef struct {
  const char *text;
  const char *of;
  char parent[64];
} Around;

static void probeParent(const TypeInfo *info, int fileId,
                        const SourceFileSet *files, void *data) {
  (void)files;
  Around *around = data;
  int start = (int)(strstr(around->text, around->of) - around->text);
  int end = start + (int)strlen(around->of);

  for (int i = 0; i < info->exprCount; i++) {
    const InfoExpr *expr = &info->exprs[i];

    if (expr->span.fileId != fileId || expr->span.startOffset != start ||
        expr->span.endOffset != end)
      continue;

    assert(expr->parent.table == INFO_EXPR && expr->parent.index >= 0);
    Span parent = info->exprs[expr->parent.index].span;
    snprintf(around->parent, sizeof around->parent, "%.*s",
             parent.endOffset - parent.startOffset,
             around->text + parent.startOffset);
  }
}

static Around parentOf(const char *text, const char *of) {
  FakeFile list[] = {{"main.krb", text}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectError error;
  TypeInfo info;
  Around around = {.text = text, .of = of};

  typeInfoInit(&info);
  assert(checkProgramWithInfo(&fileSource, NULL, "main.krb", SOURCE_ENTRY_FILE,
                              false, &error, false, &info, probeParent,
                              &around));
  typeInfoFree(&info);
  return around;
}

static void test_a_method_call_in_a_branch_has_the_branch_as_its_parent(void) {
  Around around = parentOf("fun main(): unit {\n"
                           "  let name = \"tea\";\n"
                           "  let size = if (true) { name.len() } else { 0 };\n"
                           "}\n",
                           "name.len()");

  assert(strcmp(around.parent, "{ name.len() }") == 0);
}

typedef struct {
  const char *name;
  char parent[64];
} Owner;

static void probeOwner(const TypeInfo *info, int fileId,
                       const SourceFileSet *files, void *data) {
  (void)files;
  Owner *owner = data;

  for (int i = 0; i < info->defCount; i++) {
    const InfoDef *def = &info->defs[i];

    if (def->nameSpan.fileId != fileId || !def->hasPlace ||
        !internedNameEqualsToken(def->name, tokenFromCString(owner->name)))
      continue;

    assert(def->parent.table == INFO_DEF && def->parent.index >= 0);
    InternedName parent = info->defs[def->parent.index].name;
    snprintf(owner->parent, sizeof(owner->parent), "%.*s", parent.length,
             internedNameChars(parent));
  }
}

static Owner ownerOf(const char *text, const char *name) {
  FakeFile list[] = {{"main.krb", text}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectError error;
  TypeInfo info;
  Owner owner = {.name = name};

  typeInfoInit(&info);
  assert(checkProgramWithInfo(&fileSource, NULL, "main.krb", SOURCE_ENTRY_FILE,
                              false, &error, false, &info, probeOwner, &owner));
  typeInfoFree(&info);
  return owner;
}

static void test_the_type_parameter_of_a_function_belongs_to_it(void) {
  Owner owner = ownerOf("fun first[Item](items: [Item]): Item = items[0];\n"
                        "fun main(): unit {}\n",
                        "Item");

  assert(strcmp(owner.parent, "first") == 0);
}

static void test_the_type_parameter_of_a_method_belongs_to_it(void) {
  Owner owner = ownerOf("struct Shelf { size: i64; }\n"
                        "impl Shelf {\n"
                        "  fun keep[Item](self, item: Item): Item = item;\n"
                        "}\n"
                        "fun main(): unit {}\n",
                        "Item");

  assert(strcmp(owner.parent, "keep") == 0);
}

static const char *SHOP_PROGRAM =
    "trait Priced { fun price(self): i64; }\n"
    "struct Tea { pub var grams: i64; }\n"
    "impl Priced for Tea { fun price(self): i64 = self.grams * 2; }\n"
    "struct Id[T] { value: T; }\n"
    "impl Id[T] {\n"
    "  pub fun new(value: T): Self[T] = Self { value: value };\n"
    "  pub fun map[U](self, map: fun (T) => U): Self[U] =\n"
    "    Self.new(map(self.value));\n"
    "}\n"
    "enum Cup[T] { Empty, Full(T), Named { name: string, size: T } }\n"
    "type Total = i64;\n"
    "fun sum[Item](items: [Item], extras: (Item, i64)): Total {\n"
    "  extras.1 + items.len()\n"
    "}\n"
    "fun main(): unit {\n"
    "  let tea = Tea { grams: 50 };\n"
    "  let cost = Priced.price(tea);\n"
    "  let order = Cup::Full(cost);\n"
    "  match ((order, cost > 1)) {\n"
    "    (Cup::Full(n), true) => { @println($\"{n}\"); },\n"
    "    (Cup::Named { name, size }, _) => {},\n"
    "    _ => {}\n"
    "  }\n"
    "  let ids = Id.new(1).map(fun (n: i64): i64 { return n * 2; });\n"
    "  var prices: [i64] = [cost, 2];\n"
    "  prices[0] = prices[1] as i64;\n"
    "  let (first, _) = (prices[0], true);\n"
    "  let Tea { grams } = tea;\n"
    "  for (var i = 0; i < 2; i = i + 1) { if (i == 1) break; }\n"
    "}\n";

static void test_a_program_cut_short_anywhere_can_be_type_checked(void) {
  size_t length = strlen(SHOP_PROGRAM);
  char *text = malloc(length + 1);
  assert(text != NULL);

  for (size_t cut = 0; cut <= length; cut++) {
    memcpy(text, SHOP_PROGRAM, cut);
    text[cut] = '\0';

    FakeFile list[] = {{"main.krb", text}};
    FakeFolder folder = {.files = list, .count = 1};
    FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
    ProjectError error = {0};
    TypeInfo info;
    Seen seen = {0};

    typeInfoInit(&info);
    sourceErrorSetSink(receive, &(Reported){0});
    bool ok = checkProgramWithInfo(&fileSource, NULL, "main.krb",
                                   SOURCE_LIBRARY_FILE, false, &error,
                                   /*checkBroken=*/true, &info, read, &seen);
    sourceErrorSetSink(NULL, NULL);
    typeInfoFree(&info);

    assert(ok || cut < length);
  }

  free(text);
}

int main(void) {
  test_a_correct_program_passes();
  test_a_program_cut_short_anywhere_can_be_type_checked();
  test_an_error_in_the_program_goes_to_the_sink_with_its_place();
  test_an_undefined_name_is_an_error();
  test_a_missing_program_file_is_reported();
  test_forcing_the_libs_gives_any_file_its_libs();
  test_a_broken_lib_stops_the_check_before_the_program();
  test_checking_again_gives_the_same_answers();
  test_the_main_program_of_a_project_gets_its_libs_without_being_on_disk();
  test_an_example_of_a_project_gets_its_libs_without_being_on_disk();
  test_a_main_program_named_in_the_project_file_gets_its_libs();
  test_an_examples_folder_named_with_a_slash_at_the_end_gets_its_libs();
  test_a_file_that_is_not_a_program_of_the_project_does_not_get_its_libs();
  test_a_file_named_like_the_start_of_the_main_programs_name_does_not_get_its_libs();
  test_a_file_in_a_folder_inside_the_examples_folder_does_not_get_its_libs();
  test_a_lib_does_not_get_the_libs();
  test_the_reader_is_called_once_for_a_checked_file();
  test_the_reader_sees_the_declarations_of_the_checked_file();
  test_the_reader_sees_the_declarations_of_the_stdlib_too();
  test_the_reader_sees_the_expressions_of_the_checked_file();
  test_the_reader_is_given_the_id_of_the_checked_file();
  test_the_reader_can_name_the_checked_file();
  test_the_reader_can_name_the_stdlib_file();
  test_the_reader_is_called_when_the_program_has_an_error();
  test_the_reader_is_not_called_for_a_missing_file();
  test_a_string_method_call_refers_to_the_stdlib_method();
  test_a_number_trait_method_call_refers_to_the_stdlib_method();
  test_a_static_primitive_call_refers_to_the_stdlib_method();
  test_a_list_method_names_the_type_the_impl_is_written_for();
  test_an_array_method_names_the_type_the_impl_is_written_for();
  test_a_tuple_method_names_the_type_the_impl_is_written_for();
  test_the_item_of_a_list_impl_is_a_use_of_its_parameter();
  test_the_item_of_an_array_impl_is_a_use_of_its_parameter();
  test_the_length_of_an_array_impl_is_a_use_of_its_parameter();
  test_the_length_of_an_array_type_is_a_use_of_its_parameter();
  test_the_first_item_of_a_tuple_impl_is_a_use_of_its_parameter();
  test_the_second_item_of_a_tuple_impl_is_a_use_of_its_parameter();
  test_a_library_is_checked_with_the_other_libraries();
  test_a_library_is_compiled_under_its_own_prefix();
  test_a_library_can_use_a_name_from_a_later_library();
  test_a_library_reports_the_errors_of_the_others();
  test_a_file_outside_the_libraries_is_checked_on_its_own();
  test_a_file_outside_a_project_uses_a_module_error();

  printf("All check program tests passed\n");
  test_a_method_call_in_a_branch_has_the_branch_as_its_parent();
  test_the_type_parameter_of_a_function_belongs_to_it();
  test_the_type_parameter_of_a_method_belongs_to_it();
  return 0;
}
