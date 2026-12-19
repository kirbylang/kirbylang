#include <stdio.h>
#include <stdlib.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common.h"
#include "file_source.h"

static char *diskRead(void *data, const char *path) {
  (void)data;
  struct stat info;

  if (stat(path, &info) != 0 || !S_ISREG(info.st_mode))
    return NULL;

  FILE *file = fopen(path, "rb");

  if (file == NULL)
    return NULL;

  fseek(file, 0L, SEEK_END);
  size_t fileSize = (size_t)ftell(file);
  rewind(file);

  char *buffer = (char *)malloc(fileSize + 1);

  if (buffer == NULL) {
    fprintf(stderr, "Not enough memory to read \"%s\".\n", path);
    exit(EXIT_CODE_OS_ERR);
  }

  size_t bytesRead = fread(buffer, sizeof(char), fileSize, file);
  buffer[bytesRead] = '\0';

  fclose(file);
  return buffer;
}

static bool diskExists(void *data, const char *path) {
  (void)data;
  return access(path, F_OK) == 0;
}

const FileSource diskFileSource = {
    .read = diskRead, .exists = diskExists, .data = NULL};

char *fileSourceRead(const FileSource *fileSource, const char *path) {
  return fileSource->read(fileSource->data, path);
}

bool fileSourceExists(const FileSource *fileSource, const char *path) {
  return fileSource->exists(fileSource->data, path);
}
