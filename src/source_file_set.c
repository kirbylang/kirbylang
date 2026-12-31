#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "source_file_set.h"

static void outOfMemory(void) {
  fprintf(stderr, "Out of memory for the file set\n");
  exit(EXIT_CODE_OS_ERR);
}

void fileSetInit(SourceFileSet *set) {
  set->files = NULL;
  set->count = 0;
  set->capacity = 0;
}

static char *copyOf(const char *text) {
  size_t length = strlen(text);
  char *copy = (char *)malloc(length + 1);

  if (copy == NULL)
    outOfMemory();

  memcpy(copy, text, length + 1);
  return copy;
}

int fileSetAdd(SourceFileSet *set, const char *name) {
  if (set->count == set->capacity) {
    set->capacity = set->capacity == 0 ? 4 : set->capacity * 2;
    set->files = (SourceFile *)realloc(set->files, sizeof(SourceFile) *
                                                       (size_t)set->capacity);

    if (set->files == NULL)
      outOfMemory();
  }

  set->files[set->count] = (SourceFile){.name = copyOf(name)};

  return set->count++;
}

void fileSetSetModule(SourceFileSet *set, int id, const char *module) {
  free(set->files[id].module);
  set->files[id].module = module != NULL ? copyOf(module) : NULL;
}

const SourceFile *fileSetGet(const SourceFileSet *set, int id) {
  return id >= 0 && id < set->count ? &set->files[id] : NULL;
}

void fileSetFree(SourceFileSet *set) {
  for (int i = 0; i < set->count; i++) {
    free(set->files[i].name);
    free(set->files[i].module);
  }

  free(set->files);
  fileSetInit(set);
}
