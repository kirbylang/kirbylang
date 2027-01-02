#ifndef kirby_modules_h
#define kirby_modules_h

#include <stdbool.h>

#include "ast.h"
#include "decl.h"
#include "strbuf.h"

/*
 * The pass over names. Each file declares its names in a module, and each use
 * of a top-level name gets the Decl it refers to. The text of a name is never
 * changed.
 *
 * A module is a file in the src folder of a project, a `module` block, or a
 * program.
 */
typedef struct Module Module;

// True for a name that a project or a file can give a module: lower case
// letters, digits and `_`, and not a reserved word
bool moduleIsValidName(const char *name);

// The module that a file of a project is, with the project's name first in
// `path`. A file has to have a `use` line for it to use its names.
Module *moduleOfFile(const char *path, const char *file);

// Says whether the file that is checked belongs to a project, and the project's
// name, or NULL when it has none
void modulesSetProject(bool exists, const char *name);

// The module of a program, which is in no other file's reach
Module *moduleOfProgram(void);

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

// Reports the private types in the interfaces of `pub` declarations that are
// reachable from further than the types are, after the names of every file that
// is checked together are looked up
NamesResult modulesCheckPrivateInPublic(void);

// Whether the code in `from` can use a declaration. True when either is NULL,
// which stands for one that is not known
bool moduleCanUse(const Module *from, const Decl *decl);

// Whether the code in `from` can call the methods of a trait without naming it:
// it declares the trait, has a `use` line for it, or the trait is in
// `std::prelude`. True when either is NULL, which is one that is not known
bool moduleHasTrait(const Module *from, const Decl *trait);

// Adds the path of `decl` for a `use` line of `from`, which is that of a
// `pub use` when `from` can't use the one where it is declared
void moduleWriteUsePath(const Module *from, const Decl *decl, StrBuf *out);

// Whether there is code that can use both declarations. NULL is one that every
// module can use
bool moduleCanUseBoth(const Decl *a, const Decl *b);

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

// Whether the module is part of the standard library
bool moduleIsStandard(const Module *module);

// The file of a module, or its path when it is a block. NULL when it has
// neither. For errors.
const char *modulePlace(const Module *module);

/*
 * For tools, after the names of every file are looked up.
 */

// The module that the byte `offset` of the file `fileId` is in, or NULL. `path`
// is the path of the file's module, or NULL.
const Module *moduleHolding(const char *path, int fileId, int offset);

// Such as `shop::cart`. NULL for the module of a program
const char *modulePath(const Module *module);

// Where the name of a `module` block is, or NULL for any other module
const Span *moduleBlockName(const Module *module);

// The file that a module is, or that its block is in. NULL when it has none
const char *moduleFile(const Module *module);

// What `name` means in `module`, which can be a path such as `cart::total`.
// NULL when it means nothing, or something that `module` can't use.
const Decl *moduleFindDecl(const Module *module, Namespace ns,
                           const char *name);

// The module that `path` means in `from`, or NULL. A `use` line writes the path
// in full.
const Module *moduleFind(const Module *from, const char *path, bool inUseLine);

// A name and what it means: a declaration or a module. Both are NULL for a
// project whose files are not loaded.
typedef struct {
  const char *name;
  const Decl *decl;
  const Module *module;
} ModuleName;

typedef void (*ModuleNameVisitor)(const ModuleName *name, void *context);

// Gives `visit` each name that `from` can use after `path::`, or alone when
// `path` is NULL. Of two with one name, the first hides the other. The names of
// parameters and local variables are not given.
void moduleForEachName(const Module *from, const char *path, bool inUseLine,
                       ModuleNameVisitor visit, void *context);

// Adds `text` to `out` with the full name of each type as `from` writes it. A
// name that `from` has no way to write is added as it is.
void moduleWriteTypes(const Module *from, const char *text, StrBuf *out);

// Forgets every module and what they declare
void modulesEnd(void);

#endif
