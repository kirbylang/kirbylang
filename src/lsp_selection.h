#ifndef kirby_lsp_selection_h
#define kirby_lsp_selection_h

#include <stdbool.h>

#include "file_source.h"
#include "lsp_text_range.h"

// The part of a text from the byte `start` to `end`
typedef struct {
  int start;
  int end;
} LspByteRange;

// Code that a new statement can be written in front of
typedef struct {
  LspByteRange range;
  // It is not in a block, as a branch, a loop body, a match arm or a function
  // body can be. A statement in front of it needs braces around both.
  bool needsBraces;
  // Nothing uses its value. `range` then has the `;` after it, when it needs
  // braces and has one.
  bool isDiscarded;
} LspStatement;

// What the expression is, to name a variable after. A range is empty when the
// expression is not that.
typedef struct {
  // For an argument of a call: the name of what is called, such as the `add` of
  // `order.add(2)`, the name in front of it, and the argument's position
  LspByteRange argumentOf;
  LspByteRange argumentObject;
  int argument;
  // For a call: the name of what is called
  LspByteRange called;
  // For a field that is read: its name
  LspByteRange field;
} LspNameSources;

// What an editor's selection covers, without the blanks at its ends
typedef struct {
  LspByteRange range;
  // It is one whole expression, which could be the value of a variable instead
  bool isExpression;
  // The expression is also the name of a field, as in `Order { cups }`
  bool isShorthand;
  LspNameSources names;
  // The statement or the top level declaration that holds the expression
  LspStatement statement;
  // The function, method or top level declaration that holds the expression
  LspByteRange declaration;
} LspSelection;

// Finds what `range` covers in `text`. The libraries are found from `root`.
LspSelection lspSelectionIn(const FileSource *fileSource, const char *root,
                            const char *text, LspTextRange range);

#endif
