// realpath() needs this, and it has to come before the first system header
#ifndef _XOPEN_SOURCE
#define _XOPEN_SOURCE 700
#endif

// toml-c.h sets the feature macros the system headers need, so it comes first
#include "../lib/toml-c/toml-c.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <unistd.h>

#include "common.h"
#include "modules.h"
#include "project.h"

static void *checkedMalloc(size_t size) {
  void *memory = malloc(size);

  if (memory == NULL) {
    fprintf(stderr, "Not enough memory to read the project.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  return memory;
}

char *projectPath(const char *root, const char *path) {
  if (root == NULL || path[0] == '/') {
    char *copy = checkedMalloc(strlen(path) + 1);
    strcpy(copy, path);
    return copy;
  }

  size_t length = strlen(root) + strlen("/") + strlen(path) + 1;
  char *joined = checkedMalloc(length);
  snprintf(joined, length, "%s/%s", root, path);
  return joined;
}

// Walk up an absolute path to try and find kirby.project.toml
char *projectFindRoot(const FileSource *fileSource, const char *path) {
  static const char projectFile[] = "/kirby.project.toml";

  if (path[0] != '/')
    return NULL;

  char *folder = checkedMalloc(strlen(path) + 1);
  char *candidate = checkedMalloc(strlen(path) + sizeof projectFile);
  char *slash;

  strcpy(folder, path);

  while ((slash = strrchr(folder, '/')) != NULL) {
    *slash = '\0';
    snprintf(candidate, strlen(path) + sizeof projectFile, "%s%s", folder,
             projectFile);

    if (fileSourceExists(fileSource, candidate)) {
      free(candidate);

      // The folder of a file right under "/" is "/" itself
      return folder[0] == '\0' ? strcpy(folder, "/") : folder;
    }
  }

  free(candidate);
  free(folder);
  return NULL;
}

// The project folder of the folder `folder`, which is absolute
static char *rootOfFolder(const FileSource *fileSource, const char *folder) {
  size_t length = strlen(folder) + strlen("/x") + 1;
  char *inside = checkedMalloc(length);
  snprintf(inside, length, "%s/x", folder);

  char *root = projectFindRoot(fileSource, inside);
  free(inside);
  return root;
}

// The project folder of the folder that holds the file at `path`
static char *rootOfFile(const FileSource *fileSource, const char *path) {
  const char *slash = strrchr(path, '/');
  size_t length = slash == NULL ? 0 : (size_t)(slash - path) + 1;
  char *folder = checkedMalloc(length + 2);

  memcpy(folder, path, length);
  strcpy(folder + length, ".");

  // Resolves "." and "..", so the folders above are the real ones
  char *resolved = realpath(folder, NULL);
  free(folder);

  if (resolved == NULL)
    return NULL;

  char *root = rootOfFolder(fileSource, resolved);
  free(resolved);
  return root;
}

// `root` as seen from `current`, when `current` is `root` or inside it
static char *rootFrom(char *root, const char *current) {
  size_t length = strcmp(root, "/") == 0 ? 0 : strlen(root);

  if (strncmp(current, root, length) != 0 ||
      (current[length] != '/' && current[length] != '\0'))
    return root;

  int depth = 0;

  for (const char *c = current + length; *c != '\0'; c++) {
    if (*c == '/' && c[1] != '\0')
      depth++;
  }

  free(root);

  if (depth == 0)
    return NULL;

  char *up = checkedMalloc((size_t)depth * strlen("../"));

  for (int i = 0; i < depth; i++)
    memcpy(up + i * strlen("../"), "../", strlen("../"));

  up[depth * strlen("../") - 1] = '\0';
  return up;
}

char *projectRootForCommand(const FileSource *fileSource, const char *path) {
  char *current = realpath(".", NULL);

  if (current == NULL)
    return NULL;

  char *root = path == NULL ? NULL : rootOfFile(fileSource, path);

  if (root == NULL)
    root = rootOfFolder(fileSource, current);

  if (root != NULL)
    root = rootFrom(root, current);

  free(current);
  return root;
}

/* Reads one entry of "libs": a path, or a [prefix, path] pair. */
static bool readLib(const toml_array_t *array, int i, KirbyProject *project) {
  ProjectLib lib = {0};
  toml_array_t *pair = toml_array_array(array, i);

  if (pair == NULL) {
    toml_value_t path = toml_array_string(array, i);

    if (!path.ok)
      return false;

    lib.path = path.u.s;
  } else {
    if (toml_array_len(pair) != 2)
      return false;

    toml_value_t prefix = toml_array_string(pair, 0);
    toml_value_t path = toml_array_string(pair, 1);
    lib.prefix = prefix.ok ? prefix.u.s : NULL;
    lib.path = path.ok ? path.u.s : NULL;
  }

  // Added even when incomplete, so projectFree() frees its strings
  project->libs[project->libCount++] = lib;
  return lib.path != NULL && (pair == NULL || lib.prefix != NULL);
}

/* Reads the "libs" list of a project. */
static void readLibs(const toml_table_t *table, KirbyProject *project) {
  toml_array_t *array = toml_table_array(table, "libs");

  if (array == NULL) {
    project->libsInvalid = toml_table_unparsed(table, "libs") != NULL ||
                           toml_table_table(table, "libs") != NULL;
    return;
  }

  int length = toml_array_len(array);
  // One extra, so an empty list isn't NULL
  project->libs = malloc(sizeof(ProjectLib) * (size_t)(length + 1));

  if (project->libs == NULL) {
    fprintf(stderr, "Not enough memory to read \"libs\".\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; i < length; i++) {
    if (!readLib(array, i, project)) {
      project->libsInvalid = true;
      return;
    }

    char *prefix = project->libs[i].prefix;

    if (prefix != NULL && !moduleIsValidPath(prefix)) {
      project->badPrefix = prefix;
      return;
    }
  }
}

static bool isValidProjectName(const char *name) {
  // `std` is the standard library
  return moduleIsValidName(name) && strcmp(name, "std") != 0;
}

bool projectCheckName(const KirbyProject *project, ProjectError *error) {
  error->exitCode = EXIT_CODE_COMPILER_ERR;

  if (project->name == NULL) {
    snprintf(error->message, sizeof error->message,
             "The project has no name. Add one to kirby.project.toml, such as "
             "name = \"shop\".");
    return false;
  }

  if (!isValidProjectName(project->name)) {
    snprintf(error->message, sizeof error->message,
             "\"%s\" in kirby.project.toml can't be a project's name. A name "
             "starts with a lower case letter and has only lower case letters, "
             "digits and '_'. It can't be \"std\" or a reserved word.",
             project->name);
    return false;
  }

  return true;
}

char *projectNameForFolder(const char *path) {
  const char *slash = strrchr(path, '/');
  const char *folder = slash != NULL ? slash + 1 : path;
  char *name = checkedMalloc(strlen(folder) + 1);
  size_t length = 0;

  for (const char *c = folder; *c != '\0'; c++) {
    char lower = *c >= 'A' && *c <= 'Z' ? (char)(*c - 'A' + 'a') : *c;
    bool fits =
        (lower >= 'a' && lower <= 'z') || (lower >= '0' && lower <= '9');

    name[length++] = fits ? lower : '_';
  }

  name[length] = '\0';

  if (isValidProjectName(name))
    return name;

  free(name);
  return NULL;
}

char *projectNameForCurrentFolder(void) {
  char *folder = realpath(".", NULL);

  if (folder == NULL)
    return NULL;

  char *name = projectNameForFolder(folder);
  free(folder);
  return name;
}

bool projectCheckLibs(const KirbyProject *project, ProjectError *error) {
  error->exitCode = EXIT_CODE_COMPILER_ERR;

  if (project->libsInvalid) {
    snprintf(error->message, sizeof error->message,
             "\"libs\" in kirby.project.toml must be a list of paths or "
             "[prefix, path] pairs, such as libs = [\"src/lib.krb\", "
             "[\"logger\", \"src/logger.krb\"]].");
    return false;
  }

  if (project->badPrefix != NULL) {
    snprintf(error->message, sizeof error->message,
             "\"%s\" in \"libs\" isn't a valid prefix. A prefix is a name, or "
             "names joined by \"::\", such as \"app::logger\".",
             project->badPrefix);
    return false;
  }

  return true;
}

bool projectLoad(const FileSource *fileSource, const char *root,
                 KirbyProject *project, ProjectError *error) {
  *project = (KirbyProject){0};

  char *path = projectPath(root, "kirby.project.toml");
  char *tomlsource = fileSourceRead(fileSource, path);
  free(path);

  if (tomlsource == NULL)
    return true;

  char errbuf[200];
  toml_table_t *table = toml_parse(tomlsource, errbuf, sizeof(errbuf));
  free(tomlsource);

  if (table == NULL) {
    // The parser says "internal error" for a missing ',' or ']', and adds the
    // path of its own source
    const char *reason = strncmp(errbuf, "internal error", 14) == 0
                             ? "syntax error, such as a missing ',' or ']'"
                             : errbuf;

    error->exitCode = EXIT_CODE_COMPILER_ERR;
    snprintf(error->message, sizeof error->message,
             "Could not read kirby.project.toml: %s", reason);
    return false;
  }

  toml_value_t name = toml_table_string(table, "name");

  if (name.ok)
    project->name = name.u.s;

  toml_value_t bin_value = toml_table_string(table, "bin");

  if (bin_value.ok) {
    project->bin = bin_value.u.s;
  }

  toml_value_t examples_value = toml_table_string(table, "examples");

  if (examples_value.ok) {
    project->examples = examples_value.u.s;
  }

  readLibs(table, project);

  toml_free(table);
  return true;
}

void projectFree(KirbyProject *project) {
  free(project->name);
  free(project->bin);
  free(project->examples);

  for (int i = 0; i < project->libCount; i++) {
    free(project->libs[i].path);
    free(project->libs[i].prefix);
  }

  free(project->libs);
  *project = (KirbyProject){0};
}
