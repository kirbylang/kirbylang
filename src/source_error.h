#ifndef kirby_source_error_h
#define kirby_source_error_h

#include <stdbool.h>

#include "span.h"
#include "strbuf.h"
#include "token.h"

/**
 * One error found in the source before it runs. Lines and columns start at 0
 * and count bytes. Unknown positions are NO_LINE and NO_COLUMN. The pointers
 * are only valid during the call that receives the record, so copy what you
 * keep.
 */
typedef struct {
  // NULL when the source has no name
  const char *path;
  int startLine;
  int startColumn;
  // Just after the last byte. Equal to the start when the extent is unknown.
  int endLine;
  int endColumn;
  // The text the error is at. NULL when there is none.
  const char *lexeme;
  int lexemeLength;
  // The error is at the end of the input
  bool atEnd;
  const char *message;
} SourceError;

typedef void (*SourceErrorSink)(const SourceError *sourceError, void *data);

/**
 * Sends reports to `sink` instead of stderr. NULL sink goes back to stderr.
 */
void sourceErrorSetSink(SourceErrorSink sink, void *data);

// While muted, errors are dropped. The sink stays set.
void sourceErrorSetMuted(bool muted);

// Reports an error at a token. The source name is the one set for errors.
void sourceErrorAtToken(const Token *token, const char *message);

/**
 * Reports an error at a span. `lexeme` may be NULL. The end of the span may be
 * unknown, and then the error ends where it starts.
 */
void sourceErrorAtSpan(Span span, const char *lexeme, int lexemeLength,
                       const char *message);

// Reports an error about the source as a whole
void sourceErrorWithoutPosition(const char *message);

// Appends the line a terminal shows, with its newline
void sourceErrorFormat(StrBuf *out, const SourceError *sourceError);

#endif
