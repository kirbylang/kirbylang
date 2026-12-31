#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/common.h"
#include "../src/compile_source.h"
#include "../src/compiled_unit.h"
#include "../src/compiler.h"
#include "../src/file_source.h"
#include "../src/project_modules.h"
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
                                       STDLIB_SOURCE_NAME, true);
  assert(stdlib != NULL);
  freeCompiledUnit(stdlib);
  free(stdlib);
}

static void sessionEnd(SourceFileSet *files) {
  fileSetFree(files);
  compilerSessionEnd();
  typchkSessionEnd();
}

static bool compileModules(FakeFolder *folder, SourceFileSet *files,
                           const char *path, ProjectModules *modules,
                           ProjectError *error) {
  FileSource fileSource = {fakeRead, fakeExists, folder, fakeList};

  return projectModulesCompileWithInfo(&fileSource, files, "/work/shop", path,
                                       /*pathMayBeModule=*/false,
                                       /*checkBroken=*/false, modules, error,
                                       NULL);
}

#define PROJECT_FILE                                                           \
  { "/work/shop/kirby.project.toml", "name = \"shop\"\n" }
#define PROGRAM                                                                \
  { "/work/shop/bin/main.krb", "use shop::till;\nfun main(): unit {}\n" }

static void test_a_file_without_a_project_has_no_modules(void) {
  FakeFile list[] = {{"/work/shop/bin/main.krb", "fun main(): unit {}\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  ProjectModules modules;
  ProjectError error;
  SourceFileSet files;

  sessionBegin(&files);
  assert(compileModules(&folder, &files, "/work/shop/bin/main.krb", &modules,
                        &error));
  assert(modules.units.count == 0);
  projectModulesFree(&modules);
  sessionEnd(&files);
}

static void test_a_program_without_a_use_line_loads_no_modules(void) {
  FakeFile list[] = {PROJECT_FILE,
                     {"/work/shop/src/till.krb", "fun total(: i64 {}\n"},
                     {"/work/shop/bin/main.krb", "fun main(): unit {}\n"}};
  FakeFolder folder = {.files = list, .count = 3};
  ProjectModules modules;
  ProjectError error;
  SourceFileSet files;

  sessionBegin(&files);
  assert(compileModules(&folder, &files, "/work/shop/bin/main.krb", &modules,
                        &error));
  assert(modules.units.count == 0);
  projectModulesFree(&modules);
  sessionEnd(&files);
}

static void test_every_file_in_src_is_compiled(void) {
  FakeFile list[] = {
      PROJECT_FILE,
      PROGRAM,
      {"/work/shop/src/till.krb", "pub fun total(): i64 { return 3; }\n"},
      {"/work/shop/src/log/note.krb", "pub fun note(): i64 { return 4; }\n"}};
  FakeFolder folder = {.files = list, .count = 4};
  ProjectModules modules;
  ProjectError error;
  SourceFileSet files;

  sessionBegin(&files);
  assert(compileModules(&folder, &files, "/work/shop/bin/main.krb", &modules,
                        &error));
  assert(modules.units.count == 2);
  assert(modules.pathIndex == -1);
  projectModulesFree(&modules);
  sessionEnd(&files);
}

static void test_an_error_in_a_module_goes_to_the_sink(void) {
  FakeFile list[] = {PROJECT_FILE,
                     PROGRAM,
                     {"/work/shop/src/till.krb", "fun total(: i64 {}\n"}};
  FakeFolder folder = {.files = list, .count = 3};
  ProjectModules modules;
  ProjectError error = {0};
  Reported reported = {0};
  SourceFileSet files;

  sessionBegin(&files);
  sourceErrorSetSink(receive, &reported);
  assert(!compileModules(&folder, &files, "/work/shop/bin/main.krb", &modules,
                         &error));
  sourceErrorSetSink(NULL, NULL);

  assert(error.exitCode == EXIT_CODE_COMPILER_ERR);
  assert(error.message[0] == '\0');
  assert(reported.count > 0);
  assert(strcmp(reported.path, "src/till.krb") == 0);
  sessionEnd(&files);
}

static void test_a_failed_load_leaves_nothing_behind_for_the_next_one(void) {
  FakeFile broken[] = {PROJECT_FILE,
                       PROGRAM,
                       {"/work/shop/src/till.krb", "fun total(: i64 {}\n"}};
  FakeFile fine[] = {
      PROJECT_FILE,
      PROGRAM,
      {"/work/shop/src/till.krb", "fun total(): i64 { return 3; }\n"}};
  FakeFolder first = {.files = broken, .count = 3};
  FakeFolder second = {.files = fine, .count = 3};
  ProjectModules modules;
  ProjectError error;
  Reported reported = {0};

  for (int round = 0; round < 3; round++) {
    SourceFileSet files;
    sessionBegin(&files);
    sourceErrorSetSink(receive, &reported);
    assert(!compileModules(&first, &files, "/work/shop/bin/main.krb", &modules,
                           &error));
    sourceErrorSetSink(NULL, NULL);
    sessionEnd(&files);

    sessionBegin(&files);
    assert(compileModules(&second, &files, "/work/shop/bin/main.krb", &modules,
                          &error));
    assert(modules.units.count == 1);
    projectModulesFree(&modules);
    sessionEnd(&files);
  }
}

int main(void) {
  test_a_file_without_a_project_has_no_modules();
  test_a_program_without_a_use_line_loads_no_modules();
  test_every_file_in_src_is_compiled();
  test_an_error_in_a_module_goes_to_the_sink();
  test_a_failed_load_leaves_nothing_behind_for_the_next_one();

  printf("All project module tests passed\n");
  return 0;
}
