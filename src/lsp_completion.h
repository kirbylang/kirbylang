#ifndef kirby_lsp_completion_h
#define kirby_lsp_completion_h

#include "file_source.h"
#include "lsp_text_range.h"

// What a suggestion is, with the numbers the protocol gives them
typedef enum {
  LSP_COMPLETION_METHOD = 2,
  LSP_COMPLETION_FUNCTION = 3,
  LSP_COMPLETION_FIELD = 5,
  LSP_COMPLETION_VARIABLE = 6,
  // A trait
  LSP_COMPLETION_INTERFACE = 8,
  // A module, or the next part of a longer path
  LSP_COMPLETION_MODULE = 9,
  LSP_COMPLETION_ENUM = 13,
  LSP_COMPLETION_KEYWORD = 14,
  LSP_COMPLETION_ENUM_MEMBER = 20,
  // A struct, a type alias or a built-in type
  LSP_COMPLETION_STRUCT = 22,
  LSP_COMPLETION_TYPE_PARAMETER = 25,
} LspCompletionKind;

typedef struct {
  char *label;
  LspCompletionKind kind;
  // Its type, or for a name that is not a value its declaration, as a hover
  // writes them. A variant has its values, such as `Round(f64)`. NULL for a
  // keyword.
  char *detail;
  // hoverDocFor() has a text for the label
  bool isDescribed;
  // A function or a method, and whether it takes arguments
  bool isFunction;
  bool takesArguments;
} LspCompletion;

typedef struct {
  LspCompletion *items;
  int count;
  int capacity;
  // The part of the word at the cursor that is before the cursor, and the whole
  // word. A suggestion can replace either.
  LspTextRange typed;
  LspTextRange word;
  // A `(` follows the word, so a function's parentheses are there already
  bool isCalled;
} LspCompletions;

/**
 * Lists every name that can be written at `position` of the open document
 * `text` of the file at `path`. The word at the cursor does not filter the
 * list. Files are read through `fileSource`, and the project is the one in
 * `root`. Free the result with lspCompletionsFree().
 */
LspCompletions lspComplete(const FileSource *fileSource, const char *root,
                           const char *path, const char *text,
                           LspTextPosition position);

void lspCompletionsFree(LspCompletions *completions);

#endif
