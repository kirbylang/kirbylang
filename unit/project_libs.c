#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/common.h"
#include "../src/compile_source.h"
#include "../src/compiled_unit.h"
#include "../src/compiler.h"
#include "../src/namespaces.h"
#include "../src/project_libs.h"
#include "../src/source_error.h"
#include "../src/stdlib_source.h"
#include "../src/typecheck.h"

typedef struct {
  const char *path;
  const char *text;
} FakeFile;

typedef struct {
  const FakeFile *files;
  int count;
  char read[8][64];
  int readCount;
} FakeFolder;

static const FakeFile *find(FakeFolder *folder, const char *path) {
  for (int i = 0; i < folder->count; i++) {
    if (strcmp(folder->files[i].path, path) == 0)
      return &folder->files[i];
  }

  return NULL;
}

static char *fakeRead(void *data, const char *path) {
  FakeFolder *folder = data;

  if (folder->readCount < 8) {
    snprintf(folder->read[folder->readCount++], 64, "%s", path);
  }

  const FakeFile *file = find(folder, path);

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
  char first[128];
  char path[64];
} Reported;

static void receive(const SourceError *error, void *data) {
  Reported *reported = data;

  if (reported->count++ == 0) {
    snprintf(reported->first, sizeof reported->first, "%s", error->message);
    snprintf(reported->path, sizeof reported->path, "%s",
             error->path == NULL ? "" : error->path);
  }
}

static void sessionBegin(SourceFileSet *files) {
  fileSetInit(files);
  typchkSessionBegin();
  CompiledUnit *stdlib = compileSource(KIRBY_STDLIB, files, SOURCE_STDLIB,
                                       STDLIB_SOURCE_NAME, NULL, true);
  assert(stdlib != NULL);
  freeCompiledUnit(stdlib);
  free(stdlib);
}

static void sessionEnd(SourceFileSet *files) {
  fileSetFree(files);
  compilerSessionEnd();
  typchkSessionEnd();
}

static void freeUnits(ProjectLibs *libs) {
  for (int i = 0; i < libs->count; i++) {
    freeCompiledUnit(libs->units[i]);
    free(libs->units[i]);
  }
}

static void test_a_folder_without_a_project_has_no_libs(void) {
  FakeFolder folder = {0};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectLibs libs;
  ProjectError error;

  SourceFileSet files;

  sessionBegin(&files);
  assert(projectLibsCompile(&fileSource, &files, NULL, "bin/main.krb", false,
                            &libs, &error));
  assert(libs.count == 0);
  projectLibsFree(&libs);
  sessionEnd(&files);
}

static void test_forcing_libs_needs_a_project_file(void) {
  FakeFolder folder = {0};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectLibs libs;
  ProjectError error = {0};

  SourceFileSet files;

  sessionBegin(&files);
  assert(!projectLibsCompile(&fileSource, &files, "/work/shop", "a.krb", true,
                             &libs, &error));
  assert(error.exitCode == EXIT_CODE_OS_ERR);
  assert(strncmp(error.message, "Could not open \"kirby.project.toml\".", 36) ==
         0);
  sessionEnd(&files);
}

static void test_the_libs_of_a_project_are_compiled_in_order(void) {
  FakeFile list[] = {
      {"/work/shop/kirby.project.toml",
       "libs = [\"src/till.krb\", [\"shop::log\", \"src/log.krb\"]]\n"},
      {"/work/shop/src/till.krb", "fun total(): i64 { return 3; }\n"},
      {"/work/shop/src/log.krb", "fun note(): i64 { return 4; }\n"},
      {"/work/shop/bin/main.krb", "fun main(): unit {}\n"}};
  FakeFolder folder = {.files = list, .count = 4};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectLibs libs;
  ProjectError error;

  SourceFileSet files;

  sessionBegin(&files);
  assert(projectLibsCompile(&fileSource, &files, "/work/shop",
                            "/work/shop/bin/main.krb", true, &libs, &error));
  assert(libs.count == 2);
  assert(strcmp(folder.read[0], "/work/shop/kirby.project.toml") == 0);

  freeUnits(&libs);
  projectLibsFree(&libs);
  sessionEnd(&files);
}

