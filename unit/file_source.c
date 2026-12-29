// -std=c11 hides the POSIX functions these tests use unless asked for them
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _XOPEN_SOURCE 700
#endif
#undef NDEBUG

#include <assert.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/file_source.h"

/* Real files for the disk source: one new folder per test */

static void makeFolder(char *folder) {
  strcpy(folder, "/tmp/kirby_file_source_XXXXXX");
  assert(mkdtemp(folder) != NULL);
}

static int removeEntry(const char *path, const struct stat *info, int type,
                       struct FTW *position) {
  (void)info;
  (void)type;
  (void)position;
  return remove(path);
}

static void removeFolder(const char *folder) {
  assert(nftw(folder, removeEntry, 8, FTW_DEPTH | FTW_PHYS) == 0);
}

static void pathIn(char *path, const char *folder, const char *name) {
  snprintf(path, 256, "%s/%s", folder, name);
}

static void writeFile(const char *path, const char *text) {
  FILE *file = fopen(path, "wb");
  assert(file != NULL);
  fputs(text, file);
  fclose(file);
}

static void writeLines(const char *path, const char *line, int count) {
  FILE *file = fopen(path, "wb");
  assert(file != NULL);

  for (int i = 0; i < count; i++)
    fputs(line, file);

  fclose(file);
}

// True if reading `path` from the disk gives exactly `expected`
static bool diskTextIs(const char *path, const char *expected) {
  char *text = fileSourceRead(&diskFileSource, path);
  bool same = text != NULL && strcmp(text, expected) == 0;

  free(text);
  return same;
}

/* A source that answers from one open document */

typedef struct {
  const char *path;
  const char *text;
  const char *askedPath;
} OpenDocument;

static char *readOpenDocument(void *data, const char *path) {
  OpenDocument *document = data;
  document->askedPath = path;

  if (strcmp(path, document->path) != 0)
    return NULL;

  char *copy = malloc(strlen(document->text) + 1);
  assert(copy != NULL);
  strcpy(copy, document->text);
  return copy;
}

static bool openDocumentExists(void *data, const char *path) {
  OpenDocument *document = data;
  document->askedPath = path;
  return strcmp(path, document->path) == 0;
}

/* A source that only reports the data it was given */

static void *dataSeen;

static char *readReportingData(void *data, const char *path) {
  (void)path;
  dataSeen = data;
  return NULL;
}

static bool existsReportingData(void *data, const char *path) {
  (void)path;
  dataSeen = data;
  return false;
}

/* Disk: reading */

static void test_reading_a_regular_file_returns_its_whole_text(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "kirby.project.toml");
  writeFile(path, "bin = \"bin/shop.krb\"\nexamples = \"demos\"\n");

  assert(diskTextIs(path, "bin = \"bin/shop.krb\"\nexamples = \"demos\"\n"));

  removeFolder(folder);
}

static void test_reading_an_empty_file_returns_empty_text(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "placeholder.krb");
  writeFile(path, "");

  assert(diskTextIs(path, ""));

  removeFolder(folder);
}

static void test_reading_returns_the_bytes_exactly_as_stored(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "cafe.krb");
  writeFile(path, "// Caf\xc3\xa9 till\r\nfun main(): unit {}\r\n");

  assert(diskTextIs(path, "// Caf\xc3\xa9 till\r\nfun main(): unit {}\r\n"));

  removeFolder(folder);
}

static void test_reading_a_large_file_returns_all_of_it(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "orders.krb");
  // 100,000 lines of 20 bytes each
  writeLines(path, "let total: i64 = 1;\n", 100000);

  char *text = fileSourceRead(&diskFileSource, path);

  assert(text != NULL);
  assert(strlen(text) == 2000000);
  free(text);
  removeFolder(folder);
}

static void test_reading_through_a_symbolic_link_returns_the_target(void) {
  char folder[64], target[256], link[256];
  makeFolder(folder);
  pathIn(target, folder, "orders_2026.krb");
  pathIn(link, folder, "orders_latest.krb");
  writeFile(target, "fun main(): unit {}\n");
  assert(symlink(target, link) == 0);

  assert(diskTextIs(link, "fun main(): unit {}\n"));

  removeFolder(folder);
}

static void
test_reading_a_relative_path_looks_from_the_current_directory(void) {
  char folder[64], path[256], before[1024];
  makeFolder(folder);
  pathIn(path, folder, "kirby.project.toml");
  writeFile(path, "bin = \"bin/shop.krb\"\n");
  assert(getcwd(before, sizeof before) != NULL);
  assert(chdir(folder) == 0);

  assert(diskTextIs("kirby.project.toml", "bin = \"bin/shop.krb\"\n"));

  assert(chdir(before) == 0);
  removeFolder(folder);
}

static void test_reading_a_missing_file_returns_nothing(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "gone.krb");

  char *text = fileSourceRead(&diskFileSource, path);

  assert(text == NULL);
  removeFolder(folder);
}

static void test_reading_a_folder_returns_nothing(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "src");
  assert(mkdir(path, 0755) == 0);

  char *text = fileSourceRead(&diskFileSource, path);

  assert(text == NULL);
  removeFolder(folder);
}

