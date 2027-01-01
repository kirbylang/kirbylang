#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>

#include "lsp_documents.h"
#include "lsp_file_uri.h"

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

static void freeDocument(LspDocument *document) {
  free(document->uri);
  free(document->path);
  free(document->text);
}

void lspDocumentsInit(LspDocuments *documents, const FileSource *fileSource) {
  *documents = (LspDocuments){.fileSource = fileSource};
}

void lspDocumentsFree(LspDocuments *documents) {
  for (int i = 0; i < documents->count; i++)
    freeDocument(&documents->items[i]);

  free(documents->items);
  *documents = (LspDocuments){0};
}

static LspDocument *find(const LspDocuments *documents, const char *uri) {
  for (int i = 0; i < documents->count; i++) {
    if (strcmp(documents->items[i].uri, uri) == 0)
      return &documents->items[i];
  }

  return NULL;
}

void lspDocumentsOpen(LspDocuments *documents, const char *uri, int version,
                      const char *text) {
  LspDocument *document = find(documents, uri);

  if (document == NULL) {
    if (documents->count == documents->capacity) {
      int capacity = documents->capacity == 0 ? 8 : documents->capacity * 2;
      LspDocument *items =
          realloc(documents->items, sizeof(LspDocument) * (size_t)capacity);

      if (items == NULL) {
        fputs("Not enough memory to keep the open documents.\n", stderr);
        exit(71);
      }

      documents->items = items;
      documents->capacity = capacity;
    }

    document = &documents->items[documents->count++];
    document->uri = copyOf(uri);
    document->path = lspFileUriToPath(uri);

    if (document->path == NULL)
      document->path = copyOf(uri);
  } else {
    free(document->text);
  }

  document->version = version;
  document->text = copyOf(text);
}

bool lspDocumentsChange(LspDocuments *documents, const char *uri, int version,
                        const char *text) {
  LspDocument *document = find(documents, uri);

  if (document == NULL)
    return false;

  char *copy = copyOf(text);
  free(document->text);
  document->text = copy;
  document->version = version;
  return true;
}

bool lspDocumentsClose(LspDocuments *documents, const char *uri) {
  LspDocument *document = find(documents, uri);

  if (document == NULL)
    return false;

  freeDocument(document);
  *document = documents->items[--documents->count];
  return true;
}

const LspDocument *lspDocumentsFindUri(const LspDocuments *documents,
                                       const char *uri) {
  return find(documents, uri);
}

// True if `path` is the existing file that `first` describes
static bool isFile(const struct stat *first, const char *path) {
  struct stat second;

  return stat(path, &second) == 0 && first->st_dev == second.st_dev &&
         first->st_ino == second.st_ino;
}

// The document at the path written another way, for a file that is not saved
static const LspDocument *findUnsaved(const LspDocuments *documents,
                                      const char *path) {
  const LspDocument *found = NULL;
  char *wanted = filePathTidied(path);

  for (int i = 0; found == NULL && i < documents->count; i++) {
    char *other = filePathTidied(documents->items[i].path);

    if (strcmp(other, wanted) == 0)
      found = &documents->items[i];

    free(other);
  }

  free(wanted);
  return found;
}

const LspDocument *lspDocumentsFindPath(const LspDocuments *documents,
                                        const char *path) {
  for (int i = 0; i < documents->count; i++) {
    if (strcmp(documents->items[i].path, path) == 0)
      return &documents->items[i];
  }

  // A different way of writing the path: a symbolic link, "..", or "//"
  struct stat first;

  if (stat(path, &first) != 0)
    return findUnsaved(documents, path);

  for (int i = 0; i < documents->count; i++) {
    if (isFile(&first, documents->items[i].path))
      return &documents->items[i];
  }

  return NULL;
}

static char *readOpenOrFileSource(void *data, const char *path) {
  const LspDocuments *documents = data;
  const LspDocument *document = lspDocumentsFindPath(documents, path);

  if (document == NULL)
    return fileSourceRead(documents->fileSource, path);

  return copyOf(document->text);
}

static bool existsOpenOrInFileSource(void *data, const char *path) {
  const LspDocuments *documents = data;

  return lspDocumentsFindPath(documents, path) != NULL ||
         fileSourceExists(documents->fileSource, path);
}

// What is saved in the folder, and what is open there but not saved
static char **listOpenOrInFileSource(void *data, const char *folder,
                                     int *count) {
  const LspDocuments *documents = data;
  char **names = fileSourceList(documents->fileSource, folder, count);
  char *wanted = filePathTidied(folder);

  for (int i = 0; i < documents->count; i++) {
    char *path = filePathTidied(documents->items[i].path);
    size_t length = strlen(wanted);

    // The file, or the next folder on the way to it
    if (strncmp(path, wanted, length) == 0 && path[length] == '/') {
      char *name = path + length + 1;

      name[strcspn(name, "/")] = '\0';
      names = fileListAdd(names, count, name);
    }

    free(path);
  }

  free(wanted);
  return names;
}

FileSource lspDocumentsFileSource(LspDocuments *documents) {
  return (FileSource){.read = readOpenOrFileSource,
                      .exists = existsOpenOrInFileSource,
                      .data = documents,
                      .list = listOpenOrInFileSource};
}
