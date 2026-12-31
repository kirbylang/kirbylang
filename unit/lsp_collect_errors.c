#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/common.h"
#include "../src/lsp_collect_errors.h"
#include "../src/stdlib_source.h"
#include "../src/token.h"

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

// What is directly in `folder`: a file, or the next folder on the way to one
static char **fakeList(void *data, const char *folder, int *count) {
  const FakeFolder *files = data;
  size_t length = strlen(folder);
  char **names = NULL;

  *count = 0;

  for (int i = 0; i < files->count; i++) {
    const char *path = files->files[i].path;
    char name[64];

    if (strncmp(path, folder, length) != 0 || path[length] != '/')
      continue;

    snprintf(name, sizeof name, "%s", path + length + 1);
    name[strcspn(name, "/")] = '\0';
    names = fileListAdd(names, count, name);
  }

  return names;
}

// Checks the only file of a one file folder
static void checkOnly(const char *path, const char *text,
                      LspCollectedErrors *errors) {
  FakeFile list[] = {{path, text}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource source = {fakeRead, fakeExists, &folder, fakeList};

  lspCollectErrors(&source, "/work", path, errors);
}

static bool errorIs(const LspCollectedError *error, const char *path,
                    int startLine, int startColumn, int endLine, int endColumn,
                    const char *message) {
  return strcmp(error->path, path) == 0 && error->startLine == startLine &&
         error->startColumn == startColumn && error->endLine == endLine &&
         error->endColumn == endColumn && strcmp(error->message, message) == 0;
}

static void test_a_correct_file_has_no_errors(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/bin/main.krb",
            "fun main(): unit {\n  let total: i64 = 3;\n}\n", &errors);

  assert(errors.count == 0);
  lspCollectedErrorsFree(&errors);
}

static void test_the_standard_library_has_no_errors(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/stdlib/stdlib.krb", KIRBY_STDLIB, &errors);
  assert(errors.count == 0);

  // The copy in the cache folder, which go to definition opens
  checkOnly("/home/ana/.cache/kirby/stdlib-0.5.1.krb", KIRBY_STDLIB, &errors);
  assert(errors.count == 0);

  lspCollectedErrorsFree(&errors);
}

static void test_a_mistake_in_the_standard_library_is_an_error(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/stdlib/stdlib.krb",
            "native fun @clock(): f64;\n"
            "impl i64 { pub fun double(self): string = self * 2; }\n",
            &errors);

  assert(errors.count == 1);
  assert(errors.items[0].startLine == 1);
  assert(strcmp(errors.items[0].message,
                "Expected string, got i64. 'double' returns string.") == 0);
  lspCollectedErrorsFree(&errors);
}

static void test_a_program_can_not_declare_natives(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/src/stdlib.krb", "native fun @clock(): f64;\n", &errors);

  assert(errors.count == 1);
  assert(strcmp(errors.items[0].message,
                "'native' is only allowed in the standard library.") == 0);
  lspCollectedErrorsFree(&errors);
}

static void test_a_type_error_has_its_place_and_message(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/bin/main.krb",
            "fun main(): unit {\n  let total: i64 = \"three\";\n}\n", &errors);

  assert(errors.count == 1);
  assert(errorIs(&errors.items[0], "/work/bin/main.krb", 1, 19, 1, 26,
                 "Expected i64, got string."));
  lspCollectedErrorsFree(&errors);
}

static void test_an_error_over_several_lines_ends_on_the_last_one(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/bin/main.krb",
            "fun main(): unit {\n  let total: i64 = \"three\nfour\";\n}\n",
            &errors);

  assert(errors.count == 1);
  assert(errorIs(&errors.items[0], "/work/bin/main.krb", 1, 19, 2, 5,
                 "Expected i64, got string."));
  lspCollectedErrorsFree(&errors);
}

static void test_an_undefined_name_is_marked_where_it_is_used(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/bin/main.krb",
            "fun main(): unit {\n  let total: i64 = price * 2;\n}\n", &errors);

  assert(errors.count == 1);
  assert(errorIs(&errors.items[0], "/work/bin/main.krb", 1, 19, 1, 24,
                 "Undefined variable 'price'."));
  lspCollectedErrorsFree(&errors);
}

static void test_a_syntax_error_is_collected(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/bin/main.krb",
            "fun main(): unit {\n  let total: i64 = ;\n}\n", &errors);

  assert(errors.count == 1);
  assert(errorIs(&errors.items[0], "/work/bin/main.krb", 1, 19, 1, 20,
                 "Expect expression."));
  lspCollectedErrorsFree(&errors);
}

static void test_every_error_in_a_file_is_collected_in_order(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/bin/main.krb",
            "fun main(): unit {\n"
            "  let total: i64 = \"three\";\n"
            "  let paid: bool = 4;\n"
            "}\n",
            &errors);

  assert(errors.count == 2);
  assert(errors.items[0].startLine == 1);
  assert(errors.items[1].startLine == 2);
  assert(strcmp(errors.items[1].message, "Expected bool, got i64.") == 0);
  lspCollectedErrorsFree(&errors);
}

static void test_a_second_check_does_not_keep_the_first_ones_errors(void) {
  LspCollectedErrors errors = {0};

  checkOnly("/work/bin/main.krb",
            "fun main(): unit {\n  let total: i64 = \"three\";\n}\n", &errors);
  lspCollectedErrorsFree(&errors);
  checkOnly("/work/bin/main.krb",
            "fun main(): unit {\n  let total: i64 = 3;\n}\n", &errors);

  assert(errors.count == 0);
  lspCollectedErrorsFree(&errors);
}

