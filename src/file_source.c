#include <dirent.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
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

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to list files.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

char **fileListAdd(char **names, int *count, const char *name) {
  for (int i = 0; i < *count; i++) {
    if (strcmp(names[i], name) == 0)
      return names;
  }

  names = checkAllocated(realloc(names, sizeof(char *) * (size_t)(*count + 1)));
  char *copy = checkAllocated(malloc(strlen(name) + 1));
  names[(*count)++] = strcpy(copy, name);
  return names;
}

void fileListFree(char **names, int count) {
  for (int i = 0; i < count; i++)
    free(names[i]);

  free(names);
}

static char **diskList(void *data, const char *folder, int *count) {
  (void)data;
  DIR *directory = opendir(folder);
  char **names = NULL;

  if (directory == NULL)
    return NULL;

  struct dirent *entry;

  while ((entry = readdir(directory)) != NULL) {
    if (strcmp(entry->d_name, ".") != 0 && strcmp(entry->d_name, "..") != 0)
      names = fileListAdd(names, count, entry->d_name);
  }

  closedir(directory);
  return names;
}

const FileSource diskFileSource = {
    .read = diskRead, .exists = diskExists, .data = NULL, .list = diskList};

char *fileSourceRead(const FileSource *fileSource, const char *path) {
  return fileSource->read(fileSource->data, path);
}

bool fileSourceExists(const FileSource *fileSource, const char *path) {
  return fileSource->exists(fileSource->data, path);
}

char **fileSourceList(const FileSource *fileSource, const char *folder,
                      int *count) {
  *count = 0;

  if (fileSource->list == NULL)
    return NULL;

  return fileSource->list(fileSource->data, folder, count);
}

char *filePathTidied(const char *path) {
  bool absolute = path[0] == '/';
  char *tidied = checkAllocated(malloc(strlen(path) + 2));
  size_t start = absolute ? 1 : 0;
  size_t length = start;

  tidied[0] = '/';

  for (const char *part = path; *part != '\0';) {
    size_t size = strcspn(part, "/");
    bool up = size == 2 && part[0] == '.' && part[1] == '.';

    // The start of the part written last
    size_t last = length;

    while (last > start && tidied[last - 1] != '/')
      last--;

    bool lastIsUp =
        length - last == 2 && tidied[last] == '.' && tidied[last + 1] == '.';

    if (up && length > start && !lastIsUp) {
      length = last > start ? last - 1 : start;
    } else if (size > 0 && !(size == 1 && part[0] == '.') &&
               !(up && absolute)) {
      if (length > start)
        tidied[length++] = '/';

      memcpy(tidied + length, part, size);
      length += size;
    }

    part += size;
    part += strspn(part, "/");
  }

  tidied[length] = '\0';
  return tidied;
}
