#ifndef kirby_namespaces_h
#define kirby_namespaces_h

#include <stdbool.h>

#include "ast.h"
#include "token_stream.h"

/*
 * Prefixes for the files in a project's "libs". A name declared by a file with
 * the prefix "logger" is "logger::name" everywhere, and a path such as
 * `logger::name` is read as that one identifier.
 */

// True for names joined by "::", such as "logger" or "app::logger"
bool namespacesIsValidPrefix(const char *prefix);

// Registers a prefix. `prefix` must outlive every source read after this.
void namespacesAdd(const char *prefix);

// Joins each registered prefix and the name after it into one identifier token
void namespacesJoinPaths(TokenStream *tokens);

// Records what a library file declares, before any file is loaded, so using a
// name before its file has loaded can be reported. `prefix` can be NULL.
void namespacesExpect(AstNode **ast, int count, const char *prefix);

typedef enum {
  NAMES_OK,
  // A name is undefined. The later checks can still run, so one run also shows
  // the type errors.
  NAMES_UNDEFINED,
  // A name is declared or used wrongly. The later checks are skipped.
  NAMES_INVALID,
} NamesResult;

/*
 * Gives the names a file declares under `prefix` their full names, and rewrites
 * the file's references to the prefix's names to match. `prefix` is NULL for a
 * file with no prefix. Reports a name that can't be declared, the use of a
 * name from a later file, and a name that nothing declares. When more than one
 * kind is reported, the result is the last one in `NamesResult`.
 */
NamesResult namespacesApply(AstNode **ast, int count, const char *prefix);

// Forgets the registered prefixes and the names declared under them
void namespacesEnd(void);

#endif