static void test_reading_a_file_without_permission_returns_nothing(void) {
  if (geteuid() == 0) {
    printf("skipped: the root user can read any file\n");
    return;
  }

  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "private.krb");
  writeFile(path, "fun main(): unit {}\n");
  assert(chmod(path, 0) == 0);

  char *text = fileSourceRead(&diskFileSource, path);

  assert(text == NULL);
  removeFolder(folder);
}

/* Disk: exists */

static void test_a_regular_file_exists(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "orders.krb");
  writeFile(path, "fun main(): unit {}\n");

  bool exists = fileSourceExists(&diskFileSource, path);

  assert(exists);
  removeFolder(folder);
}

static void test_a_folder_exists(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "src");
  assert(mkdir(path, 0755) == 0);

  bool exists = fileSourceExists(&diskFileSource, path);

  assert(exists);
  removeFolder(folder);
}

static void test_a_file_that_cannot_be_read_still_exists(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "private.krb");
  writeFile(path, "fun main(): unit {}\n");
  assert(chmod(path, 0) == 0);

  bool exists = fileSourceExists(&diskFileSource, path);

  assert(exists);
  removeFolder(folder);
}

static void test_a_missing_path_does_not_exist(void) {
  char folder[64], path[256];
  makeFolder(folder);
  pathIn(path, folder, "gone.krb");

  bool exists = fileSourceExists(&diskFileSource, path);

  assert(!exists);
  removeFolder(folder);
}

static void
test_exists_looks_from_the_current_directory_for_a_relative_path(void) {
  char folder[64], path[256], before[1024];
  makeFolder(folder);
  pathIn(path, folder, "kirby.project.toml");
  writeFile(path, "bin = \"bin/shop.krb\"\n");
  assert(getcwd(before, sizeof before) != NULL);
  assert(chdir(folder) == 0);

  bool exists = fileSourceExists(&diskFileSource, "kirby.project.toml");

  assert(exists);
  assert(chdir(before) == 0);
  removeFolder(folder);
}

/* Reading through a source of any kind */

static void test_read_returns_the_text_its_function_gives(void) {
  OpenDocument till = {.path = "src/till.krb",
                       .text = "fun total(): i64 { return 3; }\n"};
  FileSource source = {readOpenDocument, openDocumentExists, &till, NULL};

  char *text = fileSourceRead(&source, "src/till.krb");

  assert(text != NULL);
  assert(strcmp(text, "fun total(): i64 { return 3; }\n") == 0);
  free(text);
}

static void test_read_returns_nothing_when_its_function_cannot_read(void) {
  OpenDocument till = {.path = "src/till.krb", .text = "fun total() {}\n"};
  FileSource source = {readOpenDocument, openDocumentExists, &till, NULL};

  char *text = fileSourceRead(&source, "src/orders.krb");

  assert(text == NULL);
}

static void test_read_hands_its_function_the_path_unchanged(void) {
  OpenDocument till = {.path = "src/till.krb", .text = "fun total() {}\n"};
  FileSource source = {readOpenDocument, openDocumentExists, &till, NULL};

  free(fileSourceRead(&source, "src/till.krb"));

  assert(strcmp(till.askedPath, "src/till.krb") == 0);
}

static void test_read_hands_its_function_the_data_of_its_source(void) {
  int shopId = 4;
  FileSource source = {readReportingData, existsReportingData, &shopId, NULL};
  dataSeen = NULL;

  fileSourceRead(&source, "src/till.krb");

  assert(dataSeen == &shopId);
}

static void test_each_source_reads_from_its_own_data(void) {
  OpenDocument shop = {.path = "bin/main.krb",
                       .text = "fun main(): unit { @println(\"shop\"); }\n"};
  OpenDocument bakery = {.path = "bin/main.krb",
                         .text =
                             "fun main(): unit { @println(\"bakery\"); }\n"};
  FileSource shopSource = {readOpenDocument, openDocumentExists, &shop, NULL};
  FileSource bakerySource = {readOpenDocument, openDocumentExists, &bakery,
                             NULL};

  char *shopText = fileSourceRead(&shopSource, "bin/main.krb");
  char *bakeryText = fileSourceRead(&bakerySource, "bin/main.krb");

  assert(strcmp(shopText, "fun main(): unit { @println(\"shop\"); }\n") == 0);
  assert(strcmp(bakeryText, "fun main(): unit { @println(\"bakery\"); }\n") ==
         0);
  free(shopText);
  free(bakeryText);
}

/* Asking whether something exists through a source of any kind */

static void test_exists_is_true_when_its_function_says_so(void) {
  OpenDocument till = {.path = "src/till.krb", .text = "fun total() {}\n"};
  FileSource source = {readOpenDocument, openDocumentExists, &till, NULL};

  bool exists = fileSourceExists(&source, "src/till.krb");

  assert(exists);
}

static void test_exists_is_false_when_its_function_says_so(void) {
  OpenDocument till = {.path = "src/till.krb", .text = "fun total() {}\n"};
  FileSource source = {readOpenDocument, openDocumentExists, &till, NULL};

  bool exists = fileSourceExists(&source, "src/orders.krb");

  assert(!exists);
}

