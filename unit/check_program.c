#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/check_program.h"
#include "../src/common.h"
#include "../src/source_error.h"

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

static void test_project_libs_are_available_to_the_program(void) {
  FakeFile list[] = {
      {"/work/kirby.project.toml", "libs = [\"src/till.krb\"]\n"},
      {"/work/src/till.krb", "fun total(): i64 { return 3; }\n"},
      {"/work/bin/main.krb", "fun main(): unit { @println(total()); }\n"}};
  FakeFolder folder = {.files = list, .count = 3};
  ProjectError error = {0};
  Reported reported;

  assert(
      check(&folder, "/work", "/work/bin/main.krb", true, &error, &reported));
  assert(
      !check(&folder, "/work", "/work/bin/main.krb", false, &error, &reported));
  assert(strcmp(reported.message, "Undefined variable 'total'.") == 0);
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

int main(void) {
  test_a_correct_program_passes();
  test_an_error_in_the_program_goes_to_the_sink_with_its_place();
  test_an_undefined_name_is_an_error();
  test_a_missing_program_file_is_reported();
  test_project_libs_are_available_to_the_program();
  test_a_broken_lib_stops_the_check_before_the_program();
  test_checking_again_gives_the_same_answers();

  printf("All check program tests passed\n");
  return 0;
}
