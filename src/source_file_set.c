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

int fileSetAdd(SourceFileSet *set, const char *name) {
  if (set->count == set->capacity) {
    set->capacity = set->capacity == 0 ? 4 : set->capacity * 2;
    set->files = (SourceFile *)realloc(set->files, sizeof(SourceFile) *
                                                       (size_t)set->capacity);

    if (set->files == NULL)
      outOfMemory();
  }

  size_t length = strlen(name);
  char *copy = (char *)malloc(length + 1);

  if (copy == NULL)
    outOfMemory();

  memcpy(copy, name, length + 1);
  set->files[set->count] = (SourceFile){.name = copy};

  return set->count++;
}

const SourceFile *fileSetGet(const SourceFileSet *set, int id) {
  return id >= 0 && id < set->count ? &set->files[id] : NULL;
}

void fileSetFree(SourceFileSet *set) {
  for (int i = 0; i < set->count; i++)
    free(set->files[i].name);

  free(set->files);
  fileSetInit(set);
}