static void test_a_missing_lib_is_reported_and_does_not_exit(void) {
  FakeFile list[] = {{"kirby.project.toml", "libs = [\"src/gone.krb\"]\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectLibs libs;
  ProjectError error = {0};

  SourceFileSet files;

  sessionBegin(&files);
  assert(!projectLibsCompile(&fileSource, &files, NULL, "a.krb", true, &libs,
                             &error));
  assert(error.exitCode == EXIT_CODE_OS_ERR);
  assert(strcmp(error.message,
                "Could not open \"src/gone.krb\", listed in \"libs\".") == 0);
  sessionEnd(&files);
}

static void test_a_lib_with_an_error_sends_it_to_the_sink(void) {
  FakeFile list[] = {{"kirby.project.toml", "libs = [\"src/bad.krb\"]\n"},
                     {"src/bad.krb", "fun total(: i64 {}\n"}};
  FakeFolder folder = {.files = list, .count = 2};
  FileSource fileSource = {fakeRead, fakeExists, &folder, NULL};
  ProjectLibs libs;
  ProjectError error = {0};
  Reported reported = {0};

  SourceFileSet files;

  sessionBegin(&files);
  sourceErrorSetSink(receive, &reported);
  assert(!projectLibsCompile(&fileSource, &files, NULL, "a.krb", true, &libs,
                             &error));
  sourceErrorSetSink(NULL, NULL);

  assert(error.exitCode == EXIT_CODE_COMPILER_ERR);
  assert(strcmp(error.message, "Could not load \"src/bad.krb\".") == 0);
  assert(reported.count > 0);
  assert(strcmp(reported.path, "src/bad.krb") == 0);
  sessionEnd(&files);
}

static void test_a_failed_load_leaves_nothing_behind_for_the_next_one(void) {
  FakeFile broken[] = {{"kirby.project.toml", "libs = [\"src/bad.krb\"]\n"},
                       {"src/bad.krb", "fun total(: i64 {}\n"}};
  FakeFile fine[] = {{"kirby.project.toml", "libs = [\"src/ok.krb\"]\n"},
                     {"src/ok.krb", "fun total(): i64 { return 3; }\n"}};
  FakeFolder first = {.files = broken, .count = 2};
  FakeFolder second = {.files = fine, .count = 2};
  FileSource brokenFiles = {fakeRead, fakeExists, &first, NULL};
  FileSource fineFiles = {fakeRead, fakeExists, &second, NULL};
  ProjectLibs libs;
  ProjectError error;
  Reported reported = {0};

  for (int round = 0; round < 3; round++) {
    SourceFileSet files;
    sessionBegin(&files);
    sourceErrorSetSink(receive, &reported);
    assert(!projectLibsCompile(&brokenFiles, &files, NULL, "a.krb", true, &libs,
                               &error));
    sourceErrorSetSink(NULL, NULL);
    sessionEnd(&files);

    sessionBegin(&files);
    assert(projectLibsCompile(&fineFiles, &files, NULL, "a.krb", true, &libs,
                              &error));
    assert(libs.count == 1);
    freeUnits(&libs);
    projectLibsFree(&libs);
    sessionEnd(&files);
  }
}

int main(void) {
  test_a_folder_without_a_project_has_no_libs();
  test_forcing_libs_needs_a_project_file();
  test_the_libs_of_a_project_are_compiled_in_order();
  test_a_missing_lib_is_reported_and_does_not_exit();
  test_a_lib_with_an_error_sends_it_to_the_sink();
  test_a_failed_load_leaves_nothing_behind_for_the_next_one();

  printf("All project lib tests passed\n");
  return 0;
}
