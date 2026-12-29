#ifndef kirby_lsp_cursor_h
#define kirby_lsp_cursor_h

#include "file_source.h"
#include "span.h"

// What can be written at the cursor
typedef enum {
  // Nothing to suggest, as in a comment, a string, a number or a new name
  CURSOR_NOTHING,
  // A field or method of the value before a `.`, or a static method of the type
  // before it
  CURSOR_MEMBER,
  // After `::`: a variant of the enum before it, or a name with that prefix
  CURSOR_VARIANT,
  // A name after a library prefix, as after `pricing::`
  CURSOR_NAME,
} CursorPlace;

// The names that fit a place, which can be joined with `|`
typedef enum {
  CURSOR_VALUES = 1,
  // Structs, enums and type aliases
  CURSOR_TYPES = 2,
  CURSOR_TRAITS = 4,
} CursorNames;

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
  // For CURSOR_MEMBER: the expression before the `.`
  Span receiver;
  // What is written before the word: for CURSOR_MEMBER the receiver when it is
  // one name, for CURSOR_VARIANT the name before the `::`, and for CURSOR_NAME
  // the prefix without its last `::`. NULL otherwise.
  char *before;
  // For CURSOR_VARIANT and CURSOR_NAME
  CursorNames names;
  // The name of the type that the impl around the cursor is for. It is empty
  // when there is none.
  Span implTarget;
} LspCursor;

/**
 * Finds the place of the byte `offset` in `text`, the open document of a file
 * of the project at `root`. Only the text is looked at, not the types. Free the
 * result with lspCursorFree().
 */
LspCursor lspCursorAt(const FileSource *fileSource, const char *root,
                      const char *text, int offset);

void lspCursorFree(LspCursor *cursor);

#endif
