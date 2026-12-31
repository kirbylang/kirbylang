#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/project_files.h"

typedef struct {
  const char *folder;
  const char *names[4];
} FakeFolder;

static char *noFile(void *data, const char *path) {
  (void)data;
  (void)path;
  return NULL;
}

static bool isTeahouseProject(void *data, const char *path) {
  (void)data;
  return strcmp(path, "src/teahouse/kirby.project.toml") == 0;
}

static char **listFolder(void *data, const char *folder, int *count) {
  char **names = NULL;

  for (const FakeFolder *fake = data; fake->folder != NULL; fake++) {
    if (strcmp(fake->folder, folder) != 0)
      continue;

    for (int i = 0; i < 4 && fake->names[i] != NULL; i++)
      names = fileListAdd(names, count, fake->names[i]);
  }

  return names;
}

static bool findIn(FakeFolder *folders, const char *root, ProjectFiles *files,
                   ProjectError *error) {
  FileSource source = {noFile, isTeahouseProject, folders, listFolder};
  return projectFilesFind(&source, root, "shop", files, error);
}

static void test_files_are_found_in_every_folder_sorted_by_path(void) {
  FakeFolder folders[] = {
      {"/work/shop/src", {"tax.krb", "cart", "notes.txt", "cart.krb"}},
      {"/work/shop/src/cart", {"discount.krb"}},
      {0},
  };
  ProjectFiles files;
  ProjectError error;

  assert(findIn(folders, "/work/shop", &files, &error));
  assert(files.count == 3);
  assert(strcmp(files.items[0].path, "src/cart.krb") == 0);
  assert(strcmp(files.items[0].module, "shop::cart") == 0);
  assert(strcmp(files.items[1].path, "src/cart/discount.krb") == 0);
  assert(strcmp(files.items[1].module, "shop::cart::discount") == 0);
  assert(strcmp(files.items[2].module, "shop::tax") == 0);
  projectFilesFree(&files);
}

static void test_lib_is_the_module_of_the_project_only_in_src(void) {
  FakeFolder folders[] = {
      {"src", {"lib.krb", "cart"}}, {"src/cart", {"lib.krb"}}, {0}};
  ProjectFiles files;
  ProjectError error;

  assert(findIn(folders, NULL, &files, &error));
  assert(strcmp(files.items[0].module, "shop::cart::lib") == 0);
  assert(strcmp(files.items[1].module, "shop") == 0);
  projectFilesFree(&files);
}

static void test_a_file_an_editor_hides_is_left_out(void) {
  FakeFolder folders[] = {{"src", {".#cart.krb", "cart.krb"}}, {0}};
  ProjectFiles files;
  ProjectError error;

  assert(findIn(folders, NULL, &files, &error));
  assert(files.count == 1);
  projectFilesFree(&files);
}

static void test_a_project_in_a_folder_keeps_its_files(void) {
  FakeFolder folders[] = {
      {"src", {"cart.krb", "teahouse"}}, {"src/teahouse", {"menu.krb"}}, {0}};
  ProjectFiles files;
  ProjectError error;

  assert(findIn(folders, NULL, &files, &error));
  assert(files.count == 1);
  projectFilesFree(&files);
}

static void test_a_folder_that_can_not_be_a_name_is_an_error(void) {
  FakeFolder folders[] = {{"src", {"Old"}}, {"src/Old", {"cart.krb"}}, {0}};
  ProjectFiles files;
  ProjectError error;

  assert(!findIn(folders, NULL, &files, &error));
  assert(strstr(error.message, "\"src/Old/cart.krb\"") != NULL);
  projectFilesFree(&files);
}

static void test_a_use_line_says_whether_a_project_is_needed(void) {
  assert(sourceUsesProject("use shop::cart;\n"));
  assert(!sourceUsesProject("use std::date::Date;\n"));
  assert(!sourceUsesProject("// use shop::cart;\nfun main(): unit {}\n"));
}

int main(void) {
  test_files_are_found_in_every_folder_sorted_by_path();
  test_lib_is_the_module_of_the_project_only_in_src();
  test_a_file_an_editor_hides_is_left_out();
  test_a_project_in_a_folder_keeps_its_files();
  test_a_folder_that_can_not_be_a_name_is_an_error();
  test_a_use_line_says_whether_a_project_is_needed();

  printf("project files: ok\n");
  return 0;
}
