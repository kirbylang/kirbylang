// -std=c11 hides the POSIX functions these tests use unless asked for them
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _XOPEN_SOURCE 700
#endif
#undef NDEBUG

#include <assert.h>
#include <ftw.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../src/documents.h"

/* Real files for the tests that fall back to the disk */

static void makeFolder(char *folder) {
  strcpy(folder, "/tmp/kirby_documents_XXXXXX");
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

static void writeFile(const char *path, const char *text) {
  FILE *file = fopen(path, "wb");
  assert(file != NULL);
  fputs(text, file);
  fclose(file);
}

// True if reading `path` gives exactly `expected`
static bool readIs(const FileSource *source, const char *path,
                   const char *expected) {
  char *text = fileSourceRead(source, path);
  bool same = text != NULL && strcmp(text, expected) == 0;

  free(text);
  return same;
}

/* The store */

static void test_an_opened_document_is_found_by_its_uri(void) {
  Documents documents;
  documentsInit(&documents);

  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1,
                "fun main(): unit {}\n");

  const Document *found =
      documentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(found != NULL);
  assert(strcmp(found->text, "fun main(): unit {}\n") == 0);
  documentsFree(&documents);
}

static void test_an_opened_document_keeps_the_version_it_was_opened_with(void) {
  Documents documents;
  documentsInit(&documents);

  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 7, "");

  const Document *found =
      documentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(found->version == 7);
  documentsFree(&documents);
}

static void test_an_opened_document_is_found_by_its_path(void) {
  Documents documents;
  documentsInit(&documents);

  documentsOpen(&documents, "file:///work/My%20Shop/bin/main.krb", 1,
                "fun main(): unit {}\n");

  const Document *found =
      documentsFindPath(&documents, "/work/My Shop/bin/main.krb");
  assert(found != NULL);
  assert(strcmp(found->uri, "file:///work/My%20Shop/bin/main.krb") == 0);
  documentsFree(&documents);
}

static void test_an_unsaved_document_has_its_uri_for_a_path(void) {
  Documents documents;
  documentsInit(&documents);

  documentsOpen(&documents, "untitled:Untitled-1", 1, "let total = 3;\n");

  const Document *found = documentsFindUri(&documents, "untitled:Untitled-1");
  assert(strcmp(found->path, "untitled:Untitled-1") == 0);
  documentsFree(&documents);
}

static void test_a_document_that_is_not_open_is_not_found(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");

  const Document *found =
      documentsFindUri(&documents, "file:///work/shop/src/till.krb");

  assert(found == NULL);
  documentsFree(&documents);
}

static void test_the_store_keeps_its_own_copy_of_the_text(void) {
  Documents documents;
  documentsInit(&documents);
  char text[] = "let total = 3;\n";

  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, text);
  strcpy(text, "let total = 4;\n");

  const Document *found =
      documentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(strcmp(found->text, "let total = 3;\n") == 0);
  documentsFree(&documents);
}

static void test_changing_a_document_replaces_its_text(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1,
                "let total = 3;\n");

  bool changed = documentsChange(&documents, "file:///work/shop/bin/main.krb",
                                 2, "let total = 4;\n");

  assert(changed);
  const Document *found =
      documentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(strcmp(found->text, "let total = 4;\n") == 0);
  documentsFree(&documents);
}

static void test_changing_a_document_replaces_its_version(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");

  documentsChange(&documents, "file:///work/shop/bin/main.krb", 2, "");

  const Document *found =
      documentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(found->version == 2);
  documentsFree(&documents);
}

static void test_changing_a_document_that_is_not_open_is_refused(void) {
  Documents documents;
  documentsInit(&documents);

  bool changed = documentsChange(&documents, "file:///work/shop/bin/main.krb",
                                 2, "let total = 4;\n");

  assert(!changed);
  documentsFree(&documents);
}

static void test_changing_a_document_that_is_not_open_does_not_open_it(void) {
  Documents documents;
  documentsInit(&documents);

  documentsChange(&documents, "file:///work/shop/bin/main.krb", 2, "");

  assert(documentsFindUri(&documents, "file:///work/shop/bin/main.krb") ==
         NULL);
  documentsFree(&documents);
}

