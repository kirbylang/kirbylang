#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/check_program.h"
#include "../src/common.h"
#include "../src/source_error.h"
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
  FileSource fileSource = {fakeRead, fakeExists, folder};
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
  assert(strcmp(error.message, "Could not load \"src/till.krb\".") == 0);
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
  int defCount;
  int otherFileDefCount;
  int exprCount;
  char firstDefType[32];
} Seen;

static void read(const TypeInfo *info, int fileId, void *data) {
  Seen *seen = data;

  seen->calls++;
  seen->fileId = fileId;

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
  FileSource fileSource = {fakeRead, fakeExists, folder};
  *seen = (Seen){0};
  sourceErrorSetSink(receive, &(Reported){0});
  bool ok = checkProgramWithInfo(&fileSource, NULL, path, SOURCE_ENTRY_FILE,
                                 false, error, info, read, seen);
  sourceErrorSetSink(NULL, NULL);
  return ok;
}

static void test_the_reader_sees_the_info_of_the_checked_file(void) {
  FakeFile list[] = {{"main.krb", CLEAN}};
  FakeFolder folder = {.files = list, .count = 1};
  ProjectError error;
  TypeInfo info;
  Seen seen;

  typeInfoInit(&info);
  assert(checkWithInfo(&folder, "main.krb", &error, &info, &seen));
  assert(seen.calls == 1);
  /* `main`, which is recorded first, and `total` */
  assert(seen.defCount == 2);
  assert(seen.otherFileDefCount > 0);
  assert(seen.exprCount > 0);
  assert(strcmp(seen.firstDefType, "fun () => unit") == 0);
  typeInfoFree(&info);
}

static void test_the_reader_sees_the_file_by_the_id_it_was_given(void) {
  FakeFile list[] = {{"main.krb", CLEAN}};
  FakeFolder folder = {.files = list, .count = 1};
  ProjectError error;
  TypeInfo info;
  Seen seen;

  typeInfoInit(&info);
  checkWithInfo(&folder, "main.krb", &error, &info, &seen);

  /* The standard library is the first file, so the program is not file 0 */
  assert(seen.fileId > 0);
  typeInfoFree(&info);
}

static void test_the_reader_is_called_when_the_program_has_an_error(void) {
  FakeFile list[] = {
      {"main.krb",
       "fun main(): unit {\n  let a = 1;\n  let b: string = a;\n}\n"}};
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

int main(void) {
  test_a_correct_program_passes();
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
  test_the_reader_sees_the_info_of_the_checked_file();
  test_the_reader_sees_the_file_by_the_id_it_was_given();
  test_the_reader_is_called_when_the_program_has_an_error();
  test_the_reader_is_not_called_for_a_missing_file();

  printf("All check program tests passed\n");
  return 0;
}
