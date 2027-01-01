#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lexer.h"
#include "modules.h"
#include "project_files.h"
#include "strbuf.h"

#define SOURCE_FOLDER "src"
#define EXTENSION ".krb"
// The file that is the module named like the project
#define ROOT_FILE "src/lib.krb"

static char *copyOf(const char *text) {
  char *copy = malloc(strlen(text) + 1);

  if (copy == NULL) {
    fprintf(stderr, "Not enough memory to read the project's files.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  return strcpy(copy, text);
}

static bool isSource(const char *name) {
  size_t length = strlen(name);
  size_t extension = strlen(EXTENSION);
  return length > extension &&
         strcmp(name + length - extension, EXTENSION) == 0;
}

static void addFile(ProjectFiles *files, const char *path) {
  if (files->count == files->capacity) {
    files->capacity = files->capacity == 0 ? 8 : files->capacity * 2;
    files->items =
        realloc(files->items, sizeof(ProjectFile) * (size_t)files->capacity);

    if (files->items == NULL) {
      fprintf(stderr, "Not enough memory to read the project's files.\n");
      exit(EXIT_CODE_OS_ERR);
    }
  }

  files->items[files->count++] = (ProjectFile){.path = copyOf(path)};
}

// `src/cart/discount.krb` as `shop::cart::discount`, or NULL when a part of it
// can't be in a module's name
static char *moduleNameOf(const char *project, const char *path) {
  if (strcmp(path, ROOT_FILE) == 0)
    return copyOf(project);

  StrBuf name;
  sb_init(&name);
  sb_append(&name, project);

  char *parts = copyOf(path + strlen(SOURCE_FOLDER) + 1);
  parts[strlen(parts) - strlen(EXTENSION)] = '\0';

  bool valid = true;

  for (char *part = parts; part != NULL;) {
    char *slash = strchr(part, '/');

    if (slash != NULL)
      *slash = '\0';

    valid = valid && moduleIsValidName(part);
    sb_append(&name, "::");
    sb_append(&name, part);
    part = slash != NULL ? slash + 1 : NULL;
  }

  free(parts);

  char *result = valid ? copyOf(name.data) : NULL;
  sb_free(&name);
  return result;
}

// Whether a folder has a project of its own, which its files belong to
static bool isProject(const FileSource *fileSource, const char *root,
                      const char *folder) {
  StrBuf path;
  sb_init(&path);
  sb_append(&path, folder);
  sb_append(&path, "/kirby.project.toml");

  char *location = projectPath(root, path.data);
  bool exists = fileSourceExists(fileSource, location);

  free(location);
  sb_free(&path);
  return exists;
}

static void addFolder(const FileSource *fileSource, const char *root,
                      const char *folder, ProjectFiles *files) {
  char *location = projectPath(root, folder);
  int count = 0;
  char **names = fileSourceList(fileSource, location, &count);

  free(location);

  for (int i = 0; i < count; i++) {
    if (names[i][0] == '.')
      continue;

    StrBuf path;
    sb_init(&path);
    sb_append(&path, folder);
    sb_append(&path, "/");
    sb_append(&path, names[i]);

    if (isSource(names[i]))
      addFile(files, path.data);
    else if (!isProject(fileSource, root, path.data))
      addFolder(fileSource, root, path.data, files);

    sb_free(&path);
  }

  fileListFree(names, count);
}

static int byPath(const void *a, const void *b) {
  return strcmp(((const ProjectFile *)a)->path, ((const ProjectFile *)b)->path);
}

void projectFilesIn(const FileSource *fileSource, const char *root,
                    const char *folder, ProjectFiles *files) {
  *files = (ProjectFiles){0};
  addFolder(fileSource, root, folder, files);

  if (files->count > 1)
    qsort(files->items, (size_t)files->count, sizeof(ProjectFile), byPath);
}

bool projectFilesFind(const FileSource *fileSource, const char *root,
                      const char *name, ProjectFiles *files,
                      ProjectError *error) {
  projectFilesIn(fileSource, root, SOURCE_FOLDER, files);

  for (int i = 0; i < files->count; i++) {
    ProjectFile *file = &files->items[i];
    file->module = moduleNameOf(name, file->path);

    if (file->module == NULL) {
      error->exitCode = EXIT_CODE_COMPILER_ERR;
      snprintf(
          error->message, sizeof error->message,
          "\"%.300s\" can't be a module. The names of the files and folders "
          "in src start with a lower case letter and have only lower case "
          "letters, digits and '_'. They can't be reserved words.",
          file->path);
      return false;
    }
  }

  return true;
}

void projectFilesFree(ProjectFiles *files) {
  for (int i = 0; i < files->count; i++) {
    free(files->items[i].path);
    free(files->items[i].module);
  }

  free(files->items);
  *files = (ProjectFiles){0};
}

bool sourceUsesProject(const char *source) {
  TokenStream tokens = lex(source);
  bool uses = false;

  for (int i = 0; !uses && i + 1 < tokens.count; i++) {
    const Token *next = &tokens.tokens[i + 1];

    uses = tokens.tokens[i].type == TOKEN_USE &&
           next->type == TOKEN_IDENTIFIER && !tokenTextEquals(next, "std");
  }

  tsFree(&tokens);
  return uses;
}
