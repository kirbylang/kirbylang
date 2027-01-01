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

#include "../src/lsp_documents.h"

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
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);

  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1,
                   "fun main(): unit {}\n");

  const LspDocument *found =
      lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(found != NULL);
  assert(strcmp(found->text, "fun main(): unit {}\n") == 0);
  lspDocumentsFree(&documents);
}

static void test_an_opened_document_keeps_the_version_it_was_opened_with(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);

  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 7, "");

  const LspDocument *found =
      lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(found->version == 7);
  lspDocumentsFree(&documents);
}

static void test_an_opened_document_is_found_by_its_path(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);

  lspDocumentsOpen(&documents, "file:///work/My%20Shop/bin/main.krb", 1,
                   "fun main(): unit {}\n");

  const LspDocument *found =
      lspDocumentsFindPath(&documents, "/work/My Shop/bin/main.krb");
  assert(found != NULL);
  assert(strcmp(found->uri, "file:///work/My%20Shop/bin/main.krb") == 0);
  lspDocumentsFree(&documents);
}

static void test_an_unsaved_document_has_its_uri_for_a_path(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);

  lspDocumentsOpen(&documents, "untitled:Untitled-1", 1, "let total = 3;\n");

  const LspDocument *found =
      lspDocumentsFindUri(&documents, "untitled:Untitled-1");
  assert(strcmp(found->path, "untitled:Untitled-1") == 0);
  lspDocumentsFree(&documents);
}

static void test_a_document_that_is_not_open_is_not_found(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");

  const LspDocument *found =
      lspDocumentsFindUri(&documents, "file:///work/shop/src/till.krb");

  assert(found == NULL);
  lspDocumentsFree(&documents);
}

static void test_the_store_keeps_its_own_copy_of_the_text(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  char text[] = "let total = 3;\n";

  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, text);
  strcpy(text, "let total = 4;\n");

  const LspDocument *found =
      lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(strcmp(found->text, "let total = 3;\n") == 0);
  lspDocumentsFree(&documents);
}

static void test_changing_a_document_replaces_its_text(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1,
                   "let total = 3;\n");

  bool changed = lspDocumentsChange(
      &documents, "file:///work/shop/bin/main.krb", 2, "let total = 4;\n");

  assert(changed);
  const LspDocument *found =
      lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(strcmp(found->text, "let total = 4;\n") == 0);
  lspDocumentsFree(&documents);
}

static void test_changing_a_document_replaces_its_version(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");

  lspDocumentsChange(&documents, "file:///work/shop/bin/main.krb", 2, "");

  const LspDocument *found =
      lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(found->version == 2);
  lspDocumentsFree(&documents);
}

static void test_changing_a_document_that_is_not_open_is_refused(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);

  bool changed = lspDocumentsChange(
      &documents, "file:///work/shop/bin/main.krb", 2, "let total = 4;\n");

  assert(!changed);
  lspDocumentsFree(&documents);
}

static void test_changing_a_document_that_is_not_open_does_not_open_it(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);

  lspDocumentsChange(&documents, "file:///work/shop/bin/main.krb", 2, "");

  assert(lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb") ==
         NULL);
  lspDocumentsFree(&documents);
}

static void test_opening_a_document_again_replaces_it(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1,
                   "let total = 3;\n");

  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 5,
                   "let total = 9;\n");

  const LspDocument *found =
      lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb");
  assert(strcmp(found->text, "let total = 9;\n") == 0);
  assert(found->version == 5);
  lspDocumentsFree(&documents);
}

static void test_opening_a_document_again_does_not_add_a_second_one(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");

  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 2, "");

  assert(documents.count == 1);
  lspDocumentsFree(&documents);
}

static void test_a_closed_document_is_gone(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");

  bool closed = lspDocumentsClose(&documents, "file:///work/shop/bin/main.krb");

  assert(closed);
  assert(lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb") ==
         NULL);
  lspDocumentsFree(&documents);
}

static void test_closing_a_document_that_is_not_open_is_refused(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);

  bool closed = lspDocumentsClose(&documents, "file:///work/shop/bin/main.krb");

  assert(!closed);
  lspDocumentsFree(&documents);
}

static void test_closing_one_document_keeps_the_others(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/bin/main.krb", 1, "");
  lspDocumentsOpen(&documents, "file:///work/shop/src/till.krb", 1, "");
  lspDocumentsOpen(&documents, "file:///work/shop/src/log.krb", 1, "");

  lspDocumentsClose(&documents, "file:///work/shop/src/till.krb");

  assert(lspDocumentsFindUri(&documents, "file:///work/shop/bin/main.krb") !=
         NULL);
  assert(lspDocumentsFindUri(&documents, "file:///work/shop/src/log.krb") !=
         NULL);
  lspDocumentsFree(&documents);
}

