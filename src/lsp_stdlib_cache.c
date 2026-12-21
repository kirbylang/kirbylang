#define _POSIX_C_SOURCE 200809L

#include <errno.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "lsp_stdlib_cache.h"
#include "stdlib_source.h"
#include "version.h"

static char *checkedMalloc(size_t size) {
  char *memory = malloc(size);

  if (memory == NULL) {
    fputs("Not enough memory to write the standard library.\n", stderr);
    exit(71);
  }

  return memory;
}

// A variable's value, or NULL when it is not set or is empty
static const char *variable(const char *name) {
  const char *value = getenv(name);

  return value != NULL && value[0] != '\0' ? value : NULL;
}

static char *join(const char *first, const char *second) {
  size_t length = strlen(first) + strlen(second) + 1;
  char *joined = checkedMalloc(length);

  snprintf(joined, length, "%s%s", first, second);
  return joined;
}

// The cache folder, which the caller frees, or NULL if nothing names one
static char *cacheFolder(void) {
  const char *chosen = variable("KRB_LSP_CACHE_DIR");

  if (chosen != NULL)
    return join(chosen, "");

  const char *xdg = variable("XDG_CACHE_HOME");

  if (xdg != NULL)
    return join(xdg, "/kirby");

  const char *home = variable("HOME");

  if (home == NULL)
    return NULL;

#ifdef __APPLE__
  return join(home, "/Library/Caches/kirby");
#else
  return join(home, "/.cache/kirby");
#endif
}

// Makes `folder` and the folders above it that are missing
static bool makeFolders(const char *folder) {
  char *path = join(folder, "");
  bool ok = true;

  for (char *slash = path + 1; ok; slash++) {
    slash = strchr(slash, '/');

    if (slash != NULL)
      *slash = '\0';

    if (mkdir(path, 0755) != 0 && errno != EEXIST)
      ok = false;

    if (slash == NULL)
      break;

    *slash = '/';
  }

  free(path);
  return ok;
}

// True if the file holds exactly the standard library
static bool holdsStdlib(const char *path) {
  FILE *file = fopen(path, "rb");

  if (file == NULL)
    return false;

  char *text = checkedMalloc((size_t)KIRBY_STDLIB_len + 1);
  size_t count = fread(text, 1, (size_t)KIRBY_STDLIB_len + 1, file);
  bool same = count == KIRBY_STDLIB_len &&
              memcmp(text, KIRBY_STDLIB, KIRBY_STDLIB_len) == 0;

  free(text);
  fclose(file);
  return same;
}

/* Writes the text beside the file and renames it over the file, so an editor
 * that reads the file never sees half of it. */
static bool writeStdlib(const char *path) {
  char suffix[32];

  snprintf(suffix, sizeof suffix, ".%ld.tmp", (long)getpid());

  char *temporary = join(path, suffix);
  FILE *file = fopen(temporary, "wb");
  bool ok = file != NULL;

  if (ok) {
    ok = fwrite(KIRBY_STDLIB, 1, KIRBY_STDLIB_len, file) == KIRBY_STDLIB_len;
    ok = fclose(file) == 0 && ok;
  }

  ok = ok && rename(temporary, path) == 0;

  if (!ok)
    remove(temporary);

  free(temporary);
  return ok;
}

char *lspStdlibCacheFile(void) {
  char *folder = cacheFolder();

  if (folder == NULL)
    return NULL;

  char *name = checkedMalloc(strlen(KIRBY_VERSION) + 16);

  sprintf(name, "/stdlib-%s.krb", KIRBY_VERSION);

  char *path = join(folder, name);
  bool ok = holdsStdlib(path) || (makeFolders(folder) && writeStdlib(path));

  free(name);
  free(folder);

  if (!ok) {
    free(path);
    return NULL;
  }

  return path;
}