static void test_opening_a_document_again_replaces_it(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1,
                "let total = 3;\n");

  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 5,
                "let total = 9;\n");

  const Document *found =
      documentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(strcmp(found->text, "let total = 9;\n") == 0);
  assert(found->version == 5);
  documentsFree(&documents);
}

static void test_opening_a_document_again_does_not_add_a_second_one(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");

  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 2, "");

  assert(documents.count == 1);
  documentsFree(&documents);
}

static void test_a_closed_document_is_gone(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");

  bool closed = documentsClose(&documents, "file:///work/shop/bin/main.krb");

  assert(closed);
  assert(documentsFindUri(&documents, "file:///work/shop/bin/main.krb") ==
         NULL);
  documentsFree(&documents);
}

static void test_closing_a_document_that_is_not_open_is_refused(void) {
  Documents documents;
  documentsInit(&documents);

  bool closed = documentsClose(&documents, "file:///work/shop/bin/main.krb");

  assert(!closed);
  documentsFree(&documents);
}

static void test_closing_one_document_keeps_the_others(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");
  documentsOpen(&documents, "file:///work/shop/src/till.krb", 1, "");
  documentsOpen(&documents, "file:///work/shop/src/log.krb", 1, "");

  documentsClose(&documents, "file:///work/shop/src/till.krb");

  assert(documentsFindUri(&documents, "file:///work/shop/bin/main.krb") !=
         NULL);
  assert(documentsFindUri(&documents, "file:///work/shop/src/log.krb") != NULL);
  documentsFree(&documents);
}

static void test_many_documents_can_be_open_at_once(void) {
  Documents documents;
  documentsInit(&documents);
  char uri[64];

  for (int i = 0; i < 50; i++) {
    snprintf(uri, sizeof uri, "file:///work/shop/src/lib%d.krb", i);
    documentsOpen(&documents, uri, 1, "");
  }

  assert(documents.count == 50);
  assert(documentsFindUri(&documents, "file:///work/shop/src/lib0.krb") !=
         NULL);
  assert(documentsFindUri(&documents, "file:///work/shop/src/lib49.krb") !=
         NULL);
  documentsFree(&documents);
}

/* The source that answers from the open documents */

static void test_the_editor_source_reads_the_text_of_an_open_document(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/src/till.krb", 1,
                "fun total(): i64 { return 3; }\n");
  FileSource source = documentsFileSource(&documents);

  assert(readIs(&source, "/work/shop/src/till.krb",
                "fun total(): i64 { return 3; }\n"));
  documentsFree(&documents);
}

static void test_an_open_document_wins_over_the_file_on_the_disk(void) {
  char folder[64], path[256], uri[300];
  makeFolder(folder);
  snprintf(path, sizeof path, "%s/till.krb", folder);
  snprintf(uri, sizeof uri, "file://%s/till.krb", folder);
  writeFile(path, "fun total(): i64 { return 3; }\n");
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, uri, 2, "fun total(): i64 { return 4; }\n");
  FileSource source = documentsFileSource(&documents);

  assert(readIs(&source, path, "fun total(): i64 { return 4; }\n"));

  documentsFree(&documents);
  removeFolder(folder);
}

static void test_a_file_that_is_not_open_is_read_from_the_disk(void) {
  char folder[64], path[256];
  makeFolder(folder);
  snprintf(path, sizeof path, "%s/log.krb", folder);
  writeFile(path, "fun note(): i64 { return 4; }\n");
  Documents documents;
  documentsInit(&documents);
  FileSource source = documentsFileSource(&documents);

  assert(readIs(&source, path, "fun note(): i64 { return 4; }\n"));

  documentsFree(&documents);
  removeFolder(folder);
}

static void test_a_file_that_is_not_open_and_not_on_the_disk_is_not_read(void) {
  Documents documents;
  documentsInit(&documents);
  FileSource source = documentsFileSource(&documents);

  char *text = fileSourceRead(&source, "/work/shop/src/gone.krb");

  assert(text == NULL);
  documentsFree(&documents);
}