static void test_exists_hands_its_function_the_path_unchanged(void) {
  OpenDocument till = {.path = "src/till.krb", .text = "fun total() {}\n"};
  FileSource source = {readOpenDocument, openDocumentExists, &till, NULL};

  fileSourceExists(&source, "src/till.krb");

  assert(strcmp(till.askedPath, "src/till.krb") == 0);
}

static void test_exists_hands_its_function_the_data_of_its_source(void) {
  int shopId = 4;
  FileSource source = {readReportingData, existsReportingData, &shopId, NULL};
  dataSeen = NULL;

  fileSourceExists(&source, "src/till.krb");

  assert(dataSeen == &shopId);
}

/* Listing a folder */

static bool listHas(char **names, int count, const char *name) {
  for (int i = 0; i < count; i++) {
    if (strcmp(names[i], name) == 0)
      return true;
  }

  return false;
}

static void test_listing_a_folder_gives_the_names_of_the_files_in_it(void) {
  char folder[64], morning[256], evening[256];
  makeFolder(folder);
  pathIn(morning, folder, "morning_shift.krb");
  pathIn(evening, folder, "evening_shift.krb");
  writeFile(morning, "fun main(): unit {}\n");
  writeFile(evening, "fun main(): unit {}\n");
  int count = 0;

  char **names = fileSourceList(&diskFileSource, folder, &count);

  assert(count == 2);
  assert(listHas(names, count, "morning_shift.krb"));
  assert(listHas(names, count, "evening_shift.krb"));
  fileListFree(names, count);
  removeFolder(folder);
}

static void test_listing_a_missing_folder_gives_nothing(void) {
  int count = 7;

  char **names = fileSourceList(&diskFileSource, "no_such_examples", &count);

  assert(count == 0);
  fileListFree(names, count);
}

static void test_listing_a_source_that_cannot_list_gives_nothing(void) {
  OpenDocument till = {.path = "src/till.krb", .text = "fun total() {}\n"};
  FileSource source = {
      .read = readOpenDocument, .exists = openDocumentExists, .data = &till};
  int count = 7;

  char **names = fileSourceList(&source, "src", &count);

  assert(count == 0);
  fileListFree(names, count);
}

/* Tidying a path without looking at the disk */

static bool tidiedIs(const char *path, const char *expected) {
  char *tidied = filePathTidied(path);
  bool same = strcmp(tidied, expected) == 0;

  free(tidied);
  return same;
}

static void test_tidying_drops_dot_folders_and_doubled_slashes(void) {
  assert(tidiedIs("/home/ana/shop/./src//menu.krb",
                  "/home/ana/shop/src/menu.krb"));
  assert(tidiedIs("./examples/rush.krb", "examples/rush.krb"));
}

static void test_tidying_steps_back_out_of_a_folder_for_two_dots(void) {
  assert(tidiedIs("/home/ana/shop/bin/../src/menu.krb",
                  "/home/ana/shop/src/menu.krb"));
}

static void test_tidying_keeps_two_dots_that_lead_above_the_start(void) {
  assert(tidiedIs("../shared/prices.krb", "../shared/prices.krb"));
  assert(tidiedIs("src/../../shared.krb", "../shared.krb"));
  assert(tidiedIs("/../shop.krb", "/shop.krb"));
}

int main(void) {
  test_reading_a_regular_file_returns_its_whole_text();
  test_reading_an_empty_file_returns_empty_text();
  test_reading_returns_the_bytes_exactly_as_stored();
  test_reading_a_large_file_returns_all_of_it();
  test_reading_through_a_symbolic_link_returns_the_target();
  test_reading_a_relative_path_looks_from_the_current_directory();
  test_reading_a_missing_file_returns_nothing();
  test_reading_a_folder_returns_nothing();
  test_reading_a_file_without_permission_returns_nothing();

  test_a_regular_file_exists();
  test_a_folder_exists();
  test_a_file_that_cannot_be_read_still_exists();
  test_a_missing_path_does_not_exist();
  test_exists_looks_from_the_current_directory_for_a_relative_path();

  test_read_returns_the_text_its_function_gives();
  test_read_returns_nothing_when_its_function_cannot_read();
  test_read_hands_its_function_the_path_unchanged();
  test_read_hands_its_function_the_data_of_its_source();
  test_each_source_reads_from_its_own_data();

  test_exists_is_true_when_its_function_says_so();
  test_exists_is_false_when_its_function_says_so();
  test_exists_hands_its_function_the_path_unchanged();
  test_exists_hands_its_function_the_data_of_its_source();

  test_listing_a_folder_gives_the_names_of_the_files_in_it();
  test_listing_a_missing_folder_gives_nothing();
  test_listing_a_source_that_cannot_list_gives_nothing();
  test_tidying_drops_dot_folders_and_doubled_slashes();
  test_tidying_steps_back_out_of_a_folder_for_two_dots();
  test_tidying_keeps_two_dots_that_lead_above_the_start();

  printf("All file source tests passed\n");
  return 0;
}
