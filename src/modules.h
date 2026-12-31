#ifndef kirby_modules_h
#define kirby_modules_h

#include <stdbool.h>

#include "ast.h"

/*
 * The pass over names. Each file declares its names in a module, and each use
 * of a top-level name gets the Decl it refers to. The text of a name is never
 * changed.
 *
 * A module is a file in the src folder of a project, or what the project file
 * gives a prefix to in "libs".
 */
typedef struct Module Module;

// True for a name that a project or a file can give a module: lower case
// letters, digits and `_`, and not a reserved word
bool moduleIsValidName(const char *name);

// True for names joined by "::", such as "logger" or "app::logger"
bool moduleIsValidPath(const char *path);

// The module with this path, which is added the first time
Module *moduleAt(const char *path);

// The module that a file of a project is, with the project's name first in
// `path`. A file has to have a `use` line for it to use its names.
Module *moduleOfFile(const char *path, const char *file);

// Says whether the file that is checked belongs to a project, and the project's
// name, or NULL when it has none
void modulesSetProject(bool exists, const char *name);

// The module of the program and of the files that have no prefix. Every file
// can use its names.
Module *moduleUnnamed(void);

typedef enum {
  NAMES_OK,
  // A name is undefined. The later checks can still run, so one run also shows
  // the type errors.
  NAMES_UNDEFINED,
  // A name is declared or used wrongly. The later checks are skipped.
  NAMES_INVALID,
} NamesResult;

// Declares the names of a file in `module`. Reports a name that can't be
// declared.
NamesResult modulesDeclare(Module *module, AstNode **ast, int count);

/*
 * Looks up the names a file of `module` uses, after every file that is checked
 * with it is declared. A name that the parser took for a variant can turn out
 * to be in a module, and its node is changed to match. Reports a name that
 * nothing declares. When more than one kind of problem is reported, the result
 * is the last one in `NamesResult`. `isSnippet` is for a line of the REPL,
 * which can repeat a `use`.
 */
NamesResult modulesResolve(Module *module, AstNode **ast, int count,
                           bool isSnippet);

// Whether `module` is `outer`, or a `module` block inside it. This is the code
// that can use the private fields and methods of `outer`. NULL stands for the
// module of the program.
bool moduleIsInside(const Module *module, const Module *outer);

// How many modules there are, and `use`d names in the program
typedef struct {
  int modules;
  int imports;
} SessionModules;

SessionModules modulesInSession(void);

// Forgets what was added since `before`, for a line of a session that has an
// error
void modulesForgetAfter(SessionModules before);

// Whether code in `module` can use what is private to `owner`: it is the same
// module, or a `module` block inside it
bool moduleSeesPrivate(const Module *module, const Module *owner);

// Whether the module is part of the standard library
bool moduleIsStandard(const Module *module);

// The file of a module, or its path when it is a block. NULL when it has
// neither. For errors.
const char *modulePlace(const Module *module);

// Forgets every module and what they declare
void modulesEnd(void);

#endif
