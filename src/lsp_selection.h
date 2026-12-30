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

typedef struct {
  LspByteRange *items;
  int count;
} LspByteRanges;

// The `impl` around a method
typedef struct {
  LspByteRange range;
  // The name of the type it is for, and that type as it is written, as in
  // `Shelf[Item]`
  LspByteRange targetName;
  LspByteRange target;
  bool isOfTrait;
} LspImpl;

// The statements that a selection covers, which could be the body of a function
// instead
typedef struct {
  // With the `;` that can follow a `}`
  LspByteRange range;
  // The value of the block, when it is selected, and else empty
  LspByteRange value;
  // They end where the body of the function does
  bool reachEnd;
  // They have a `return`, and leave the function on every path
  bool canReturn;
  bool alwaysReturn;
  // A `break` or `continue` leaves a loop that starts before them
  bool leaveLoop;
  // They are in a method, of `impl`
  bool areInMethod;
  LspImpl impl;
  // The function or lambda they are in, and its return type as it is written.
  // Empty when there is none.
  LspByteRange function;
  LspByteRange returnType;
  // The first statement of the function, method or top level declaration, or -1
  int firstStatement;
  // The names of the type parameters of that function
  LspByteRanges typeParameters;
  // The bodies of the loops around them
  LspByteRanges loops;
} LspStatements;

// Items in braces, such as the arms of a match
typedef struct {
  // The whole expression
  LspByteRange range;
  // Where the braces are
  int open;
  int close;
  // The first item and the last one, both empty when there are none
  LspByteRange first;
  LspByteRange last;
  // An item after the last one needs a comma between them
  bool lastNeedsComma;
} LspBraces;

typedef struct {
  LspBraces *items;
  int count;
} LspBracesList;

// A struct literal, such as `Order { cups: 2 }`
typedef struct {
  // Its items are the fields
  LspBraces braces;
  // The names of the type and of the fields that are written
  LspByteRange typeName;
  LspByteRanges fields;
  // The type that the `impl` around it is for, or empty
  LspByteRange implTarget;
} LspLiteral;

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
  // It is one or more whole statements of a block, and `statements` is filled
  // in
  bool isStatements;
  LspStatements statements;
  // The matches that hold the selection, from the outer to the inner
  LspBracesList matches;
  // The innermost struct literal that holds the selection
  bool isInLiteral;
  LspLiteral literal;
  // One step of the indentation around the selection. It is empty when the code
  // does not show it.
  LspByteRange indentStep;
  // Every lambda and local function of the file, and every name that is
  // assigned to
  LspByteRanges localFunctions;
  LspByteRanges assignedNames;
} LspSelection;

// Finds what `range` covers in `text`. The libraries are found from `root`.
// Free the result with lspSelectionFree().
LspSelection lspSelectionIn(const FileSource *fileSource, const char *root,
                            const char *text, LspTextRange range);

void lspSelectionFree(LspSelection *selection);

#endif