static void test_more_errors_than_the_list_starts_with_are_all_kept(void) {
  LspCollectedErrors errors = {0};
  char text[2048] = "fun main(): unit {\n";

  for (int i = 0; i < 20; i++)
    strcat(text, "  let total: i64 = \"three\";\n");

  strcat(text, "}\n");
  checkOnly("/work/bin/main.krb", text, &errors);

  assert(errors.count == 20);
  assert(errors.items[19].startLine == 20);
  lspCollectedErrorsFree(&errors);
}

static void test_a_missing_file_is_an_error_without_a_place(void) {
  LspCollectedErrors errors = {0};
  FakeFolder folder = {0};
  FileSource source = {fakeRead, fakeExists, &folder, fakeList};

  lspCollectErrors(&source, "/work", "/work/bin/main.krb", &errors);

  assert(errors.count == 1);
  assert(errorIs(&errors.items[0], "/work/bin/main.krb", NO_LINE, NO_COLUMN,
                 NO_LINE, NO_COLUMN,
                 "Could not open file \"/work/bin/main.krb\"."));
  lspCollectedErrorsFree(&errors);
}

static void test_a_broken_project_file_is_an_error_on_the_file_checked(void) {
  LspCollectedErrors errors = {0};
  FakeFile list[] = {{"/work/kirby.project.toml", "libs = [\n"},
                     {"/work/bin/main.krb", "fun main(): unit {}\n"}};
  FakeFolder folder = {.files = list, .count = 2};
  FileSource source = {fakeRead, fakeExists, &folder, fakeList};

  lspCollectErrors(&source, "/work", "/work/bin/main.krb", &errors);

  assert(errors.count == 1);
  assert(strcmp(errors.items[0].path, "/work/bin/main.krb") == 0);
  assert(errors.items[0].startLine == NO_LINE);
  assert(strncmp(errors.items[0].message, "Could not read kirby.project.toml",
                 33) == 0);
  lspCollectedErrorsFree(&errors);
}

static const char *const PROJECT = "name = \"shop\"\n";

// Checks the program of a shop whose module and program are in memory
static void checkShop(const char *till, const char *program,
                      LspCollectedErrors *errors) {
  FakeFile list[] = {{"/work/kirby.project.toml", PROJECT},
                     {"/work/src/till.krb", till},
                     {"/work/bin/main.krb", program}};
  FakeFolder folder = {.files = list, .count = 3};
  FileSource source = {fakeRead, fakeExists, &folder, fakeList};

  lspCollectErrors(&source, "/work", "/work/bin/main.krb", errors);
}

static void
test_the_names_of_the_projects_modules_are_known_to_the_program(void) {
  LspCollectedErrors errors = {0};

  checkShop("pub fun total(): i64 { return 3; }\n",
            "use shop::till::total; fun main(): unit {\n  let sum: bool = "
            "total();\n}\n",
            &errors);

  assert(errors.count == 1);
  assert(errors.items[0].startLine == 1);
  assert(strncmp(errors.items[0].message, "Expected bool", 13) == 0);
  lspCollectedErrorsFree(&errors);
}

static void
test_an_error_in_a_module_is_given_on_the_program_with_the_modules_place(void) {
  LspCollectedErrors errors = {0};

  checkShop("pub fun total(): i64 { return \"three\"; }\n",
            "use shop::till::total; fun main(): unit {\n  let sum: i64 = "
            "total();\n}\n",
            &errors);

  assert(errors.count == 1);
  assert(errorIs(&errors.items[0], "/work/bin/main.krb", NO_LINE, NO_COLUMN,
                 NO_LINE, NO_COLUMN,
                 "src/till.krb:1:31: Expected i64, got string. 'total' returns "
                 "i64."));
  lspCollectedErrorsFree(&errors);
}

static void test_an_error_in_a_modules_syntax_is_given_with_its_place(void) {
  LspCollectedErrors errors = {0};

  checkShop("pub fun total(: i64 { return 3; }\n",
            "use shop::till::total; fun main(): unit {\n  let sum: i64 = "
            "total();\n}\n",
            &errors);

  assert(errors.count == 1);
  assert(strncmp(errors.items[0].message, "src/till.krb:1:", 15) == 0);
  lspCollectedErrorsFree(&errors);
}

int main(void) {
  test_a_correct_file_has_no_errors();
  test_the_standard_library_has_no_errors();
  test_a_mistake_in_the_standard_library_is_an_error();
  test_a_program_can_not_declare_natives();
  test_a_type_error_has_its_place_and_message();
  test_an_error_over_several_lines_ends_on_the_last_one();
  test_an_undefined_name_is_marked_where_it_is_used();
  test_a_syntax_error_is_collected();
  test_every_error_in_a_file_is_collected_in_order();
  test_a_second_check_does_not_keep_the_first_ones_errors();
  test_more_errors_than_the_list_starts_with_are_all_kept();
  test_the_names_of_the_projects_modules_are_known_to_the_program();
  test_an_error_in_a_module_is_given_on_the_program_with_the_modules_place();
  test_an_error_in_a_modules_syntax_is_given_with_its_place();
  test_a_missing_file_is_an_error_without_a_place();
  test_a_broken_project_file_is_an_error_on_the_file_checked();

  puts("All collect errors tests passed");
  return 0;
}
