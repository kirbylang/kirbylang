#include <stdio.h>

#include "error_position.h"
#include "source_error.h"

static SourceErrorSink sink = NULL;
static void *sinkData = NULL;
static bool muted = false;

void sourceErrorSetSink(SourceErrorSink newSink, void *data) {
  sink = newSink;
  sinkData = data;
}

void sourceErrorSetMuted(bool newMuted) { muted = newMuted; }

void sourceErrorFormat(StrBuf *out, const SourceError *sourceError) {
  if (sourceError->path == NULL && sourceError->startLine == NO_LINE) {
    sb_appendf(out, "Error: %s\n", sourceError->message);
    return;
  }

  appendErrorPosition(out, sourceError->path, sourceError->startLine,
                      sourceError->startColumn);
  sb_append(out, " Error");

  if (sourceError->atEnd) {
    sb_append(out, " at end");
  } else if (sourceError->lexeme != NULL) {
    sb_appendf(out, " at '%.*s'", sourceError->lexemeLength,
               sourceError->lexeme);
  }

  sb_appendf(out, ": %s\n", sourceError->message);
}

static void report(const SourceError *sourceError) {
  if (muted)
    return;

  if (sink != NULL) {
    sink(sourceError, sinkData);
    return;
  }

  StrBuf line;
  sb_init(&line);
  sourceErrorFormat(&line, sourceError);
  fwrite(line.data, 1, line.len, stderr);
  sb_free(&line);
}

// Where a lexeme that starts at the given position ends
static void endOfLexeme(const char *lexeme, int length, int line, int column,
                        int *endLine, int *endColumn) {
  *endLine = line;
  *endColumn = column;

  if (line == NO_LINE || column == NO_COLUMN) {
    return;
  }

  for (int i = 0; i < length; i++) {
    if (lexeme[i] == '\n') {
      (*endLine)++;
      *endColumn = 0;
    } else {
      (*endColumn)++;
    }
  }
}

void sourceErrorAtToken(const Token *token, const char *message) {
  SourceError sourceError = {
      .path = errorFileName(token->file - 1),
      .startLine = token->line,
      .startColumn = token->column,
      .endLine = token->line,
      .endColumn = token->column,
      .message = message,
  };

  if (token->type == TOKEN_EOF) {
    sourceError.atEnd = true;
  } else if (token->type != TOKEN_ERROR) {
    sourceError.lexeme = token->start;
    sourceError.lexemeLength = token->length;
    endOfLexeme(token->start, token->length - token->addedLength, token->line,
                token->column, &sourceError.endLine, &sourceError.endColumn);
  }

  report(&sourceError);
}

void sourceErrorAtSpan(Span span, const char *lexeme, int lexemeLength,
                       const char *message) {
  SourceError sourceError = {
      .path = errorFileName(span.fileId),
      .startLine = span.startLine,
      .startColumn = span.startColumn,
      .endLine = span.endLine == NO_LINE ? span.startLine : span.endLine,
      .endColumn = span.endLine == NO_LINE ? span.startColumn : span.endColumn,
      .lexeme = lexeme,
      .lexemeLength = lexemeLength,
      .message = message,
  };

  report(&sourceError);
}

void sourceErrorWithoutPosition(const char *message) {
  SourceError sourceError = {
      .path = NULL,
      .startLine = NO_LINE,
      .startColumn = NO_COLUMN,
      .endLine = NO_LINE,
      .endColumn = NO_COLUMN,
      .message = message,
  };

  report(&sourceError);
}
