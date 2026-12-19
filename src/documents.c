#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "documents.h"
#include "file_uri.h"

static void *checkedMalloc(size_t size) {
  void *memory = malloc(size);

  if (memory == NULL) {
    fputs("Not enough memory to keep the open documents.\n", stderr);
    exit(71);
  }

  return memory;
}

static char *copyOf(const char *text) {
  char *copy = checkedMalloc(strlen(text) + 1);
  strcpy(copy, text);
  return copy;
}

static void freeDocument(Document *document) {
  free(document->uri);
  free(document->path);
  free(document->text);
}

void documentsInit(Documents *documents) { *documents = (Documents){0}; }

void documentsFree(Documents *documents) {
  for (int i = 0; i < documents->count; i++)
    freeDocument(&documents->items[i]);

  free(documents->items);
  *documents = (Documents){0};
}

static Document *find(const Documents *documents, const char *uri) {
  for (int i = 0; i < documents->count; i++) {
    if (strcmp(documents->items[i].uri, uri) == 0)
      return &documents->items[i];
  }

  return NULL;
}

void documentsOpen(Documents *documents, const char *uri, int version,
                   const char *text) {
  Document *document = find(documents, uri);

  if (document == NULL) {
    if (documents->count == documents->capacity) {
      int capacity = documents->capacity == 0 ? 8 : documents->capacity * 2;
      Document *items =
          realloc(documents->items, sizeof(Document) * (size_t)capacity);

      if (items == NULL) {
        fputs("Not enough memory to keep the open documents.\n", stderr);
        exit(71);
      }

      documents->items = items;
      documents->capacity = capacity;
    }

    document = &documents->items[documents->count++];
    document->uri = copyOf(uri);
    document->path = fileUriToPath(uri);

    if (document->path == NULL)
      document->path = copyOf(uri);
  } else {
    free(document->text);
  }

  document->version = version;
  document->text = copyOf(text);
}

bool documentsChange(Documents *documents, const char *uri, int version,
                     const char *text) {
  Document *document = find(documents, uri);

  if (document == NULL)
    return false;

  char *copy = copyOf(text);
  free(document->text);
  document->text = copy;
  document->version = version;
  return true;
}

bool documentsClose(Documents *documents, const char *uri) {
  Document *document = find(documents, uri);

  if (document == NULL)
    return false;

  freeDocument(document);
  *document = documents->items[--documents->count];
  return true;
}

const Document *documentsFindUri(const Documents *documents, const char *uri) {
  return find(documents, uri);
}

const Document *documentsFindPath(const Documents *documents,
                                  const char *path) {
  for (int i = 0; i < documents->count; i++) {
    if (strcmp(documents->items[i].path, path) == 0)
      return &documents->items[i];
  }

  return NULL;
}

static char *readOpenOrDisk(void *data, const char *path) {
  const Document *document = documentsFindPath(data, path);

  if (document == NULL)
    return fileSourceRead(&diskFileSource, path);

  return copyOf(document->text);
}

static bool existsOpenOrOnDisk(void *data, const char *path) {
  return documentsFindPath(data, path) != NULL ||
         fileSourceExists(&diskFileSource, path);
}

FileSource documentsFileSource(Documents *documents) {
  return (FileSource){
      .read = readOpenOrDisk, .exists = existsOpenOrOnDisk, .data = documents};
}
