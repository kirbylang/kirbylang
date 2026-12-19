#ifndef kirby_documents_h
#define kirby_documents_h

#include <stdbool.h>

#include "file_source.h"

// A file the editor has open, with the text the editor holds for it
typedef struct {
  char *uri;
  // The path the URI names, or the URI itself when it is not a file
  char *path;
  int version;
  char *text;
} Document;

typedef struct {
  Document *items;
  int count;
  int capacity;
} Documents;

void documentsInit(Documents *documents);
void documentsFree(Documents *documents);

// Adds a document, or replaces the one with the same URI. The text is copied.
void documentsOpen(Documents *documents, const char *uri, int version,
                   const char *text);

// Replaces the text of an open document. False if it is not open.
bool documentsChange(Documents *documents, const char *uri, int version,
                     const char *text);

// Removes a document. False if it is not open.
bool documentsClose(Documents *documents, const char *uri);

// The open document, or NULL. The pointer is valid until the next change to
// the set of open documents.
const Document *documentsFindUri(const Documents *documents, const char *uri);
const Document *documentsFindPath(const Documents *documents, const char *path);

/**
 * A source that answers from the open documents, and from the disk for any file
 * that is not open. The documents must outlive it.
 */
FileSource documentsFileSource(Documents *documents);

#endif
