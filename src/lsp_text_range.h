#ifndef kirby_lsp_text_range_h
#define kirby_lsp_text_range_h

/**
 * A place in a text the way the editor counts it. Lines start at 0, and
 * `character` counts UTF-16 units from the start of the line.
 */
typedef struct {
  int line;
  int character;
} LspTextPosition;

typedef struct {
  LspTextPosition start;
  // Just after the last unit
  LspTextPosition end;
} LspTextRange;

/**
 * Turns a line and a byte column into an editor position. A column inside a
 * character counts the whole character. A column past the end of the line, or a
 * line past the end of the text, gives the end of the line. The line ending is
 * not part of the line. Bytes that are not valid UTF-8 count as one unit each.
 */
LspTextPosition lspTextPositionFromBytes(const char *text, int line,
                                         int byteColumn);

// As lspTextPositionFromBytes(), for `at`, which is `byteColumn` bytes into its
// line. It counts from the start of the line, not of the text, which keeps a
// long file fast.
LspTextPosition lspTextPositionInLine(const char *at, int line, int byteColumn);

// The editor position of the byte `offset` of `text`
LspTextPosition lspTextPositionFromOffset(const char *text, int offset);

/**
 * Turns a span given in lines and byte columns into an editor range. A span
 * with no extent covers the character at its start, or the last character of
 * the line when it starts at the end, so the editor has something to mark. A
 * span that starts on an unknown line is the empty range at the top of the
 * text.
 */
LspTextRange lspTextRangeFromBytes(const char *text, int startLine,
                                   int startColumn, int endLine, int endColumn);

/**
 * Turns an editor position into a byte offset in `text`. A position between
 * the two units of one character gives the start of that character. A
 * character past the end of the line gives the end of the line, which leaves
 * out its line ending. A line past the end of the text gives the end of the
 * last line.
 */
int lspByteOffsetFromPosition(const char *text, LspTextPosition position);

#endif