static void test_many_documents_can_be_open_at_once(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  char uri[64];

  for (int i = 0; i < 50; i++) {
    snprintf(uri, sizeof uri, "file:///work/shop/src/lib%d.krb", i);
    lspDocumentsOpen(&documents, uri, 1, "");
  }

  assert(documents.count == 50);
  assert(lspDocumentsFindUri(&documents, "file:///work/shop/src/lib0.krb") !=
         NULL);
  assert(lspDocumentsFindUri(&documents, "file:///work/shop/src/lib49.krb") !=
         NULL);
  lspDocumentsFree(&documents);
}

/* The source that answers from the open documents */

static void test_the_editor_source_reads_the_text_of_an_open_document(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/src/till.krb", 1,
                   "fun total(): i64 { return 3; }\n");
  FileSource source = lspDocumentsFileSource(&documents);

  assert(readIs(&source, "/work/shop/src/till.krb",
                "fun total(): i64 { return 3; }\n"));
  lspDocumentsFree(&documents);
}

static void test_an_open_document_wins_over_the_file_on_the_disk(void) {
  char folder[64], path[256], uri[300];
  makeFolder(folder);
  snprintf(path, sizeof path, "%s/till.krb", folder);
  snprintf(uri, sizeof uri, "file://%s/till.krb", folder);
  writeFile(path, "fun total(): i64 { return 3; }\n");
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, uri, 2, "fun total(): i64 { return 4; }\n");
  FileSource source = lspDocumentsFileSource(&documents);

  assert(readIs(&source, path, "fun total(): i64 { return 4; }\n"));

  lspDocumentsFree(&documents);
  removeFolder(folder);
}

static void test_a_file_that_is_not_open_is_read_from_the_disk(void) {
  char folder[64], path[256];
  makeFolder(folder);
  snprintf(path, sizeof path, "%s/log.krb", folder);
  writeFile(path, "fun note(): i64 { return 4; }\n");
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  FileSource source = lspDocumentsFileSource(&documents);

  assert(readIs(&source, path, "fun note(): i64 { return 4; }\n"));

  lspDocumentsFree(&documents);
  removeFolder(folder);
}

static void test_a_file_that_is_not_open_and_not_on_the_disk_is_not_read(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  FileSource source = lspDocumentsFileSource(&documents);

  char *text = fileSourceRead(&source, "/work/shop/src/gone.krb");

  assert(text == NULL);
  lspDocumentsFree(&documents);
}

static void test_a_closed_document_is_read_from_the_disk_again(void) {
  char folder[64], path[256], uri[300];
  makeFolder(folder);
  snprintf(path, sizeof path, "%s/till.krb", folder);
  snprintf(uri, sizeof uri, "file://%s/till.krb", folder);
  writeFile(path, "fun total(): i64 { return 3; }\n");
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, uri, 2, "fun total(): i64 { return 4; }\n");
  FileSource source = lspDocumentsFileSource(&documents);

  lspDocumentsClose(&documents, uri);

  assert(readIs(&source, path, "fun total(): i64 { return 3; }\n"));

  lspDocumentsFree(&documents);
  removeFolder(folder);
}

static void test_the_editor_source_sees_a_change_made_after_it_was_made(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/src/till.krb", 1,
                   "fun total(): i64 { return 3; }\n");
  FileSource source = lspDocumentsFileSource(&documents);

  lspDocumentsChange(&documents, "file:///work/shop/src/till.krb", 2,
                     "fun total(): i64 { return 4; }\n");

  assert(readIs(&source, "/work/shop/src/till.krb",
                "fun total(): i64 { return 4; }\n"));
  lspDocumentsFree(&documents);
}

static void test_an_open_document_that_is_not_on_the_disk_exists(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///work/shop/src/new.krb", 1, "");
  FileSource source = lspDocumentsFileSource(&documents);

  bool exists = fileSourceExists(&source, "/work/shop/src/new.krb");

  assert(exists);
  lspDocumentsFree(&documents);
}

static void test_a_file_on_the_disk_that_is_not_open_exists(void) {
  char folder[64], path[256];
  makeFolder(folder);
  snprintf(path, sizeof path, "%s/log.krb", folder);
  writeFile(path, "");
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  FileSource source = lspDocumentsFileSource(&documents);

  bool exists = fileSourceExists(&source, path);

  assert(exists);
  lspDocumentsFree(&documents);
  removeFolder(folder);
}

static void
test_a_file_that_is_neither_open_nor_on_the_disk_does_not_exist(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  FileSource source = lspDocumentsFileSource(&documents);

  bool exists = fileSourceExists(&source, "/work/shop/src/gone.krb");

  assert(!exists);
  lspDocumentsFree(&documents);
}

