#ifndef kirby_span_h
#define kirby_span_h

#include "token.h"

/**
 * Where a piece of syntax is in its source. Offsets count bytes from the start
 * of the source. Lines and columns start at 0, and a column counts bytes. The
 * end is the position just after the last byte.
 */
typedef struct {
  // The id of the span's file: its position in the SourceFileSet passed to
  // compileSource
  int fileId;
  int startOffset;
  int endOffset;
  int startLine;
  int startColumn;
  int endLine;
  int endColumn;
} Span;

// A span where only the start is known
static inline Span spanOfStart(int line, int column) {
  return (Span){.startLine = line,
                .startColumn = column,
                .endLine = NO_LINE,
                .endColumn = NO_COLUMN};
}

// A span where only the first line is known
static inline Span spanOfLine(int line) {
  return (Span){.startLine = line,
                .startColumn = NO_COLUMN,
                .endLine = NO_LINE,
                .endColumn = NO_COLUMN};
}

#endif