static void test_a_closed_document_is_read_from_the_disk_again(void) {
  char folder[64], path[256], uri[300];
  makeFolder(folder);
  snprintf(path, sizeof path, "%s/till.krb", folder);
  snprintf(uri, sizeof uri, "file://%s/till.krb", folder);
  writeFile(path, "fun total(): i64 { return 3; }\n");
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, uri, 2, "fun total(): i64 { return 4; }\n");
  FileSource source = documentsFileSource(&documents);

  documentsClose(&documents, uri);

  assert(readIs(&source, path, "fun total(): i64 { return 3; }\n"));

  documentsFree(&documents);
  removeFolder(folder);
}

static void test_the_editor_source_sees_a_change_made_after_it_was_made(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/src/till.krb", 1,
                "fun total(): i64 { return 3; }\n");
  FileSource source = documentsFileSource(&documents);

  documentsChange(&documents, "file:///work/shop/src/till.krb", 2,
                  "fun total(): i64 { return 4; }\n");

  assert(readIs(&source, "/work/shop/src/till.krb",
                "fun total(): i64 { return 4; }\n"));
  documentsFree(&documents);
}

static void test_an_open_document_that_is_not_on_the_disk_exists(void) {
  Documents documents;
  documentsInit(&documents);
  documentsOpen(&documents, "file:///work/shop/src/new.krb", 1, "");
  FileSource source = documentsFileSource(&documents);

  bool exists = fileSourceExists(&source, "/work/shop/src/new.krb");

  assert(exists);
  documentsFree(&documents);
}

static void test_a_file_on_the_disk_that_is_not_open_exists(void) {
  char folder[64], path[256];
  makeFolder(folder);
  snprintf(path, sizeof path, "%s/log.krb", folder);
  writeFile(path, "");
  Documents documents;
  documentsInit(&documents);
  FileSource source = documentsFileSource(&documents);

  bool exists = fileSourceExists(&source, path);

  assert(exists);
  documentsFree(&documents);
  removeFolder(folder);
}

static void
test_a_file_that_is_neither_open_nor_on_the_disk_does_not_exist(void) {
  Documents documents;
  documentsInit(&documents);
  FileSource source = documentsFileSource(&documents);

  bool exists = fileSourceExists(&source, "/work/shop/src/gone.krb");

  assert(!exists);
  documentsFree(&documents);
}

int main(void) {
  test_an_opened_document_is_found_by_its_uri();
  test_an_opened_document_keeps_the_version_it_was_opened_with();
  test_an_opened_document_is_found_by_its_path();
  test_an_unsaved_document_has_its_uri_for_a_path();
  test_a_document_that_is_not_open_is_not_found();
  test_the_store_keeps_its_own_copy_of_the_text();
  test_changing_a_document_replaces_its_text();
  test_changing_a_document_replaces_its_version();
  test_changing_a_document_that_is_not_open_is_refused();
  test_changing_a_document_that_is_not_open_does_not_open_it();
  test_opening_a_document_again_replaces_it();
  test_opening_a_document_again_does_not_add_a_second_one();
  test_a_closed_document_is_gone();
  test_closing_a_document_that_is_not_open_is_refused();
  test_closing_one_document_keeps_the_others();
  test_many_documents_can_be_open_at_once();

  test_the_editor_source_reads_the_text_of_an_open_document();
  test_an_open_document_wins_over_the_file_on_the_disk();
  test_a_file_that_is_not_open_is_read_from_the_disk();
  test_a_file_that_is_not_open_and_not_on_the_disk_is_not_read();
  test_a_closed_document_is_read_from_the_disk_again();
  test_the_editor_source_sees_a_change_made_after_it_was_made();
  test_an_open_document_that_is_not_on_the_disk_exists();
  test_a_file_on_the_disk_that_is_not_open_exists();
  test_a_file_that_is_neither_open_nor_on_the_disk_does_not_exist();

  printf("All document tests passed\n");
  return 0;
}
