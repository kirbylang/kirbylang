#ifndef kirby_lsp_references_h
#define kirby_lsp_references_h

#include <stdbool.h>

#include "check_program.h"
#include "lsp_text_range.h"
#include "source_error.h"

// How `Point { x }`, which names a field and a value at once, is written out
// when one of the two is renamed
typedef enum {
  NOT_SHORTHAND,
  // The field is the one asked about
  SHORTHAND_FIELD,
  // The variable, or other value, is the one asked about
  SHORTHAND_VALUE,
} LspShorthand;

// A place a name is written
typedef struct {
  // The file: a full path, when the checked path is one
  char *path;
  LspTextRange range;
  // The same place as bytes from the start of the file
  int start;
  int end;
  LspShorthand shorthand;
} LspReference;

// What the declarations of the name are
typedef struct {
  // Declared by the standard library, or built in. This includes a method that
  // implements a trait of theirs
  bool outside;
  // The `self` of a method
  bool self;
  // The `main` a program starts at
  bool main;
  // A function declared at the top level
  bool function;
  // A field or a method
  bool member;
  // A `use` line gave it another name with `as`
  bool alias;
} LspNameFacts;

typedef struct {
  // Sorted by file and then by place, with no repeats
  LspReference *items;
  int count;
  LspNameFacts facts;
  // Where the name at the position is written
  int askedStart;
  int askedEnd;
  // The files that were checked, the one asked about first
  char **checked;
  int checkedCount;
} LspReferences;

void lspReferencesFree(LspReferences *references);

// Told about each check a search makes
typedef struct {
  void (*read)(void *context, const char *path, const TypeInfo *info,
               int fileId, const SourceFileSet *files);
  void (*error)(const char *path, const SourceError *error, void *context);
  // The check could not be made
  void (*failed)(const char *path, const char *message, void *context);
  void *context;
} LspCheckObserver;

typedef struct {
  const FileSource *fileSource;
  const char *root;
  // The file asked about, its text and the position in it
  const char *path;
  const char *text;
  LspTextPosition position;
  bool includeDeclaration;
  // At `Point { x }`, asks about the variable alone
  bool preferValue;
  // Checks no other file of the project
  bool oneFile;
  // NULL to ignore what the checks find
  const LspCheckObserver *observer;
} LspReferenceQuery;

// Checks the file at `path` as a search does, and only tells `observer`
void lspObserveCheck(const FileSource *fileSource, const char *root,
                     const char *path, const LspCheckObserver *observer);

/**
 * Checks the file as lspHover() does, and finds every place that refers to what
 * is named at the position. The position can be on a declaration or a use, or
 * just after its last letter. A trait's method and the methods that implement
 * it count as one thing. With `includeDeclaration`, the declarations are listed
 * too.
 *
 * A name declared in a library, in the standard library or built in is also
 * looked for in the project's "bin" file, its examples and its last library.
 * Nothing in the standard library is listed. Returns false, and leaves
 * `references` alone, when there is no declared name at the position.
 */
bool lspReferences(const LspReferenceQuery *query, LspReferences *references);

#endif