// Makes <folder>/real/a.krb and <folder>/link, a symbolic link to real
static void makeLinkedFolder(char *folder, char *file) {
  char path[256];

  makeFolder(folder);
  snprintf(path, sizeof path, "%s/real", folder);
  assert(mkdir(path, 0700) == 0);
  snprintf(file, 256, "%s/real/a.krb", folder);
  writeFile(file, "on disk\n");
  snprintf(path, sizeof path, "%s/link", folder);
  assert(symlink("real", path) == 0);
}

static void
test_an_open_document_is_read_when_the_file_is_asked_for_through_a_symbolic_link(
    void) {
  char folder[64];
  char file[256];
  char viaLink[256];

  makeLinkedFolder(folder, file);
  snprintf(viaLink, sizeof viaLink, "%s/link/a.krb", folder);

  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  char uri[300];
  snprintf(uri, sizeof uri, "file://%s", file);
  lspDocumentsOpen(&documents, uri, 1, "in the editor\n");

  FileSource source = lspDocumentsFileSource(&documents);
  assert(readIs(&source, viaLink, "in the editor\n"));
  assert(fileSourceExists(&source, viaLink));

  lspDocumentsFree(&documents);
  removeFolder(folder);
}

static void
test_an_open_document_is_read_when_the_file_is_asked_for_with_dot_dot(void) {
  char folder[64];
  char file[256];
  char dotted[300];

  makeLinkedFolder(folder, file);
  snprintf(dotted, sizeof dotted, "%s/real/../real//a.krb", folder);

  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  char uri[300];
  snprintf(uri, sizeof uri, "file://%s", file);
  lspDocumentsOpen(&documents, uri, 1, "in the editor\n");

  FileSource source = lspDocumentsFileSource(&documents);
  assert(readIs(&source, dotted, "in the editor\n"));

  lspDocumentsFree(&documents);
  removeFolder(folder);
}

static void
test_an_open_document_is_not_read_for_another_file_with_the_same_name(void) {
  char folder[64];
  char file[256];
  char other[256];

  makeLinkedFolder(folder, file);
  snprintf(other, sizeof other, "%s/a.krb", folder);
  writeFile(other, "the other file\n");

  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  char uri[300];
  snprintf(uri, sizeof uri, "file://%s", file);
  lspDocumentsOpen(&documents, uri, 1, "in the editor\n");

  FileSource source = lspDocumentsFileSource(&documents);
  assert(readIs(&source, other, "the other file\n"));

  lspDocumentsFree(&documents);
  removeFolder(folder);
}

static void test_listing_a_folder_includes_documents_not_saved_yet(void) {
  char folder[64], saved[256], savedUri[280], unsavedUri[280], nestedUri[280];
  makeFolder(folder);
  snprintf(saved, sizeof saved, "%s/morning.krb", folder);
  writeFile(saved, "fun main(): unit {}\n");
  snprintf(savedUri, sizeof savedUri, "file://%s", saved);
  snprintf(unsavedUri, sizeof unsavedUri, "file://%s/evening.krb", folder);
  snprintf(nestedUri, sizeof nestedUri, "file://%s/old/noon.krb", folder);
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, savedUri, 1, "");
  lspDocumentsOpen(&documents, unsavedUri, 1, "");
  lspDocumentsOpen(&documents, nestedUri, 1, "");
  FileSource source = lspDocumentsFileSource(&documents);
  int count = 0;

  char **names = fileSourceList(&source, folder, &count);

  // `old` is the folder of noon.krb
  const char *expected[] = {"morning.krb", "evening.krb", "old"};

  assert(count == 3);

  for (int i = 0; i < count; i++) {
    bool found = false;

    for (int j = 0; j < count; j++)
      found = found || strcmp(names[j], expected[i]) == 0;

    assert(found);
  }

  fileListFree(names, count);
  lspDocumentsFree(&documents);
  removeFolder(folder);
}

static void
test_an_unsaved_document_is_read_when_the_path_has_a_dot_folder(void) {
  LspDocuments documents;
  lspDocumentsInit(&documents, &diskFileSource);
  lspDocumentsOpen(&documents, "file:///no/such/shop/src/menu.krb", 1,
                   "fun special(): string = \"chai\";\n");
  FileSource source = lspDocumentsFileSource(&documents);

  assert(readIs(&source, "/no/such/shop/./src/menu.krb",
                "fun special(): string = \"chai\";\n"));
  lspDocumentsFree(&documents);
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
  test_an_open_document_is_read_when_the_file_is_asked_for_through_a_symbolic_link();
  test_an_open_document_is_read_when_the_file_is_asked_for_with_dot_dot();
  test_an_open_document_is_not_read_for_another_file_with_the_same_name();

  test_listing_a_folder_includes_documents_not_saved_yet();
  test_an_unsaved_document_is_read_when_the_path_has_a_dot_folder();

  printf("All document tests passed\n");
  return 0;
}
