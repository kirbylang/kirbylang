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

#include "../src/lsp_stdlib_cache.h"
#include "../src/stdlib_source.h"
#include "../src/version.h"

// A new empty folder, which the caller frees
static char *makeFolder(void) {
  char *folder = malloc(64);

  assert(folder != NULL);
  strcpy(folder, "/tmp/krb-stdlib-cache-XXXXXX");
  assert(mkdtemp(folder) != NULL);
  return folder;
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

static char *join(const char *folder, const char *rest) {
  size_t length = strlen(folder) + strlen(rest) + 1;
  char *joined = malloc(length);

  assert(joined != NULL);
  snprintf(joined, length, "%s%s", folder, rest);
  return joined;
}

static char *readFile(const char *path) {
  FILE *file = fopen(path, "rb");

  assert(file != NULL);

  char *text = malloc(KIRBY_STDLIB_len + 2);

  assert(text != NULL);

  size_t count = fread(text, 1, KIRBY_STDLIB_len + 1, file);

  text[count] = '\0';
  fclose(file);
  return text;
}

static void writeFile(const char *path, const char *text) {
  FILE *file = fopen(path, "wb");

  assert(file != NULL);
  fputs(text, file);
  fclose(file);
}

static void clearVariables(void) {
  unsetenv("KRB_LSP_CACHE_DIR");
  unsetenv("XDG_CACHE_HOME");
  unsetenv("HOME");
}

// The path the cache file has in `folder`
static char *expectedPath(const char *folder) {
  char *rest = malloc(strlen(KIRBY_VERSION) + 32);

  assert(rest != NULL);
  sprintf(rest, "/stdlib-%s.krb", KIRBY_VERSION);

  char *path = join(folder, rest);

  free(rest);
  return path;
}

static void test_the_cache_file_is_in_the_folder_in_the_variable(void) {
  clearVariables();

  char *folder = makeFolder();

  setenv("KRB_LSP_CACHE_DIR", folder, 1);

  char *path = lspStdlibCacheFile();
  char *expected = expectedPath(folder);

  assert(path != NULL);
  assert(strcmp(path, expected) == 0);
  free(expected);
  free(path);
  removeFolder(folder);
  free(folder);
}

static void test_the_cache_file_holds_the_stdlib(void) {
  clearVariables();

  char *folder = makeFolder();

  setenv("KRB_LSP_CACHE_DIR", folder, 1);

  char *path = lspStdlibCacheFile();

  assert(path != NULL);

  char *text = readFile(path);

  assert(strcmp(text, KIRBY_STDLIB) == 0);
  free(text);
  free(path);
  removeFolder(folder);
  free(folder);
}

static void test_the_file_name_holds_the_krb_version(void) {
  clearVariables();

  char *folder = makeFolder();

  setenv("KRB_LSP_CACHE_DIR", folder, 1);

  char *path = lspStdlibCacheFile();

  assert(path != NULL);
  assert(strstr(path, KIRBY_VERSION) != NULL);
  free(path);
  removeFolder(folder);
  free(folder);
}

static void test_a_folder_that_does_not_exist_is_made(void) {
  clearVariables();

  char *folder = makeFolder();
  char *nested = join(folder, "/one/two");

  setenv("KRB_LSP_CACHE_DIR", nested, 1);

  char *path = lspStdlibCacheFile();
  char *expected = expectedPath(nested);

  assert(path != NULL);
  assert(strcmp(path, expected) == 0);
  assert(access(path, R_OK) == 0);
  free(expected);
  free(path);
  free(nested);
  removeFolder(folder);
  free(folder);
}

static void test_a_file_with_other_text_is_written_again(void) {
  clearVariables();

  char *folder = makeFolder();

  setenv("KRB_LSP_CACHE_DIR", folder, 1);

  char *first = lspStdlibCacheFile();

  assert(first != NULL);
  writeFile(first, "fun old(): unit {}\n");

  char *second = lspStdlibCacheFile();

  assert(second != NULL && strcmp(first, second) == 0);

  char *text = readFile(second);

  assert(strcmp(text, KIRBY_STDLIB) == 0);
  free(text);
  free(second);
  free(first);
  removeFolder(folder);
  free(folder);
}

static void test_a_file_with_the_same_text_is_left_alone(void) {
  clearVariables();

  char *folder = makeFolder();

  setenv("KRB_LSP_CACHE_DIR", folder, 1);

  char *first = lspStdlibCacheFile();

  assert(first != NULL);
  assert(chmod(first, 0444) == 0);

  // A write would fail on a read-only file
  char *second = lspStdlibCacheFile();

  assert(second != NULL && strcmp(first, second) == 0);
  free(second);
  free(first);
  removeFolder(folder);
  free(folder);
}

static void test_a_folder_that_cannot_be_made_gives_nothing(void) {
  clearVariables();

  char *folder = makeFolder();
  char *file = join(folder, "/plain");
  char *under = join(folder, "/plain/cache");

  writeFile(file, "not a folder\n");
  setenv("KRB_LSP_CACHE_DIR", under, 1);
  assert(lspStdlibCacheFile() == NULL);
  free(under);
  free(file);
  removeFolder(folder);
  free(folder);
}

static void test_an_empty_variable_is_ignored(void) {
  clearVariables();

  char *folder = makeFolder();

  setenv("KRB_LSP_CACHE_DIR", "", 1);
  setenv("XDG_CACHE_HOME", folder, 1);

  char *path = lspStdlibCacheFile();
  char *kirby = join(folder, "/kirby");
  char *expected = expectedPath(kirby);

  assert(path != NULL && strcmp(path, expected) == 0);
  free(expected);
  free(kirby);
  free(path);
  removeFolder(folder);
  free(folder);
}

static void test_the_xdg_cache_folder_holds_a_kirby_folder(void) {
  clearVariables();

  char *folder = makeFolder();

  setenv("XDG_CACHE_HOME", folder, 1);
  setenv("HOME", "/nowhere", 1);

  char *path = lspStdlibCacheFile();
  char *kirby = join(folder, "/kirby");
  char *expected = expectedPath(kirby);

  assert(path != NULL && strcmp(path, expected) == 0);
  free(expected);
  free(kirby);
  free(path);
  removeFolder(folder);
  free(folder);
}

static void test_the_home_folder_is_used_when_there_is_no_xdg_folder(void) {
  clearVariables();

  char *home = makeFolder();

  setenv("HOME", home, 1);

#ifdef __APPLE__
  char *cache = join(home, "/Library/Caches/kirby");
#else
  char *cache = join(home, "/.cache/kirby");
#endif

  char *path = lspStdlibCacheFile();
  char *expected = expectedPath(cache);

  assert(path != NULL && strcmp(path, expected) == 0);
  free(expected);
  free(cache);
  free(path);
  removeFolder(home);
  free(home);
}

static void test_no_folder_variable_and_no_home_gives_nothing(void) {
  clearVariables();
  assert(lspStdlibCacheFile() == NULL);
}

int main(void) {
  test_the_cache_file_is_in_the_folder_in_the_variable();
  test_the_cache_file_holds_the_stdlib();
  test_the_file_name_holds_the_krb_version();
  test_a_folder_that_does_not_exist_is_made();
  test_a_file_with_other_text_is_written_again();
  test_a_file_with_the_same_text_is_left_alone();
  test_a_folder_that_cannot_be_made_gives_nothing();
  test_an_empty_variable_is_ignored();
  test_the_xdg_cache_folder_holds_a_kirby_folder();
  test_the_home_folder_is_used_when_there_is_no_xdg_folder();
  test_no_folder_variable_and_no_home_gives_nothing();

  printf("All stdlib cache tests passed\n");
  return 0;
}
