// -std=c11 hides the POSIX functions these tests use unless asked for them
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _XOPEN_SOURCE 700
#endif
#undef NDEBUG

#include <assert.h>
#include <ftw.h>
#include <limits.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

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

static bool folderGivesName(const char *folder, const char *expected) {
  char *name = projectNameForFolder(folder);
  bool same = expected == NULL ? name == NULL
                               : name != NULL && strcmp(name, expected) == 0;
  free(name);
  return same;
}

static void test_a_new_project_is_named_after_its_folder(void) {
  assert(folderGivesName("/home/ana/shop", "shop"));
  assert(folderGivesName("/home/ana/Tea House", "tea_house"));
  assert(folderGivesName("/home/ana/till-2", "till_2"));
}

static void test_some_folders_give_no_project_name(void) {
  assert(folderGivesName("/home/ana/2fast", NULL));
  assert(folderGivesName("/home/ana/std", NULL));
  assert(folderGivesName("/home/ana/match", NULL));
  assert(folderGivesName("/", NULL));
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

// The root found for `path` in a folder holding the project files at `roots`
static char *rootOf(const char *path, const char *const *roots, int count) {
  FakeFile files[4];

  assert(count <= 4);

  for (int i = 0; i < count; i++) {
    static char names[4][64];
    snprintf(names[i], sizeof names[i], "%s/kirby.project.toml",
             strcmp(roots[i], "/") == 0 ? "" : roots[i]);
    files[i] = (FakeFile){names[i], ""};
  }

  FakeFolder folder = {.files = files, .count = count};
  FileSource fileSource = filesOf(&folder);

  return projectFindRoot(&fileSource, path);
}

static void test_the_root_of_a_file_in_the_project_folder_is_that_folder(void) {
  const char *roots[] = {"/work"};
  char *root = rootOf("/work/main.krb", roots, 1);

  assert(root != NULL && strcmp(root, "/work") == 0);
  free(root);
}

static void
test_the_root_of_a_file_deep_in_the_project_is_the_project_folder(void) {
  const char *roots[] = {"/work"};
  char *root = rootOf("/work/bin/tools/main.krb", roots, 1);

  assert(root != NULL && strcmp(root, "/work") == 0);
  free(root);
}

static void test_the_nearest_project_folder_is_the_root(void) {
  const char *roots[] = {"/work", "/work/inner"};
  char *root = rootOf("/work/inner/bin/main.krb", roots, 2);

  assert(root != NULL && strcmp(root, "/work/inner") == 0);
  free(root);
}

static void test_a_file_with_no_project_above_it_has_no_root(void) {
  const char *roots[] = {"/other"};

  assert(rootOf("/work/bin/main.krb", roots, 1) == NULL);
}

static void test_a_folder_below_the_file_is_not_looked_in(void) {
  const char *roots[] = {"/work/main.krb"};

  assert(rootOf("/work/main.krb", roots, 1) == NULL);
}

static void test_a_path_that_is_not_absolute_has_no_root(void) {
  const char *roots[] = {"/work"};

  assert(rootOf("bin/main.krb", roots, 1) == NULL);
}

static void
test_the_root_of_a_file_next_to_the_top_folder_is_the_top_folder(void) {
  const char *roots[] = {"/"};
  char *root = rootOf("/main.krb", roots, 1);

  assert(root != NULL && strcmp(root, "/") == 0);
  free(root);
}

/* Real folders, for the root `krb` uses, which depends on where it is run */

static int removeEntry(const char *path, const struct stat *info, int type,
                       struct FTW *position) {
  (void)info;
  (void)type;
  (void)position;
  return remove(path);
}

// A new folder to work in, which becomes the current folder
static void enterNewFolder(char *folder) {
  char made[] = "/tmp/kirby_project_XXXXXX";
  assert(mkdtemp(made) != NULL);
  assert(realpath(made, folder) != NULL);
  assert(chdir(folder) == 0);
}

static void removeFolder(const char *folder) {
  assert(chdir("/") == 0);
  assert(nftw(folder, removeEntry, 8, FTW_DEPTH | FTW_PHYS) == 0);
}

static void makeProject(const char *path) {
  char file[PATH_MAX];
  snprintf(file, sizeof file, "%s/kirby.project.toml", path);

  mkdir(path, 0700);
  FILE *made = fopen(file, "w");
  assert(made != NULL);
  fclose(made);
}

static void expectRoot(const char *path, const char *expected) {
  char *root = projectRootForCommand(&diskFileSource, path);

  if (expected == NULL) {
    assert(root == NULL);
  } else {
    assert(root != NULL && strcmp(root, expected) == 0);
  }

  free(root);
}

static void test_the_root_is_found_from_the_folder_of_the_file(void) {
  char folder[PATH_MAX];
  enterNewFolder(folder);
  makeProject("shop");
  assert(mkdir("shop/bin", 0700) == 0);

  char shop[PATH_MAX + 8];
  snprintf(shop, sizeof shop, "%s/shop", folder);
  expectRoot("shop/bin/main.krb", shop);

  removeFolder(folder);
}

static void test_the_project_of_the_file_wins_over_the_current_one(void) {
  char folder[PATH_MAX];
  enterNewFolder(folder);
  makeProject("shop");
  makeProject("till");
  assert(chdir("till") == 0);

  char shop[PATH_MAX + 8];
  snprintf(shop, sizeof shop, "%s/shop", folder);
  expectRoot("../shop/main.krb", shop);

  removeFolder(folder);
}

static void test_a_file_outside_any_project_uses_the_current_project(void) {
  char folder[PATH_MAX];
  enterNewFolder(folder);
  makeProject("shop");
  assert(mkdir("shop/src", 0700) == 0);
  assert(mkdir("scripts", 0700) == 0);
  assert(chdir("shop/src") == 0);

  expectRoot("../../scripts/report.krb", "..");

  removeFolder(folder);
}

static void test_without_a_file_the_search_starts_at_the_current_folder(void) {
  char folder[PATH_MAX];
  enterNewFolder(folder);
  makeProject("shop");
  assert(mkdir("shop/src", 0700) == 0);
  assert(mkdir("shop/src/tills", 0700) == 0);
  assert(chdir("shop/src/tills") == 0);

  expectRoot(NULL, "../..");

  removeFolder(folder);
}

static void test_the_current_folder_needs_no_root_when_it_is_the_project(void) {
  char folder[PATH_MAX];
  enterNewFolder(folder);
  makeProject("shop");
  assert(chdir("shop") == 0);

  expectRoot(NULL, NULL);
  expectRoot("main.krb", NULL);

  removeFolder(folder);
}

static void test_there_is_no_root_when_there_is_no_project(void) {
  char folder[PATH_MAX];
  enterNewFolder(folder);

  expectRoot(NULL, NULL);
  expectRoot("main.krb", NULL);

  removeFolder(folder);
}

int main(void) {
  test_a_new_project_is_named_after_its_folder();
  test_some_folders_give_no_project_name();
  test_a_folder_without_a_project_file_has_an_empty_project();
  test_the_project_file_is_read_from_the_project_folder();
  test_bin_examples_and_libs_are_read();
  test_a_project_file_that_is_not_toml_fails_with_a_message();
  test_libs_that_is_not_a_list_is_reported();
  test_a_prefix_that_is_not_a_name_is_reported();
  test_a_path_joins_the_folder_unless_it_is_absolute();
  test_the_root_of_a_file_in_the_project_folder_is_that_folder();
  test_the_root_of_a_file_deep_in_the_project_is_the_project_folder();
  test_the_nearest_project_folder_is_the_root();
  test_a_file_with_no_project_above_it_has_no_root();
  test_a_folder_below_the_file_is_not_looked_in();
  test_a_path_that_is_not_absolute_has_no_root();
  test_the_root_of_a_file_next_to_the_top_folder_is_the_top_folder();

  test_the_root_is_found_from_the_folder_of_the_file();
  test_the_project_of_the_file_wins_over_the_current_one();
  test_a_file_outside_any_project_uses_the_current_project();
  test_without_a_file_the_search_starts_at_the_current_folder();
  test_the_current_folder_needs_no_root_when_it_is_the_project();
  test_there_is_no_root_when_there_is_no_project();

  printf("All project tests passed\n");
  return 0;
}
