#ifndef kirby_lsp_documents_h
#define kirby_lsp_documents_h

#include <stdbool.h>

#include "file_source.h"

// A file the editor has open, with the text the editor holds for it
typedef struct {
  char *uri;
  // The path the URI names, or the URI itself when it is not a file
  char *path;
  int version;
  char *text;
} LspDocument;

typedef struct {
  LspDocument *items;
  int count;
  int capacity;
} LspDocuments;

void lspDocumentsInit(LspDocuments *documents);
void lspDocumentsFree(LspDocuments *documents);

// Adds a document, or replaces the one with the same URI. The text is copied.
void lspDocumentsOpen(LspDocuments *documents, const char *uri, int version,
                      const char *text);

// Replaces the text of an open document. False if it is not open.
bool lspDocumentsChange(LspDocuments *documents, const char *uri, int version,
                        const char *text);

// Removes a document. False if it is not open.
bool lspDocumentsClose(LspDocuments *documents, const char *uri);

// The open document, or NULL. The pointer is valid until the next change to
// the set of open documents.
const LspDocument *lspDocumentsFindUri(const LspDocuments *documents,
                                       const char *uri);
const LspDocument *lspDocumentsFindPath(const LspDocuments *documents,
                                        const char *path);

/**
 * A source that answers from the open documents, and from the disk for any file
 * that is not open. The documents must outlive it.
 */
FileSource lspDocumentsFileSource(LspDocuments *documents);

#endif
