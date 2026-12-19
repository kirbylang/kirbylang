#include <assert.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/common.h"
#include "../src/project.h"

typedef struct {
  const char *path;
  const char *text;
} FakeFile;

typedef struct {
  const FakeFile *files;
  int count;
  char asked[4][64];
  int askedCount;
} FakeFolder;

static char *fakeRead(void *data, const char *path) {
  FakeFolder *folder = data;

  if (folder->askedCount < 4) {
    snprintf(folder->asked[folder->askedCount++], 64, "%s", path);
  }

  for (int i = 0; i < folder->count; i++) {
    if (strcmp(folder->files[i].path, path) == 0) {
      char *copy = malloc(strlen(folder->files[i].text) + 1);
      assert(copy != NULL);
      strcpy(copy, folder->files[i].text);
      return copy;
    }
  }

  return NULL;
}

static bool fakeExists(void *data, const char *path) {
  FakeFolder *folder = data;

  for (int i = 0; i < folder->count; i++) {
    if (strcmp(folder->files[i].path, path) == 0)
      return true;
  }

  return false;
}

static FileSource filesOf(FakeFolder *folder) {
  return (FileSource){.read = fakeRead, .exists = fakeExists, .data = folder};
}

static bool startsWith(const char *text, const char *prefix) {
  return strncmp(text, prefix, strlen(prefix)) == 0;
}

static void test_a_folder_without_a_project_file_has_an_empty_project(void) {
  FakeFolder folder = {0};
  FileSource fileSource = filesOf(&folder);
  KirbyProject project;
  ProjectError error;

  assert(projectLoad(&fileSource, NULL, &project, &error));
  assert(project.bin == NULL && project.examples == NULL);
  assert(project.libs == NULL && project.libCount == 0);
  assert(!project.libsInvalid && project.badPrefix == NULL);
  assert(strcmp(folder.asked[0], "kirby.project.toml") == 0);

  projectFree(&project);
}

static void test_the_project_file_is_read_from_the_project_folder(void) {
  FakeFile list[] = {{"/work/shop/kirby.project.toml", "bin = \"a.krb\"\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = filesOf(&folder);
  KirbyProject project;
  ProjectError error;

  assert(projectLoad(&fileSource, "/work/shop", &project, &error));
  assert(strcmp(folder.asked[0], "/work/shop/kirby.project.toml") == 0);
  assert(strcmp(project.bin, "a.krb") == 0);

  projectFree(&project);
}

static void test_bin_examples_and_libs_are_read(void) {
  FakeFile list[] = {
      {"kirby.project.toml",
       "bin = \"bin/shop.krb\"\n"
       "examples = \"demos\"\n"
       "libs = [\"src/till.krb\", [\"shop::log\", \"src/log.krb\"]]\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = filesOf(&folder);
  KirbyProject project;
  ProjectError error;

  assert(projectLoad(&fileSource, NULL, &project, &error));
  assert(strcmp(project.bin, "bin/shop.krb") == 0);
  assert(strcmp(project.examples, "demos") == 0);
  assert(project.libCount == 2);
  assert(strcmp(project.libs[0].path, "src/till.krb") == 0);
  assert(project.libs[0].prefix == NULL);
  assert(strcmp(project.libs[1].path, "src/log.krb") == 0);
  assert(strcmp(project.libs[1].prefix, "shop::log") == 0);
  assert(projectCheckLibs(&project, &error));

  projectFree(&project);
}

static void test_a_project_file_that_is_not_toml_fails_with_a_message(void) {
  FakeFile list[] = {{"kirby.project.toml", "bin = = \n"}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = filesOf(&folder);
  KirbyProject project = {0};
  ProjectError error = {0};

  assert(!projectLoad(&fileSource, NULL, &project, &error));
  assert(error.exitCode == EXIT_CODE_COMPILER_ERR);
  assert(startsWith(error.message, "Could not read kirby.project.toml: "));
}

static void test_libs_that_is_not_a_list_is_reported(void) {
  FakeFile list[] = {{"kirby.project.toml", "libs = \"src/lib.krb\"\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = filesOf(&folder);
  KirbyProject project;
  ProjectError error = {0};

  assert(projectLoad(&fileSource, NULL, &project, &error));
  assert(!projectCheckLibs(&project, &error));
  assert(error.exitCode == EXIT_CODE_COMPILER_ERR);
  assert(startsWith(error.message, "\"libs\" in kirby.project.toml must be"));

  projectFree(&project);
}

static void test_a_prefix_that_is_not_a_name_is_reported(void) {
  FakeFile list[] = {
      {"kirby.project.toml", "libs = [[\"1 bad\", \"src/lib.krb\"]]\n"}};
  FakeFolder folder = {.files = list, .count = 1};
  FileSource fileSource = filesOf(&folder);
  KirbyProject project;
  ProjectError error = {0};

  assert(projectLoad(&fileSource, NULL, &project, &error));
  assert(!projectCheckLibs(&project, &error));
  assert(
      startsWith(error.message, "\"1 bad\" in \"libs\" isn't a valid prefix."));

  projectFree(&project);
}

static void test_a_path_joins_the_folder_unless_it_is_absolute(void) {
  char *inside = projectPath("/work/shop", "src/till.krb");
  char *outside = projectPath("/work/shop", "/lib/till.krb");
  char *here = projectPath(NULL, "src/till.krb");

  assert(strcmp(inside, "/work/shop/src/till.krb") == 0);
  assert(strcmp(outside, "/lib/till.krb") == 0);
  assert(strcmp(here, "src/till.krb") == 0);

  free(inside);
  free(outside);
  free(here);
}

int main(void) {
  test_a_folder_without_a_project_file_has_an_empty_project();
  test_the_project_file_is_read_from_the_project_folder();
  test_bin_examples_and_libs_are_read();
  test_a_project_file_that_is_not_toml_fails_with_a_message();
  test_libs_that_is_not_a_list_is_reported();
  test_a_prefix_that_is_not_a_name_is_reported();
  test_a_path_joins_the_folder_unless_it_is_absolute();

  printf("All project tests passed\n");
  return 0;
}
