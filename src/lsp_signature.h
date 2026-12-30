#ifndef kirby_lsp_signature_h
#define kirby_lsp_signature_h

#include <stdbool.h>

#include "file_source.h"
#include "lsp_text_range.h"

// Where a parameter is in the text of its signature
typedef struct {
  int start;
  // Just after the last byte
  int end;
} LspSignatureParam;

typedef struct {
  // Such as `add(left: i64, right: i64): i64`. It is ASCII, so a byte is one
  // UTF-16 unit.
  char *label;
  LspSignatureParam *params;
  int paramCount;
  // The parameter the cursor is at. It is `paramCount` or more when the call
  // has too many arguments.
  int active;
} LspSignature;

typedef struct {
  const FileSource *fileSource;
  // The folder that holds the project file, or NULL
  const char *root;
  const char *path;
  // The open document
  const char *text;
  LspTextPosition position;
  // Answer inside a string too. A `(` or `,` that is typed in one does not
  // start a call, so an editor should only ask for this when its user did, or
  // when the signature is shown already.
  bool insideStrings;
} LspSignatureQuery;

/**
 * Finds the signature of the innermost call whose parentheses are around the
 * position. False when there is none, or when nothing is known about what it
 * calls. A function or a literal in an argument is not part of the call.
 */
bool lspSignature(const LspSignatureQuery *query, LspSignature *signature);

void lspSignatureFree(LspSignature *signature);

#endif
