#ifndef kirby_lsp_cursor_h
#define kirby_lsp_cursor_h

#include "span.h"

// What can be written at the cursor
typedef enum {
  // Nothing to suggest, as in a comment, a string, a number or a new name
  CURSOR_NOTHING,
  // A field or method of the value before a `.`, or a static method of the type
  // before it
  CURSOR_MEMBER,
  // After `::`: a variant of the enum before it, or a name in that module
  CURSOR_VARIANT,
  // A name or a keyword, or a name after the path of a module such as `money::`
  CURSOR_NAME,
  // A name of a `use` line. The line is cut short in `marked`, so that it is
  // not an error.
  CURSOR_USE,
  // The name of a field, in a literal or a pattern of a struct or of a variant
  CURSOR_FIELD,
} CursorPlace;

// The names that fit a place, which can be joined with `|`
typedef enum {
  CURSOR_VALUES = 1,
  // Structs, enums and type aliases
  CURSOR_TYPES = 2,
  CURSOR_TRAITS = 4,
  CURSOR_TYPE_PARAMS = 8,
  // Such as `string` and `i64`
  CURSOR_BUILTIN_TYPES = 16,
} CursorNames;

#define CURSOR_MAX_KEYWORDS 16

/**
 * The place of a cursor in code that is being typed. Such code often reads as
 * something else, so a made-up name is written at the cursor first: `tea.`
 * becomes `tea.kirbyCompletionMarker`. Where that name ends up in the syntax
 * tree gives the place.
 */
typedef struct {
  CursorPlace place;
  // The text with the made-up name in it. Offsets in the spans below count from
  // its start.
  char *marked;
  // The word at the cursor, as byte offsets in the text as it is open. They are
  // the same when there is no word yet.
  int wordStart;
  int wordEnd;
  // A `(` follows the word
  bool isCalled;
  // For CURSOR_MEMBER: the expression before the `.`
  Span receiver;
  // What is written before the word: for CURSOR_MEMBER the receiver when it is
  // one name, for CURSOR_VARIANT the name before the `::`, and for CURSOR_NAME
  // the path without its last `::`, also for CURSOR_USE. NULL when there is no
  // such name.
  char *before;
  // For CURSOR_FIELD, where `before` is the struct or the enum: the variant, or
  // NULL for a struct
  char *variant;
  // For CURSOR_FIELD: the names of the fields that are written already
  char **written;
  int writtenCount;
  // For CURSOR_VARIANT and CURSOR_NAME. Can be 0 where only a keyword fits.
  CursorNames names;
  // For CURSOR_NAME: the keywords that fit
  const char *keywords[CURSOR_MAX_KEYWORDS];
  int keywordCount;
  // False in a value at the top level, which can't use its own name
  bool isInFunction;
  // The name of the type that the impl around the cursor is for. It is empty
  // when there is none.
  Span implTarget;
} LspCursor;

/**
 * Finds the place of the byte `offset` in `text`, an open document. Only the
 * text is looked at, not the types. Free the
 * result with lspCursorFree().
 */
LspCursor lspCursorAt(const char *text, int offset);

void lspCursorFree(LspCursor *cursor);

#endif
