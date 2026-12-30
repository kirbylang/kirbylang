#include <stdbool.h>
#include <stddef.h>

#include "lsp_text_range.h"
#include "token.h"

typedef struct {
  const char *start;
  int length;
} Line;

// Finds a line. A line past the end of the text gives the last line.
static Line findLine(const char *text, int line) {
  const char *start = text;

  for (int i = 0; i < line; i++) {
    const char *newline = start;

    while (*newline != '\0' && *newline != '\n')
      newline++;

    if (*newline == '\0')
      break;

    start = newline + 1;
  }

  int length = 0;

  while (start[length] != '\0' && start[length] != '\n')
    length++;

  if (length > 0 && start[length - 1] == '\r' && start[length] == '\n')
    length--;

  return (Line){start, length};
}

static bool isContinuation(char byte) {
  return ((unsigned char)byte & 0xC0) == 0x80;
}

// The byte length of the character at `at`. A byte that does not start a whole
// valid character is a character of one byte. A line never ends inside a valid
// character because its ending is not a continuation byte.
static int characterLength(const char *at) {
  unsigned char lead = (unsigned char)*at;
  int length = 1;

  if (lead >= 0xC2 && lead <= 0xDF)
    length = 2;
  else if (lead >= 0xE0 && lead <= 0xEF)
    length = 3;
  else if (lead >= 0xF0 && lead <= 0xF4)
    length = 4;

  for (int i = 1; i < length; i++) {
    if (!isContinuation(at[i]))
      return 1;
  }

  return length;
}

static int unitsOf(int byteLength) { return byteLength == 4 ? 2 : 1; }

// UTF-16 units in the characters that start before `column`
static int unitsBefore(Line line, int column) {
  int units = 0;
  int at = 0;

  while (at < column && at < line.length) {
    int length = characterLength(line.start + at);

    units += unitsOf(length);
    at += length;
  }

  return units;
}

// The byte where the last character of the line starts
static int lastCharacterStart(Line line) {
  int last = 0;
  int at = 0;

  while (at < line.length) {
    last = at;
    at += characterLength(line.start + at);
  }

  return last;
}

static int clampedLine(const char *text, int line) {
  int count = 0;

  for (const char *c = text; *c != '\0' && count < line; c++) {
    if (*c == '\n')
      count++;
  }

  return count;
}

LspTextPosition lspTextPositionFromOffset(const char *text, int offset) {
  int line = 0;
  int lineStart = 0;

  for (int i = 0; i < offset; i++) {
    if (text[i] == '\n') {
      line++;
      lineStart = i + 1;
    }
  }

  return lspTextPositionInLine(text + offset, line, offset - lineStart);
}

int lspByteOffsetFromPosition(const char *text, LspTextPosition position) {
  Line line = findLine(text, position.line);
  int units = 0;
  int at = 0;

  if (clampedLine(text, position.line) != position.line)
    return (int)(line.start - text) + line.length;

  while (at < line.length) {
    int length = characterLength(line.start + at);

    if (units + unitsOf(length) > position.character)
      break;

    units += unitsOf(length);
    at += length;
  }

  return (int)(line.start - text) + at;
}

LspTextPosition lspTextPositionFromBytes(const char *text, int line,
                                         int byteColumn) {
  Line found = findLine(text, line);
  return (LspTextPosition){clampedLine(text, line),
                           unitsBefore(found, byteColumn)};
}

LspTextPosition lspTextPositionInLine(const char *at, int line,
                                      int byteColumn) {
  LspTextPosition inLine =
      lspTextPositionFromBytes(at - byteColumn, 0, byteColumn);

  return (LspTextPosition){line, inLine.character};
}

LspTextRange lspTextRangeFromBytes(const char *text, int startLine,
                                   int startColumn, int endLine,
                                   int endColumn) {
  if (startLine == NO_LINE || startColumn == NO_COLUMN)
    return (LspTextRange){0};

  LspTextPosition start =
      lspTextPositionFromBytes(text, startLine, startColumn);
  LspTextPosition end = lspTextPositionFromBytes(text, endLine, endColumn);
  bool hasExtent =
      endLine > startLine || (endLine == startLine && endColumn > startColumn);

  if (hasExtent)
    return (LspTextRange){start, end};

  Line line = findLine(text, startLine);

  if (startColumn < line.length)
    return (LspTextRange){
        start, lspTextPositionFromBytes(text, startLine, startColumn + 1)};

  return (LspTextRange){
      lspTextPositionFromBytes(text, startLine, lastCharacterStart(line)),
      start};
}
