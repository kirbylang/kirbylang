#include <ctype.h>
#include <limits.h>
#include <stdarg.h>
#include <stdio.h>
#include <string.h>

#include "common.h"
#include "decl.h"
#include "lexer.h"
#include "modules.h"
#include "native.h"
#include "strbuf.h"
#include "typecheck.h"

typedef struct {
  Token *items;
  int count;
  int capacity;
} Tokens;

typedef struct Import Import;

// What a name refers to in one namespace: a declaration or a module. Both are
// NULL when it refers to nothing
typedef struct {
  Decl *decl;
  Module *module;
  // The import that brings it in, or NULL when it is defined where it was found
  const Import *import;
  Visibility vis;
} Binding;

// What an import gets in one namespace
typedef struct {
  // Whether it is known. It can be known to be nothing
  bool isReady;
  Binding binding;
} PendingBinding;

// One name of a `use` line: `source` in `use modulePath::source as target;`
struct Import {
  Module *parentModule;
  Visibility vis;
  // These two are only valid until it is resolved
  Token modulePath;
  Token source;
  char *target;
  // What `source` refers to in the module at `modulePath`. The `import` of each
  // is the next step on the way to the definition
  PendingBinding sourceBindings[NS_COUNT];
};

struct Module {
  // The module that comes before it in its path, or NULL
  Module *parent;
  // `shop::cart`. NULL for the module of a program
  char *path;
  // What it declares
  Decl **decls;
  int declCount;
  int declCapacity;
  Import **imports;
  int importCount;
  int importCapacity;
  // The project's file it is, or NULL for a folder without one
  char *file;
  // Whether it is a `module` block in its parent
  bool isBlock;
  // Declared by a line of a session that had an error, so nothing can name it.
  // It is kept, as types can still refer to it
  bool isForgotten;
  // All of the block, and its name
  Span span;
  Span nameSpan;
  // Whether a block is marked `pub`. Every file can be used
  bool isPublic;
  EffectiveVisibility effectiveVis;
  // Whether a search for its path was here
  bool isVisited;
};

// Whether something was declared since resolveNewNames()
static bool hasNewNames;

// Every module of the session
static struct {
  Module **items;
  int count;
  int capacity;
} modules;

// The project of the file that is being checked
static struct {
  bool exists;
  char *name; // NULL when it has none
} project;

// The imports that are not resolved yet
static struct {
  Import **items;
  int count;
  int capacity;
} indeterminateImports;

// A type in the interface of a `pub` declaration, such as what a function
// returns
typedef struct {
  const Decl *item;
  Decl *type;
  // Where the type is written
  Token at;
} InterfaceType;

// Those of the files that are checked together
static struct {
  InterfaceType *items;
  int count;
  int capacity;
} interfaceTypes;

typedef struct {
  Module *module;
  // The generic parameters in scope
  Tokens typeLocals;
  // The variables and parameters in scope
  Tokens valueLocals;
  NamesResult result;
  // Inside a misplaced statement, whose names may be locals of a body
  int unnamed;
  // Whether the session can have run the same `use` line before
  bool isSnippet;
  // The declaration that is being declared is marked `pub`
  bool isPublic;
  // The `pub` declaration whose signature is being walked, or NULL
  const Decl *exposedBy;
} Walker;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fprintf(stderr, "Not enough memory to check the names of a file.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

static void *grow(void *items, int *capacity, size_t itemSize) {
  *capacity = *capacity == 0 ? 8 : *capacity * 2;
  return checkAllocated(realloc(items, itemSize * (size_t)*capacity));
}

static void addToken(Tokens *tokens, Token token) {
  if (tokens->count == tokens->capacity) {
    tokens->items = grow(tokens->items, &tokens->capacity, sizeof(Token));
  }

  tokens->items[tokens->count++] = token;
}

static bool containsToken(const Tokens *tokens, const Token *token) {
  for (int i = tokens->count - 1; i >= 0; i--) {
    if (tokensEqual(&tokens->items[i], token))
      return true;
  }

  return false;
}

bool moduleIsValidName(const char *name) {
  if (name[0] < 'a' || name[0] > 'z')
    return false;

  for (const char *c = name; *c != '\0'; c++) {
    if (!(*c >= 'a' && *c <= 'z') && !(*c >= '0' && *c <= '9') && *c != '_')
      return false;
  }

  TokenStream tokens = lex(name);
  bool isReserved = tokens.tokens[0].type != TOKEN_IDENTIFIER;
  tsFree(&tokens);
  return !isReserved;
}

static bool pathIs(const Module *module, const char *chars, size_t length) {
  return module->path != NULL && strlen(module->path) == length &&
         memcmp(module->path, chars, length) == 0;
}

static Module *findModule(const char *path, size_t length) {
  for (int i = 0; i < modules.count; i++) {
    if (pathIs(modules.items[i], path, length))
      return modules.items[i];
  }

  return NULL;
}

static const Visibility PUBLIC = {.kind = VISIBILITY_PUBLIC};

static Visibility restrictedTo(const Module *module) {
  return (Visibility){.kind = VISIBILITY_RESTRICTED, .module = module};
}

static Module *addModule(Module *parent, const char *path, size_t length) {
  Module *module = checkAllocated(calloc(1, sizeof(Module)));

  if (path != NULL) {
    module->path = checkAllocated(calloc(length + 1, 1));
    memcpy(module->path, path, length);
  }

  module->parent = parent;
  // Private until computeEffectiveVisibilities() finds who else can use it
  module->effectiveVis.reexported =
      restrictedTo(parent != NULL ? parent : module);
  module->effectiveVis.reachable = module->effectiveVis.reexported;

  if (modules.count == modules.capacity)
    modules.items = grow(modules.items, &modules.capacity, sizeof(Module *));

  modules.items[modules.count++] = module;
  return module;
}

static char *copyOf(const char *chars, size_t length) {
  char *copy = checkAllocated(malloc(length + 1));

  memcpy(copy, chars, length);
  copy[length] = '\0';
  return copy;
}

Module *moduleOfProgram(void) {
  for (int i = 0; i < modules.count; i++) {
    if (modules.items[i]->path == NULL)
      return modules.items[i];
  }

  return addModule(NULL, NULL, 0);
}

// The module with this path, which is added the first time
static Module *moduleAt(const char *path) {
  Module *module = NULL;

  // One part of the path at a time: `shop`, then `shop::cart`
  for (const char *end = path; end != NULL;) {
    end = strstr(end, "::");
    size_t length = end != NULL ? (size_t)(end - path) : strlen(path);
    Module *next = findModule(path, length);

    module = next != NULL ? next : addModule(module, path, length);

    if (end != NULL)
      end += strlen("::");
  }

  return module;
}

#define STANDARD "std"
#define PRELUDE "std::prelude"

// The names every file has without a `use` line. They are declared in the
// modules of the standard library.
static const char *const PRELUDE_NAMES[] = {
    "Option", "Result", "Display", "Default", "Eq",  "Ord",
    "Add",    "Sub",    "Mul",     "Div",     "Mod", "Neg",
};

static bool isPreludeName(const Token *name) {
  for (size_t i = 0; i < sizeof PRELUDE_NAMES / sizeof PRELUDE_NAMES[0]; i++) {
    if (tokenTextEquals(name, PRELUDE_NAMES[i]))
      return true;
  }

  return false;
}

bool moduleIsStandard(const Module *module) {
  while (module->parent != NULL)
    module = module->parent;

  return module->path != NULL && strcmp(module->path, STANDARD) == 0;
}

Module *moduleOfFile(const char *path, const char *file) {
  Module *module = moduleAt(path);

  if (module->file == NULL)
    module->file = copyOf(file, strlen(file));

  return module;
}

void modulesSetProject(bool exists, const char *name) {
  free(project.name);
  project.exists = exists;
  project.name = name != NULL ? copyOf(name, strlen(name)) : NULL;
}

static bool isBlank(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

// Splits `shop::cart::total` into `shop::cart` and `total`. False for a name
// without a `::`
static bool splitPath(const Token *path, Token *before, Token *last) {
  for (int i = path->length - 2; i > 0; i--) {
    if (path->start[i] != ':' || path->start[i + 1] != ':')
      continue;

    *before = *path;
    before->length = i;

    while (before->length > 0 && isBlank(before->start[before->length - 1]))
      before->length--;

    *last = *path;
    last->start += i + 2;
    last->length -= i + 2;

    while (last->length > 0 && isBlank(last->start[0])) {
      last->start++;
      last->length--;
    }

    for (const char *c = path->start; c < last->start; c++) {
      last->column = *c == '\n' ? 0 : last->column + 1;
      last->line += *c == '\n';
    }

    return true;
  }

  return false;
}

static bool startsRelative(const Token *path) {
  Token first = *path;
  Token before;
  Token last;

  while (splitPath(&first, &before, &last))
    first = before;

  return tokenTextEquals(&first, "self") || tokenTextEquals(&first, "super");
}

static Module *childNamed(Module *parent, const Token *name) {
  for (int i = 0; i < modules.count; i++) {
    Module *module = modules.items[i];

    if (module->path == NULL || module->parent != parent || module->isForgotten)
      continue;

    // The module of a program has no path
    size_t skipped =
        parent != NULL && parent->path != NULL ? strlen(parent->path) + 2 : 0;

    if (strlen(module->path + skipped) == (size_t)name->length &&
        memcmp(module->path + skipped, name->start, (size_t)name->length) == 0)
      return module;
  }

  return NULL;
}

// The module around the block `name` goes up to with each `super`
static Module *moduleAround(Module *module) {
  return module->isBlock ? module->parent : NULL;
}

// Whether `module` is `outer`, or a block somewhere inside it
static bool isInside(const Module *module, const Module *outer) {
  while (module != outer && module->isBlock)
    module = module->parent;

  return module == outer;
}

static bool isAccessibleFrom(Visibility vis, const Module *from) {
  return vis.kind == VISIBILITY_PUBLIC || isInside(from, vis.module);
}

static bool isGreaterThan(Visibility a, Visibility b) {
  return b.kind == VISIBILITY_RESTRICTED && isAccessibleFrom(a, b.module) &&
         (a.kind == VISIBILITY_PUBLIC || a.module != b.module);
}

static Visibility minVis(Visibility a, Visibility b) {
  return isGreaterThan(a, b) ? b : a;
}

// The visibility that a declaration is marked with
static Visibility nominalVis(const Decl *decl) {
  return decl->isPublic ? PUBLIC : restrictedTo(decl->module);
}

const char *modulePlace(const Module *module) {
  return module->file != NULL ? module->file : module->path;
}

static bool canUse(const Walker *w, const Decl *decl) {
  return isAccessibleFrom(nominalVis(decl), w->module);
}

// The block around `module`, or `module` itself, that this file can't use, or
// NULL
static const Module *hiddenModule(const Walker *w, const Module *module) {
  for (; module->isBlock; module = module->parent) {
    if (!module->isPublic && !isInside(w->module, module->parent))
      return module;
  }

  return NULL;
}

static bool isNamed(const Import *import, const Token *name) {
  return strlen(import->target) == (size_t)name->length &&
         memcmp(import->target, name->start, (size_t)name->length) == 0;
}

static const char *nameOf(const Decl *decl) {
  return decl->fullName + decl->fullLength - decl->nameLength;
}

static Decl *declIn(const Module *module, Namespace ns, const Token *name) {
  for (int i = 0; i < module->declCount; i++) {
    Decl *decl = module->decls[i];

    if (decl->ns == ns && decl->nameLength == name->length &&
        memcmp(nameOf(decl), name->start, (size_t)name->length) == 0)
      return decl;
  }

  return NULL;
}

static bool isFound(Binding binding) {
  return binding.decl != NULL || binding.module != NULL;
}

// What an import adds to its own module. It is no more visible than what it
// imports
static Binding importBinding(const Import *import, Namespace ns) {
  Binding binding = import->sourceBindings[ns].binding;

  binding.import = import;
  binding.vis = minVis(binding.vis, import->vis);
  return binding;
}

// Whether an import found something, or something that other modules can use
static bool hasBinding(const Import *import, bool onlyPublic) {
  for (int ns = 0; ns < NS_COUNT; ns++) {
    Binding binding = import->sourceBindings[ns].binding;

    if (isFound(binding) &&
        (!onlyPublic || binding.vis.kind == VISIBILITY_PUBLIC))
      return true;
  }

  return false;
}

static bool isReexport(const Import *import) {
  return import->vis.kind == VISIBILITY_PUBLIC;
}

// What `name` refers to after the path of `module`: a definition, or a `pub
// use`. `module` is NULL for the start of a path.
static Binding resolveNameInModule(Module *module, Namespace ns,
                                   const Token *name) {
  Module *child = ns == NS_TYPE ? childNamed(module, name) : NULL;

  if (child != NULL)
    return (Binding){.module = child,
                     .vis = child->isBlock && !child->isPublic
                                ? restrictedTo(module)
                                : PUBLIC};

  if (module == NULL)
    return (Binding){0};

  Decl *decl = declIn(module, ns, name);

  if (decl != NULL)
    return (Binding){.decl = decl, .vis = nominalVis(decl)};

  for (int i = 0; i < module->importCount; i++) {
    Binding binding = importBinding(module->imports[i], ns);

    if (binding.vis.kind == VISIBILITY_PUBLIC && isFound(binding) &&
        isNamed(module->imports[i], name))
      return binding;
  }

  return (Binding){0};
}

// Whether an import of `module` can still add `name`
static bool importCanDefineName(const Module *module, Namespace ns,
                                const Token *name) {
  for (int i = 0; i < module->importCount; i++) {
    const Import *import = module->imports[i];

    if (isReexport(import) && !import->sourceBindings[ns].isReady &&
        isNamed(import, name))
      return true;
  }

  return false;
}

// The module called `name` after the path of `parent`, or NULL. `inaccessible`,
// unless it is NULL or set, gets the module if this file can't use it.
static Module *resolveSegment(const Walker *w, Module *parent,
                              const Token *name, const Module **inaccessible) {
  Binding binding = resolveNameInModule(parent, NS_TYPE, name);

  if (binding.module != NULL && inaccessible != NULL && *inaccessible == NULL &&
      !isAccessibleFrom(binding.vis, w->module))
    *inaccessible = binding.module;

  return binding.module;
}

// The module that `path` names in the source, or NULL. A path starts with a
// name from a `use` line. `inaccessible` is as in resolveSegment().
static Module *moduleWritten(Walker *w, const Token *path,
                             const Module **inaccessible) {
  Token before;
  Token last;

  if (!splitPath(path, &before, &last)) {
    if (tokenTextEquals(path, "self"))
      return w->module;

    if (tokenTextEquals(path, "super"))
      return moduleAround(w->module);

    Module *block = childNamed(w->module, path);

    if (block != NULL && block->isBlock)
      return block;

    for (int i = 0; i < w->module->importCount; i++) {
      const Import *import = w->module->imports[i];
      Module *module = import->sourceBindings[NS_TYPE].binding.module;

      if (module != NULL && isNamed(import, path))
        return module;
    }

    return NULL;
  }

  Module *parent = moduleWritten(w, &before, inaccessible);

  if (parent == NULL)
    return NULL;

  if (tokenTextEquals(&last, "super"))
    return moduleAround(parent);

  return resolveSegment(w, parent, &last, inaccessible);
}

// The module that a path of a `use` line names, or NULL. `inaccessible` is as
// in resolveSegment().
static Module *resolveUsePath(Walker *w, const Token *path,
                              const Module **inaccessible) {
  Token before;
  Token last;

  if (startsRelative(path))
    return moduleWritten(w, path, inaccessible);

  if (!splitPath(path, &before, &last))
    return childNamed(NULL, path);

  Module *parent = resolveUsePath(w, &before, inaccessible);
  return parent != NULL ? resolveSegment(w, parent, &last, inaccessible) : NULL;
}

// Whether an import that is not resolved yet can still add a part of `path`
static bool isPathIndeterminate(Walker *w, const Token *path) {
  Token before;
  Token last;

  if (resolveUsePath(w, path, NULL) != NULL || !splitPath(path, &before, &last))
    return false;

  const Module *parent = resolveUsePath(w, &before, NULL);

  return parent != NULL ? importCanDefineName(parent, NS_TYPE, &last)
                        : isPathIndeterminate(w, &before);
}

// Looks up what an import names, with what is known of the others. Returns in
// how many namespaces that is still indeterminate
static int resolveImport(Import *import) {
  Walker w = {.module = import->parentModule};
  const Module *inaccessible = NULL;
  Module *module = NULL;
  int indeterminateCount = 0;

  if (import->modulePath.length > 0) {
    module = resolveUsePath(&w, &import->modulePath, &inaccessible);

    if (module == NULL && isPathIndeterminate(&w, &import->modulePath))
      return NS_COUNT;
  }

  bool isFailed =
      import->modulePath.length > 0 && (module == NULL || inaccessible != NULL);

  for (int ns = 0; ns < NS_COUNT; ns++) {
    PendingBinding *source = &import->sourceBindings[ns];

    if (source->isReady)
      continue;

    Binding binding = {0};

    if (!isFailed)
      binding = resolveNameInModule(module, (Namespace)ns, &import->source);

    if (!isFound(binding) && !isFailed && module != NULL &&
        importCanDefineName(module, (Namespace)ns, &import->source)) {
      indeterminateCount++;
      continue;
    }

    source->isReady = true;

    if (isFound(binding) && isAccessibleFrom(binding.vis, import->parentModule))
      source->binding = binding;
  }

  return indeterminateCount;
}

// Resolves every import that is new. One can name what another brings in, in
// any order, so this goes over those that are left until a pass gets no
// further. What is still indeterminate then only leads to other imports.
static void resolveImports(void) {
  int previousCount = INT_MAX;
  int indeterminateCount = indeterminateImports.count * NS_COUNT;

  while (indeterminateCount < previousCount) {
    int left = 0;

    previousCount = indeterminateCount;
    indeterminateCount = 0;

    for (int i = 0; i < indeterminateImports.count; i++) {
      Import *import = indeterminateImports.items[i];
      int count = resolveImport(import);

      indeterminateCount += count;

      if (count > 0)
        indeterminateImports.items[left++] = import;
    }

    indeterminateImports.count = left;
  }

  free(indeterminateImports.items);
  indeterminateImports.items = NULL;
  indeterminateImports.count = 0;
  indeterminateImports.capacity = 0;
}

// The `pub use` of `name` in `module`, when it gives other modules nothing.
// Otherwise NULL
static const Import *failedReexport(const Module *module, const Token *name) {
  const Import *failed = NULL;

  for (int i = 0; i < module->importCount; i++) {
    const Import *import = module->imports[i];

    if (!isReexport(import) || !isNamed(import, name))
      continue;

    if (hasBinding(import, /*onlyPublic=*/true))
      return NULL;

    if (failed == NULL)
      failed = import;
  }

  return failed;
}

static bool isIndeterminate(const Import *import) {
  for (int ns = 0; ns < NS_COUNT; ns++) {
    if (!import->sourceBindings[ns].isReady)
      return true;
  }

  return false;
}

// What `name`, written without a `::`, means where it is not a local
static Decl *lookUp(Walker *w, Namespace ns, const Token *name) {
  Decl *decl = declIn(w->module, ns, name);

  for (int i = 0; decl == NULL && i < w->module->importCount; i++) {
    const Import *import = w->module->imports[i];

    if (isNamed(import, name))
      decl = import->sourceBindings[ns].binding.decl;
  }

  Module *prelude = findModule(PRELUDE, strlen(PRELUDE));

  if (decl == NULL && prelude != NULL)
    decl = declIn(prelude, ns, name);

  return decl;
}

static bool isTypeInScope(Walker *w, const Token *name) {
  TypeEnv *env = typchkSessionEnv();

  return containsToken(&w->typeLocals, name) ||
         lookUp(w, NS_TYPE, name) != NULL ||
         typchkTypeEnvLookupDeclared(env, *name) != NULL;
}

// The error is about the line and not about a use of a name, so the names it
// would bring in are not reported as missing as well
static void reportUse(Walker *w, const Token *name, const char *format, ...) {
  char message[512];
  va_list args;

  va_start(args, format);
  vsnprintf(message, sizeof message, format, args);
  va_end(args);
  typchkErrorAtToken((Token *)name, message);
  w->result = NAMES_INVALID;
}

// Whether a path is written in full, which only a `use` line can do
static bool startsWithProject(const Token *path) {
  Token first = *path;
  Token before;
  Token last;

  while (splitPath(&first, &before, &last))
    first = before;

  return tokenTextEquals(&first, STANDARD) ||
         (project.name != NULL && tokenTextEquals(&first, project.name));
}

// Reports a path that means nothing. The later checks can still run: they say
// nothing about a type with no name, and nothing more about a value.
static void reportPath(Walker *w, Namespace ns, Token *name, const char *format,
                       const Token *before, const Token *last) {
  typchkErrorAtTokenFmt(name, format, before->length, before->start,
                        last->length, last->start);

  if (w->result == NAMES_OK)
    w->result = NAMES_UNDEFINED;

  if (ns == NS_TYPE)
    name->length = 0;
}

static void reportPrivate(Walker *w, const Token *at, const char *name,
                          int length, const Module *owner) {
  if (owner->file != NULL)
    typchkErrorAtTokenFmt((Token *)at, "'%.*s' is private to %s.", length, name,
                          owner->file);
  else if (owner->path != NULL)
    typchkErrorAtTokenFmt((Token *)at, "'%.*s' is private to the module '%s'.",
                          length, name, owner->path);
  else
    typchkErrorAtTokenFmt((Token *)at, "'%.*s' is private to its file.", length,
                          name);

  if (w->result == NAMES_OK)
    w->result = NAMES_UNDEFINED;
}

// The part of a module's path or a declaration's full name that is its own
static const char *ownName(const char *path) {
  const char *own = path;

  for (const char *c = path; *c != '\0'; c++) {
    if (c[0] == ':' && c[1] == ':')
      own = c + 2;
  }

  return own;
}

// Reports `inaccessible`, a module that this file can't use, or else `decl`
// when it can't use that. Both can be NULL. Returns true if there is one
static bool reportIfHidden(Walker *w, const Token *at,
                           const Module *inaccessible, const Decl *decl) {
  if (inaccessible != NULL) {
    const char *own = ownName(inaccessible->path);
    reportPrivate(w, at, own, (int)strlen(own), inaccessible->parent);
    return true;
  }

  if (decl != NULL && !canUse(w, decl)) {
    const char *own = nameOf(decl);
    reportPrivate(w, at, own, (int)strlen(own), decl->module);
    return true;
  }

  return false;
}

// Reports a `super` that goes up past the top of the file, and returns true if
// there is one
static bool hasBadSuper(Walker *w, const Token *path) {
  Token part = *path;
  Token before;
  Token last;
  Token supers[64];
  int count = 0;

  while (splitPath(&part, &before, &last)) {
    if (count < 64)
      supers[count++] = last;

    part = before;
  }

  Module *module = w->module;

  if (tokenTextEquals(&part, "self") && count > 0)
    part = supers[--count];

  while (tokenTextEquals(&part, "super")) {
    if (!module->isBlock) {
      typchkErrorAtToken(&part,
                         w->module->isBlock
                             ? "This 'super' goes up past the top of the file."
                             : "'super' can only be used in a 'module' block.");

      if (w->result == NAMES_OK)
        w->result = NAMES_UNDEFINED;

      return true;
    }

    module = module->parent;

    if (count == 0)
      break;

    part = supers[--count];
  }

  return false;
}

// Reports a name that only a module around this one has, and returns true if
// there is one
static bool reportOuterName(Walker *w, Namespace ns, Token *name) {
  StrBuf path;
  bool found = false;

  sb_init(&path);

  for (Module *module = moduleAround(w->module); !found && module != NULL;
       module = moduleAround(module)) {
    sb_append(&path, "super::");
    found = resolveNameInModule(module, ns, name).decl != NULL ||
            (ns == NS_VALUE &&
             resolveNameInModule(module, NS_TYPE, name).decl != NULL);
  }

  if (found) {
    sb_append_bytes(&path, name->start, (size_t)name->length);
    Token text = tokenFromCString(path.data);
    reportPath(w, ns, name,
               "'%.*s' is in a module around this one. Write '%.*s'.", name,
               &text);
  }

  sb_free(&path);
  return found;
}

// Whether `name` is a `pub use` of `module` that failed. That is reported at
// its line, so a use of the name is not
static bool isFailedReexport(Walker *w, const Module *module,
                             const Token *name) {
  if (failedReexport(module, name) == NULL)
    return false;

  if (w->result == NAMES_OK)
    w->result = NAMES_UNDEFINED;

  return true;
}

static bool appendVisibleModulePath(StrBuf *out, const Walker *w,
                                    Module *module, bool inUseLine);
static bool appendVisibleDeclPath(StrBuf *out, const Walker *w,
                                  const Decl *decl, bool inUseLine);

// The import of `module` called `name` when it is private to `module` and this
// file is somewhere else. Otherwise NULL
static const Import *privateImportIn(const Walker *w, const Module *module,
                                     const Token *name) {
  for (int i = 0; i < module->importCount; i++) {
    const Import *import = module->imports[i];

    if (!isReexport(import) && isNamed(import, name))
      return isAccessibleFrom(import->vis, w->module) ? NULL : import;
  }

  return NULL;
}

static const Decl *declOfImport(const Import *import) {
  const Decl *value = import->sourceBindings[NS_VALUE].binding.decl;

  return value != NULL ? value : import->sourceBindings[NS_TYPE].binding.decl;
}

// Reports a name that `module` has from a `use` line of its own, with the line
// that this file can write in its place
static void reportPrivateImport(Walker *w, const Token *at,
                                const Module *module, const Import *import) {
  if (w->result == NAMES_OK)
    w->result = NAMES_UNDEFINED;

  const Decl *decl = declOfImport(import);
  Module *imported = import->sourceBindings[NS_TYPE].binding.module;
  StrBuf message;

  sb_init(&message);
  sb_appendf(&message, "'%s' is private to ", import->target);

  if (module->file == NULL && module->path != NULL)
    sb_appendf(&message, "the module '%s'", module->path);
  else
    sb_append(&message, module->file != NULL ? module->file : "its file");

  sb_append(&message, ", which has it from a 'use' line.");

  StrBuf path;
  sb_init(&path);

  if ((decl != NULL &&
       appendVisibleDeclPath(&path, w, decl, /*inUseLine=*/true)) ||
      (imported != NULL &&
       appendVisibleModulePath(&path, w, imported, /*inUseLine=*/true)))
    sb_appendf(&message, " Write 'use %s;' instead.", path.data);

  sb_free(&path);

  typchkErrorAtToken((Token *)at, message.data);
  sb_free(&message);
}

// Reports the first segment of `path` that is a private import, at `at`, and
// returns true if there is one
static bool reportPrivateSegment(Walker *w, const Token *at,
                                 const Token *path) {
  Token before;
  Token last;

  if (!splitPath(path, &before, &last))
    return false;

  const Module *parent = moduleWritten(w, &before, NULL);

  if (parent == NULL)
    return reportPrivateSegment(w, at, &before);

  const Import *import = privateImportIn(w, parent, &last);

  if (import != NULL)
    reportPrivateImport(w, at, parent, import);

  return import != NULL;
}

// Finds what the path `name` means, or reports why it means nothing
static void usePath(Walker *w, Namespace ns, Token *name) {
  Token before;
  Token last;

  splitPath(name, &before, &last);

  // The name after the last `::` is missing, which the parser reported
  if (last.length == 0) {
    name->length = 0;
    return;
  }

  if (hasBadSuper(w, name)) {
    if (ns == NS_TYPE)
      name->length = 0;

    return;
  }

  const Module *inaccessible = NULL;
  Module *module = moduleWritten(w, &before, &inaccessible);

  if (module == NULL && reportPrivateSegment(w, name, &before)) {
    if (ns == NS_TYPE)
      name->length = 0;

    return;
  }

  if (module == NULL) {
    const char *format = "Unknown module '%.*s'.";

    if (isTypeInScope(w, &before))
      format = "'%.*s' is a type, not a module.";
    else if (startsWithProject(&before))
      format = "Add 'use %.*s;' at the top of the file to use '%.*s'.";

    reportPath(w, ns, name, format, &before, &last);
    return;
  }

  name->decl = resolveNameInModule(module, ns, &last).decl;

  // A value position can also name a type, as in `shop::Cart.new()`
  if (name->decl == NULL && ns == NS_VALUE)
    name->decl = resolveNameInModule(module, NS_TYPE, &last).decl;

  if (name->decl != NULL) {
    reportIfHidden(w, name, inaccessible, name->decl);
    return;
  }

  const Import *import = privateImportIn(w, module, &last);

  if (import != NULL) {
    reportPrivateImport(w, name, module, import);
    name->decl = ns == NS_TYPE ? import->sourceBindings[NS_TYPE].binding.decl
                               : declOfImport(import);
  }

  if (import != NULL || isFailedReexport(w, module, &last)) {
    if (ns == NS_TYPE && name->decl == NULL)
      name->length = 0;

    return;
  }

  reportPath(w, ns, name,
             module->path != NULL ? "Module '%.*s' has no '%.*s'."
                                  : "The file has no '%.*s'.",
             module->path != NULL ? &before : &last, &last);
}

// Whether `owner`, before a `::`, is a module that has no `use` line
static bool isMissingUse(Walker *w, const Token *owner) {
  Token before;
  Token last;

  if (splitPath(owner, &before, &last))
    return startsWithProject(owner) && moduleWritten(w, &before, NULL) == NULL;

  // `super` alone is a module that is not there
  return tokenTextEquals(owner, "super") ||
         (startsWithProject(owner) && !isTypeInScope(w, owner));
}

static bool isPath(const Token *name) {
  Token before;
  Token last;
  return splitPath(name, &before, &last);
}

// Whether what comes before the last `::` of a name is a module, so that the
// name is not a variant
static bool isModule(Walker *w, const Token *owner) {
  Token before;
  Token last;

  if (!splitPath(owner, &before, &last)) {
    if (containsToken(&w->typeLocals, owner) ||
        lookUp(w, NS_TYPE, owner) != NULL)
      return false;
  } else {
    Module *parent = moduleWritten(w, &before, NULL);

    if (parent != NULL &&
        resolveNameInModule(parent, NS_TYPE, &last).decl != NULL)
      return false;
  }

  return moduleWritten(w, owner, NULL) != NULL;
}

static bool isNative(const Token *name) {
  for (int i = 0; i < nativeDefinitionCount; i++) {
    if (tokenTextEquals(name, nativeDefinitions[i].name))
      return true;
  }

  return false;
}

// True if `name` is a native, or the standard library declares it
static bool isStandard(Token *name) {
  TypeEnv *env = typchkSessionEnv();

  return isNative(name) || typchkTypeEnvLookupFunction(env, *name) != NULL ||
         typchkTypeEnvLookupDeclared(env, *name) != NULL ||
         typchkTypeEnvLookupTrait(env, *name) != NULL ||
         typchkTypeEnvLookupAlias(env, *name) != NULL;
}

// True for a name that a type is known by where a value is read
static bool isTypeName(const Token *name) {
  return typchkIsBuiltinTypeName(name) || tokenTextEquals(name, "Self");
}

static bool isTypeNameVariable(const AstNode *node) {
  return node->kind == NODE_VARIABLE && isTypeName(&node->as.variable.name);
}

// Reports a name of the standard library that needs a `use` line, and returns
// true if it is one
static bool reportStandardName(Walker *w, Namespace ns, Token *name) {
  for (int i = 0; i < modules.count; i++) {
    const Module *module = modules.items[i];
    const Decl *decl =
        moduleIsStandard(module) ? declIn(module, NS_TYPE, name) : NULL;

    if (decl == NULL || !decl->isPublic)
      continue;

    Token path = tokenFromCString(module->path);
    reportPath(w, ns, name,
               "Add 'use %.*s::%.*s;' at the top of the file to use it.", &path,
               name);
    return true;
  }

  return false;
}

static void reportUndefined(Walker *w, const Token *name) {
  if (w->unnamed > 0)
    return;

  typchkErrorAtTokenFmt((Token *)name, "Undefined variable '%.*s'.",
                        name->length, name->start);

  if (w->result == NAMES_OK)
    w->result = NAMES_UNDEFINED;
}

// From the most direct to the least
typedef enum {
  LEVEL_REEXPORTED,
  LEVEL_REACHABLE,
} Level;

static bool updateVis(Visibility *vis, Visibility inherited,
                      Visibility nominal) {
  Visibility calculated = minVis(inherited, nominal);

  if (!isGreaterThan(calculated, *vis))
    return false;

  *vis = calculated;
  return true;
}

// Widens the effective visibility of something marked `nominal`, which it has
// from something with the visibility `inherited`. Returns whether it changes
static bool updateEffectiveVis(EffectiveVisibility *effectiveVis,
                               Visibility nominal,
                               EffectiveVisibility inherited, Level level) {
  bool isReexportedChanged =
      level == LEVEL_REEXPORTED &&
      updateVis(&effectiveVis->reexported, inherited.reexported, nominal);
  bool isReachableChanged =
      updateVis(&effectiveVis->reachable, inherited.reachable, nominal);

  return isReexportedChanged || isReachableChanged;
}

// Widens what the module has by who can use the module itself
static bool setBindingsEffectiveVisibilities(Module *module) {
  bool changed = false;

  // Every file can be used
  if (!module->isBlock)
    changed |= updateEffectiveVis(&module->effectiveVis, PUBLIC,
                                  (EffectiveVisibility){PUBLIC, PUBLIC},
                                  LEVEL_REEXPORTED);
  else if (module->isPublic)
    changed |=
        updateEffectiveVis(&module->effectiveVis, PUBLIC,
                           module->parent->effectiveVis, LEVEL_REEXPORTED);

  for (int i = 0; i < module->declCount; i++) {
    Decl *decl = module->decls[i];

    changed |= updateEffectiveVis(&decl->effectiveVis, nominalVis(decl),
                                  module->effectiveVis, LEVEL_REEXPORTED);
  }

  for (int i = 0; i < module->importCount; i++) {
    for (int ns = 0; ns < NS_COUNT; ns++) {
      Binding binding = importBinding(module->imports[i], (Namespace)ns);

      if (binding.decl != NULL)
        changed |= updateEffectiveVis(&binding.decl->effectiveVis, binding.vis,
                                      module->effectiveVis, LEVEL_REEXPORTED);

      if (binding.module != NULL)
        changed |=
            updateEffectiveVis(&binding.module->effectiveVis, binding.vis,
                               module->effectiveVis, LEVEL_REEXPORTED);
    }
  }

  return changed;
}

// A module that becomes more visible makes what it has more visible, so this
// repeats until nothing changes
static void computeEffectiveVisibilities(void) {
  bool changed = true;

  while (changed) {
    changed = false;

    for (int i = 0; i < modules.count; i++)
      changed |= setBindingsEffectiveVisibilities(modules.items[i]);
  }
}

// Works out what the `use` lines mean and who can use what, when there is
// something new
static void resolveNewNames(void) {
  if (!hasNewNames)
    return;

  hasNewNames = false;
  resolveImports();
  computeEffectiveVisibilities();
}

static void addInterfaceType(const Walker *w, const Token *name) {
  if (w->exposedBy == NULL || name->decl == NULL)
    return;

  if (interfaceTypes.count == interfaceTypes.capacity)
    interfaceTypes.items = grow(interfaceTypes.items, &interfaceTypes.capacity,
                                sizeof(InterfaceType));

  interfaceTypes.items[interfaceTypes.count++] = (InterfaceType){
      .item = w->exposedBy, .type = (Decl *)name->decl, .at = *name};
}

NamesResult modulesCheckPrivateInPublic(void) {
  NamesResult result = NAMES_OK;

  // Whoever can reach an item can reach the types in its interface, and then
  // those in theirs
  for (bool changed = true; changed;) {
    changed = false;

    for (int i = 0; i < interfaceTypes.count; i++) {
      const InterfaceType *interface = &interfaceTypes.items[i];

      changed |= updateEffectiveVis(
          &interface->type->effectiveVis, nominalVis(interface->type),
          interface->item->effectiveVis, LEVEL_REACHABLE);
    }
  }

  for (int i = 0; i < interfaceTypes.count; i++) {
    const InterfaceType *interface = &interfaceTypes.items[i];

    if (!isGreaterThan(interface->item->effectiveVis.reachable,
                       nominalVis(interface->type)))
      continue;

    typchkErrorAtTokenFmt((Token *)&interface->at,
                          "'%s' is private, but '%s' is 'pub'.",
                          nameOf(interface->type), nameOf(interface->item));
    result = NAMES_UNDEFINED;
  }

  free(interfaceTypes.items);
  interfaceTypes.items = NULL;
  interfaceTypes.count = 0;
  interfaceTypes.capacity = 0;
  return result;
}

static void useType(Walker *w, Token *name) {
  if (containsToken(&w->typeLocals, name))
    return;

  if (isPath(name))
    usePath(w, NS_TYPE, name);
  else
    name->decl = lookUp(w, NS_TYPE, name);

  if (name->decl == NULL && name->length > 0 && !isStandard(name) &&
      !reportOuterName(w, NS_TYPE, name))
    reportStandardName(w, NS_TYPE, name);

  addInterfaceType(w, name);
}

// Whether `name` is an import of this file that failed, which is reported at
// its line
static bool isFailedImport(const Walker *w, const Token *name) {
  for (int i = 0; i < w->module->importCount; i++) {
    const Import *import = w->module->imports[i];

    if (isNamed(import, name) && !hasBinding(import, /*onlyPublic=*/false))
      return true;
  }

  return false;
}

// A value position can also name a type, as in `Logger.default()`
static void useValue(Walker *w, Token *name) {
  if (containsToken(&w->valueLocals, name) ||
      containsToken(&w->typeLocals, name))
    return;

  if (isPath(name)) {
    usePath(w, NS_VALUE, name);
    return;
  }

  name->decl = lookUp(w, NS_VALUE, name);

  if (name->decl == NULL)
    name->decl = lookUp(w, NS_TYPE, name);

  if (name->decl == NULL && !isStandard(name) &&
      !reportOuterName(w, NS_VALUE, name) &&
      !reportStandardName(w, NS_VALUE, name) && !isFailedImport(w, name))
    reportUndefined(w, name);
}

// The path of a variant as one name, such as `shop::total`
static Token wholePath(const VariantNode *variant) {
  Token path = variant->owner;
  path.length = (int)(variant->name.start + variant->name.length - path.start);
  return path;
}

static Span wholePathSpan(const VariantNode *variant) {
  Span span = variant->ownerSpan;
  span.endOffset = variant->nameSpan.endOffset;
  span.endLine = variant->nameSpan.endLine;
  span.endColumn = variant->nameSpan.endColumn;
  return span;
}

static void declareValueLocal(Walker *w, Token *name) {
  addToken(&w->valueLocals, *name);
}

static void declareTypeLocals(Walker *w, Token *names, int count) {
  for (int i = 0; i < count; i++)
    addToken(&w->typeLocals, names[i]);
}

static void addToModule(Module *module, Decl *decl) {
  if (module->declCount == module->declCapacity)
    module->decls = grow(module->decls, &module->declCapacity, sizeof(Decl *));

  module->decls[module->declCount++] = decl;
}

static void addDecl(Module *module, Namespace ns, bool isPublic, Token *name) {
  Decl *decl = checkAllocated(calloc(1, sizeof(Decl)));
  bool isInPrelude = moduleIsStandard(module) && isPreludeName(name);
  const char *path = module->path;

  if (isInPrelude)
    path = NULL;
  else if (path == NULL && isPreludeName(name))
    path = "self";

  StrBuf full;
  sb_init(&full);

  if (path != NULL)
    sb_appendf(&full, "%s::", path);

  sb_append_bytes(&full, name->start, (size_t)name->length);

  decl->module = module;
  decl->ns = ns;
  decl->isPublic = isPublic;
  decl->fullLength = (int)full.len;
  decl->fullName = copyOf(full.data != NULL ? full.data : "", full.len);
  decl->effectiveVis.reexported = restrictedTo(module);
  decl->effectiveVis.reachable = restrictedTo(module);
  decl->nameLength = name->length;
  decl->nameSpan = spanOfStart(name->line, name->column);
  decl->nameSpan.fileId = (int)name->file - 1;
  sb_free(&full);

  addToModule(module, decl);
  name->decl = decl;

  if (isInPrelude)
    addToModule(moduleAt(PRELUDE), decl);
}

static void declareType(Walker *w, Token *name) {
  // Left alone, so the type checker rejects the built-in name
  if (typchkIsBuiltinTypeName(name))
    return;

  addDecl(w->module, NS_TYPE, w->isPublic, name);

  // `cart::Name` would be a variant and a name of the module
  if (childNamed(w->module, name) != NULL)
    reportUse(w, name, "'%.*s' is also the name of a module.", name->length,
              name->start);
}

// Adds the module of a `module` block
static void declareModule(Walker *w, ModuleNode *node, Span span) {
  // A missing name, which the parser reported
  if (node->name.length == 0) {
    node->module = NULL;
    return;
  }

  Module *same = childNamed(w->module, &node->name);
  bool isProgram = w->module->path == NULL;

  if (same != NULL && same->file != NULL)
    reportUse(w, &node->name, "The file %s is also the module '%s'.",
              same->file, same->path);
  else if (same != NULL)
    reportUse(w, &node->name, "Module '%.*s' is already declared.",
              node->name.length, node->name.start);
  else if (declIn(w->module, NS_TYPE, &node->name) != NULL)
    reportUse(w, &node->name, "'%.*s' is also the name of a type.",
              node->name.length, node->name.start);
  else if (isProgram && (tokenTextEquals(&node->name, STANDARD) ||
                         (project.name != NULL &&
                          tokenTextEquals(&node->name, project.name))))
    reportUse(w, &node->name,
              "A module can't be called '%.*s', which is a project's name.",
              node->name.length, node->name.start);

  StrBuf path;
  sb_init(&path);

  if (!isProgram)
    sb_appendf(&path, "%s::", w->module->path);

  sb_append_bytes(&path, node->name.start, (size_t)node->name.length);
  node->module = addModule(w->module, path.data, strlen(path.data));
  node->module->isBlock = true;
  node->module->span = span;
  node->module->nameSpan = node->nameSpan;
  sb_free(&path);
}

static void walk(Walker *w, AstNode *node);

static void walkAll(Walker *w, AstNode **nodes, int count) {
  for (int i = 0; i < count; i++)
    walk(w, nodes[i]);
}

static void walkBounds(Walker *w, GenericBounds *bounds, int count) {
  for (int i = 0; bounds != NULL && i < count; i++) {
    for (int j = 0; j < bounds[i].count; j++) {
      useType(w, &bounds[i].traits[j]);

      if (bounds[i].traitArgCounts != NULL)
        walkAll(w, bounds[i].traitArgs[j], bounds[i].traitArgCounts[j]);
    }
  }
}

static void walkPattern(Walker *w, AstNode *node, bool isTopLevel);

// `shop::Point { x }` is read as a variant called `Point`. This makes it the
// pattern of a struct
static void becomeStructPattern(AstNode *node) {
  PatternVariantNode pattern = node->as.patternVariant;
  const VariantNode *variant = &pattern.variant->as.variant;
  PatternFieldNode *fields =
      astAllocRaw(((size_t)pattern.itemCount + 1) * sizeof(PatternFieldNode));

  for (int i = 0; i < pattern.itemCount; i++)
    fields[i] = (PatternFieldNode){.name = pattern.itemNames[i],
                                   .nameSpan = pattern.itemNameSpans[i],
                                   .pattern = pattern.items[i]};

  node->kind = NODE_PATTERN_STRUCT;
  node->as.patternStruct = (PatternStructNode){
      .name = wholePath(variant),
      .nameSpan = wholePathSpan(variant),
      .fields = fields,
      .fieldCount = pattern.itemCount,
  };
}

static void walkVariantPattern(Walker *w, AstNode *node, bool isTopLevel) {
  PatternVariantNode *pattern = &node->as.patternVariant;
  VariantNode *variant = &pattern->variant->as.variant;

  if (pattern->isNamed && isModule(w, &variant->owner)) {
    becomeStructPattern(node);
    walkPattern(w, node, isTopLevel);
    return;
  }

  if (!pattern->isInArm) {
    typchkErrorAtToken(&variant->name,
                       "A variant pattern can only be an arm of a match.");
    w->result = NAMES_INVALID;
  }

  useType(w, &variant->owner);

  for (int i = 0; i < pattern->itemCount; i++)
    walkPattern(w, pattern->items[i], isTopLevel);
}

// Declares the names a pattern binds, and resolves the types it names. The
// names of a top-level pattern are already declared.
static void walkPattern(Walker *w, AstNode *node, bool isTopLevel) {
  switch (node->kind) {
  case NODE_PATTERN_NAME:
    if (!isTopLevel)
      declareValueLocal(w, &node->as.patternName.name);
    break;
  case NODE_PATTERN_STRUCT:
    useType(w, &node->as.patternStruct.name);

    for (int i = 0; i < node->as.patternStruct.fieldCount; i++)
      walkPattern(w, node->as.patternStruct.fields[i].pattern, isTopLevel);
    break;
  case NODE_PATTERN_TUPLE:
    for (int i = 0; i < node->as.patternTuple.count; i++)
      walkPattern(w, node->as.patternTuple.items[i], isTopLevel);
    break;
  case NODE_PATTERN_ARRAY:
    for (int i = 0; i < node->as.patternArray.count; i++)
      walkPattern(w, node->as.patternArray.items[i], isTopLevel);
    break;
  case NODE_PATTERN_VARIANT:
    walkVariantPattern(w, node, isTopLevel);
    break;
  default:
    // A wildcard or a literal, which names nothing
    break;
  }
}

static void walkFunction(Walker *w, FunctionNode *fn) {
  int types = w->typeLocals.count;
  int values = w->valueLocals.count;

  declareTypeLocals(w, fn->genericParams, fn->genericParamCount);
  walkBounds(w, fn->genericBounds, fn->genericParamCount);

  for (int i = 0; fn->paramTypes != NULL && i < fn->arity; i++)
    walk(w, fn->paramTypes[i]);

  walk(w, fn->returnType);

  w->exposedBy = NULL;

  for (int i = 0; i < fn->arity; i++)
    declareValueLocal(w, &fn->params[i]);

  walkAll(w, fn->body.stmts, fn->body.count);
  walk(w, fn->body.value);
  walk(w, fn->exprBody);

  w->typeLocals.count = types;
  w->valueLocals.count = values;
}

// The type checker says why a native can't be assigned, so it is not looked up
static void walkAssignTarget(Walker *w, Token *name) {
  Token before;
  Token last;

  if (splitPath(name, &before, &last) &&
      moduleWritten(w, &before, NULL) == NULL) {
    typchkErrorAtToken(name, "Invalid assignment target.");
    w->result = NAMES_INVALID;
  } else if (name->start[0] != '@') {
    useValue(w, name);
  }
}

// `f[i64](x)` is reported by the type checker as type arguments on a call, so
// the `i64` in it is not looked up
static void walkCallee(Walker *w, AstNode *callee) {
  if (callee->kind == NODE_INDEX_GET &&
      isTypeNameVariable(callee->as.indexGet.index))
    walk(w, callee->as.indexGet.object);
  else
    walk(w, callee);
}

// `f64` and `Self` are values only in front of a method, as in `f64.max`
static void walkGetObject(Walker *w, AstNode *object) {
  if (isTypeNameVariable(object))
    walkAll(w, object->as.variable.typeArgs, object->as.variable.typeArgCount);
  else
    walk(w, object);
}

// `shop::total` is read as a variant called `total`. This makes it the name of
// something in a module
static void walkVariant(Walker *w, AstNode *node) {
  VariantNode *variant = &node->as.variant;

  if (!isModule(w, &variant->owner)) {
    if (isMissingUse(w, &variant->owner)) {
      Token path = wholePath(variant);
      usePath(w, NS_VALUE, &path);
      node->kind = NODE_ERROR;
    } else {
      useType(w, &variant->owner);
    }

    return;
  }

  // The name is missing, which the parser reported
  if (variant->name.length == 0) {
    node->kind = NODE_ERROR;
    return;
  }

  VariableNode variable = {.name = wholePath(variant),
                           .nameSpan = wholePathSpan(variant)};
  node->kind = NODE_VARIABLE;
  node->as.variable = variable;
  useValue(w, &node->as.variable.name);
}

// The name of `Point { ... }`, `shop::Point { ... }` or `Shape::Rect { ... }`
static void walkLiteralName(Walker *w, StructInitNode *literal) {
  if (literal->variant != NULL) {
    VariantNode *variant = &literal->variant->as.variant;

    if (isModule(w, &variant->owner)) {
      literal->name = wholePath(variant);
      literal->nameSpan = wholePathSpan(variant);
      literal->variant = NULL;
    } else {
      useType(w, &variant->owner);
    }
  }

  useType(w, &literal->name);
}

static void walkNode(Walker *w, AstNode *node);

static void walk(Walker *w, AstNode *node) {
  bool unnamed = node != NULL && node->misplaced;
  w->unnamed += unnamed;
  walkNode(w, node);
  w->unnamed -= unnamed;
}

static void walkNode(Walker *w, AstNode *node) {
  if (node == NULL)
    return;

  int types = w->typeLocals.count;
  int values = w->valueLocals.count;

  // No default, so the compiler warns when a new kind of node is missing
  switch (node->kind) {
  case NODE_ERROR:
  // The `use` lines are read before the rest, and modules are not nested in
  // code
  case NODE_USE:
  case NODE_MODULE:
  case NODE_LITERAL:
  case NODE_SELF:
  case NODE_BREAK:
  case NODE_CONTINUE:
  // Patterns are walked by walkPattern()
  case NODE_PATTERN_NAME:
  case NODE_PATTERN_STRUCT:
  case NODE_PATTERN_TUPLE:
  case NODE_PATTERN_ARRAY:
  case NODE_PATTERN_VARIANT:
  case NODE_PATTERN_LITERAL:
  case NODE_PATTERN_WILDCARD:
  case NODE_COUNT:
    return;
  case NODE_UNARY:
    walk(w, node->as.unary.operand);
    return;
  case NODE_BINARY:
    walk(w, node->as.binary.left);
    walk(w, node->as.binary.right);
    return;
  case NODE_GROUPING:
    walk(w, node->as.grouping.inner);
    return;
  case NODE_VARIABLE:
    useValue(w, &node->as.variable.name);
    walkAll(w, node->as.variable.typeArgs, node->as.variable.typeArgCount);
    return;
  case NODE_ASSIGN:
    walkAssignTarget(w, &node->as.assign.name);
    walk(w, node->as.assign.value);
    return;
  case NODE_AND:
  case NODE_OR:
  case NODE_OR_ELSE:
    walk(w, node->as.logical.left);
    walk(w, node->as.logical.right);
    return;
  case NODE_CALL:
    walkCallee(w, node->as.call.callee);
    walkAll(w, node->as.call.args, node->as.call.argCount);
    return;
  case NODE_GET:
    walkGetObject(w, node->as.get.object);
    return;
  case NODE_SET:
    walk(w, node->as.set.object);
    walk(w, node->as.set.value);
    return;
  case NODE_INDEX_GET:
    walk(w, node->as.indexGet.object);
    walk(w, node->as.indexGet.index);
    return;
  case NODE_INDEX_SET:
    walk(w, node->as.indexSet.object);
    walk(w, node->as.indexSet.index);
    walk(w, node->as.indexSet.value);
    return;
  case NODE_EXPR_STMT:
    walk(w, node->as.exprStmt.expr);
    return;
  case NODE_VAR_DECL:
    // A local, which stays in scope for the rest of the block
    walk(w, node->as.varDecl.declaredType);

    // An unfinished value can be a later line, which uses the name
    if (node->broken)
      declareValueLocal(w, &node->as.varDecl.name);

    walk(w, node->as.varDecl.initializer);

    if (!node->broken)
      declareValueLocal(w, &node->as.varDecl.name);
    return;
  case NODE_PATTERN_DECL:
    if (node->broken)
      walkPattern(w, node->as.patternDecl.pattern, /*isTopLevel=*/false);

    walk(w, node->as.patternDecl.initializer);

    if (!node->broken)
      walkPattern(w, node->as.patternDecl.pattern, /*isTopLevel=*/false);
    return;
  case NODE_BLOCK:
    walkAll(w, node->as.block.stmts, node->as.block.count);
    walk(w, node->as.block.value);
    break;
  case NODE_IF:
    walk(w, node->as.if_.condition);
    walk(w, node->as.if_.thenBranch);
    walk(w, node->as.if_.elseBranch);
    return;
  case NODE_WHILE:
    walk(w, node->as.while_.condition);
    walk(w, node->as.while_.body);
    return;
  case NODE_FOR:
    walk(w, node->as.for_.init);
    walk(w, node->as.for_.condition);
    walk(w, node->as.for_.increment);
    walk(w, node->as.for_.body);
    break;
  case NODE_RETURN:
    walk(w, node->as.return_.value);
    return;
  case NODE_FUNCTION:
    // A local function can call itself. A lambda has no name.
    if (!node->as.function.isLambda)
      declareValueLocal(w, &node->as.function.name);

    walkFunction(w, &node->as.function);
    return;
  case NODE_STRUCT: {
    StructNode *struct_ = &node->as.struct_;
    declareTypeLocals(w, struct_->genericParams, struct_->genericParamCount);
    walkBounds(w, struct_->genericBounds, struct_->genericParamCount);

    const Decl *exposedBy = w->exposedBy;

    for (int i = 0; i < struct_->fieldCount; i++) {
      w->exposedBy = struct_->fields[i].isPublic ? exposedBy : NULL;
      walk(w, struct_->fields[i].declaredType);
    }

    break;
  }
  case NODE_STRUCT_INIT:
    walkLiteralName(w, &node->as.structInit);

    for (int i = 0; i < node->as.structInit.fieldCount; i++)
      walk(w, node->as.structInit.fields[i].value);
    return;
  case NODE_IMPL: {
    ImplNode *impl = &node->as.impl;
    declareTypeLocals(w, impl->genericParams, impl->genericParamCount);
    walkBounds(w, impl->genericBounds, impl->genericParamCount);

    if (impl->targetKind == IMPL_TARGET_NAME)
      useType(w, &impl->targetName);

    if (impl->hasTraitName)
      useType(w, &impl->traitName);

    walkAll(w, impl->traitArgs, impl->traitArgCount);

    const Decl *target = impl->targetName.decl;
    bool isExposed = !impl->hasTraitName && target != NULL && target->isPublic;

    for (int i = 0; i < impl->methodCount; i++) {
      w->exposedBy = isExposed && impl->methods[i]->isPublic ? target : NULL;
      walkFunction(w, impl->methods[i]);
    }

    break;
  }
  case NODE_TRAIT: {
    TraitNode *trait_ = &node->as.trait_;
    declareTypeLocals(w, trait_->genericParams, trait_->genericParamCount);

    if (trait_->hasSupertrait)
      useType(w, &trait_->supertrait);

    const Decl *exposedBy = w->exposedBy;

    for (int i = 0; i < trait_->methodCount; i++) {
      w->exposedBy = exposedBy;
      walkFunction(w, trait_->methods[i]);
    }

    break;
  }
  case NODE_ARRAY:
    walkAll(w, node->as.array.items, node->as.array.count);
    return;
  case NODE_TYPE:
    useType(w, &node->as.type_.name);
    walkAll(w, node->as.type_.genericArgs, node->as.type_.genericArgCount);
    return;
  case NODE_TYPE_ALIAS: {
    TypeAliasNode *alias = &node->as.typeAlias;
    declareTypeLocals(w, alias->genericParams, alias->genericParamCount);
    walkBounds(w, alias->genericBounds, alias->genericParamCount);
    walk(w, alias->target);
    break;
  }
  case NODE_TYPE_FUNCTION:
    walkAll(w, node->as.typeFunction.paramTypes,
            node->as.typeFunction.paramCount);
    walk(w, node->as.typeFunction.returnType);
    return;
  case NODE_TYPE_LIST:
    walk(w, node->as.typeList.elementType);
    return;
  case NODE_TYPE_ARRAY:
    walk(w, node->as.typeArray.elementType);
    return;
  case NODE_INTERP_STRING:
    for (int i = 0; i < node->as.interpString.count; i++)
      walk(w, node->as.interpString.parts[i].expr);
    return;
  case NODE_CAST:
    walk(w, node->as.cast.expr);
    walk(w, node->as.cast.type);
    return;
  case NODE_ENUM:
    walk(w, node->as.enum_.numberType);

    for (int i = 0; i < node->as.enum_.variantCount; i++) {
      EnumVariantNode *variant = &node->as.enum_.variants[i];

      walkAll(w, variant->valueTypes, variant->valueCount);
    }
    return;
  case NODE_VARIANT:
    walkVariant(w, node);
    return;
  case NODE_TUPLE:
    walkAll(w, node->as.tuple.items, node->as.tuple.count);
    return;
  case NODE_TYPE_TUPLE:
    walkAll(w, node->as.typeTuple.itemTypes, node->as.typeTuple.count);
    return;
  case NODE_MATCH:
    walk(w, node->as.match_.value);

    for (int i = 0; i < node->as.match_.armCount; i++) {
      walkPattern(w, node->as.match_.arms[i].pattern, /*isTopLevel=*/false);
      walk(w, node->as.match_.arms[i].body);
      w->valueLocals.count = values;
    }
    return;
  }

  // The cases that break out of the switch end a scope
  w->typeLocals.count = types;
  w->valueLocals.count = values;
}

typedef void (*DeclareFn)(Walker *w, Token *name, bool isType);

typedef struct {
  Walker *walker;
  DeclareFn declare;
} PatternNames;

static void visitPatternName(const Token *name, void *context) {
  PatternNames *names = context;
  // The pattern's own token, which gets the declaration
  names->declare(names->walker, (Token *)name, false);
}

// Calls `declare` with each name a file declares at the top level
static void forEachDeclaration(Walker *w, AstNode **ast, int count,
                               DeclareFn declare) {
  PatternNames patternNames = {w, declare};

  for (int i = 0; i < count; i++) {
    AstNode *node = ast[i];
    w->isPublic = node->isPublic;

    switch (node->kind) {
    case NODE_FUNCTION:
      // The names of natives are the same everywhere
      if (!node->as.function.isNative)
        declare(w, &node->as.function.name, false);
      break;
    case NODE_VAR_DECL:
      declare(w, &node->as.varDecl.name, false);
      break;
    case NODE_PATTERN_DECL:
      astPatternForEachName(node->as.patternDecl.pattern, visitPatternName,
                            &patternNames);
      break;
    case NODE_STRUCT:
      declare(w, &node->as.struct_.name, true);
      break;
    case NODE_ENUM:
      declare(w, &node->as.enum_.name, true);
      break;
    case NODE_TRAIT:
      declare(w, &node->as.trait_.name, true);
      break;
    case NODE_TYPE_ALIAS:
      declare(w, &node->as.typeAlias.name, true);
      break;
    default:
      break;
    }
  }
}

static void declareName(Walker *w, Token *name, bool isType) {
  if (isType)
    declareType(w, name);
  else
    addDecl(w->module, NS_VALUE, w->isPublic, name);
}

static void addImport(Module *module, const UseNode *use, UseItem *item,
                      Visibility vis) {
  Import *import = checkAllocated(calloc(1, sizeof(Import)));

  import->parentModule = module;
  import->vis = vis;
  import->modulePath = use->path;
  import->source = item->name;
  import->target = copyOf(item->alias.start, (size_t)item->alias.length);
  item->import = import;

  if (module->importCount == module->importCapacity)
    module->imports =
        grow(module->imports, &module->importCapacity, sizeof(Import *));

  module->imports[module->importCount++] = import;

  if (indeterminateImports.count == indeterminateImports.capacity)
    indeterminateImports.items =
        grow(indeterminateImports.items, &indeterminateImports.capacity,
             sizeof(Import *));

  indeterminateImports.items[indeterminateImports.count++] = import;
}

static void addImports(Module *module, const AstNode *node) {
  const UseNode *use = &node->as.use;

  for (int i = 0; i < use->itemCount; i++) {
    UseItem *item = &use->items[i];

    // Skips a missing name, which the parser reported
    if (item->name.length > 0 && item->alias.length > 0)
      addImport(module, use, item,
                node->isPublic ? PUBLIC : restrictedTo(module));
  }
}

NamesResult modulesDeclare(Module *module, AstNode **ast, int count) {
  Walker w = {.module = module};
  hasNewNames = true;
  forEachDeclaration(&w, ast, count, declareName);

  for (int i = 0; i < count; i++) {
    if (ast[i]->kind == NODE_USE)
      addImports(module, ast[i]);
  }

  for (int i = 0; i < count; i++) {
    if (ast[i]->kind != NODE_MODULE)
      continue;

    ModuleNode *block = &ast[i]->as.module;
    declareModule(&w, block, ast[i]->span);

    if (block->module != NULL)
      block->module->isPublic = ast[i]->isPublic;

    if (block->module != NULL) {
      NamesResult inside =
          modulesDeclare(block->module, block->items, block->itemCount);
      w.result = inside > w.result ? inside : w.result;
    }
  }

  return w.result;
}

// The file that `name` in the module at `path` would be
static void reportMissingModule(Walker *w, const Token *name,
                                const Module *parent) {
  if (moduleIsStandard(parent)) {
    reportUse(w, name, "Module '%s' has no '%.*s'.", parent->path, name->length,
              name->start);
    return;
  }

  const char *inProject = strstr(parent->path, "::");
  StrBuf file;

  sb_init(&file);
  sb_append(&file, "src");

  for (const char *c = inProject; c != NULL && *c != '\0'; c++) {
    if (c[0] == ':' && c[1] == ':') {
      sb_append(&file, "/");
      c++;
    } else {
      sb_append_bytes(&file, c, 1);
    }
  }

  if (parent->file != NULL)
    reportUse(w, name, "'%.*s' is not in %s, and there is no file %s/%.*s.krb.",
              name->length, name->start, parent->file, file.data, name->length,
              name->start);
  else
    reportUse(w, name, "There is no file %s/%.*s.krb.", file.data, name->length,
              name->start);

  sb_free(&file);
}

// The module that starts the path of a `use` line, or NULL when there is none,
// which is reported
static Module *rootOfUse(Walker *w, const Token *name) {
  Module *root = childNamed(NULL, name);

  if (root != NULL)
    return root;

  if (w->isSnippet)
    reportUse(w, name,
              "Unknown project '%.*s'. The REPL and 'krb exec' can only use "
              "'std'.",
              name->length, name->start);
  else if (!project.exists)
    reportUse(w, name,
              "Unknown project '%.*s'. There is no kirby.project.toml at or "
              "above the file or the current folder.",
              name->length, name->start);
  else if (project.name != NULL && tokenTextEquals(name, project.name))
    reportUse(w, name, "The project has no files in src.");
  else
    reportUse(w, name, "Unknown project '%.*s'. This project is '%s'.",
              name->length, name->start,
              project.name != NULL ? project.name : "");

  return NULL;
}

static void reportMissingInBlock(Walker *w, const Token *name,
                                 const Module *parent) {
  if (parent->path != NULL)
    reportUse(w, name, "Module '%s' has no '%.*s'.", parent->path, name->length,
              name->start);
  else
    reportUse(w, name, "The file has no '%.*s'.", name->length, name->start);
}

// Reports a name of a `use` line that is not in `parent`
static void reportUnresolvedImport(Walker *w, const Token *name,
                                   Module *parent) {
  const Import *failed = failedReexport(parent, name);
  const Import *private = privateImportIn(w, parent, name);

  if (private != NULL)
    reportPrivateImport(w, name, parent, private);
  else if (failed != NULL && isIndeterminate(failed))
    reportUse(w, name,
              "Nothing declares '%.*s'. The 'pub use' line for it in %s never "
              "leads to a declaration.",
              name->length, name->start,
              modulePlace(parent) != NULL ? modulePlace(parent) : "this file");
  else if (failed != NULL)
    w->result = NAMES_INVALID; // reported at the `pub use` line
  else if (parent->isBlock || parent->path == NULL)
    reportMissingInBlock(w, name, parent);
  else
    reportMissingModule(w, name, parent);
}

// The module called `name` after the path of `parent` in a `use` line, or NULL
// when it can't be used, which is reported
static Module *finalizeSegment(Walker *w, Module *parent, const Token *name) {
  const Module *inaccessible = NULL;
  Module *module = resolveSegment(w, parent, name, &inaccessible);

  if (module == NULL)
    reportUnresolvedImport(w, name, parent);

  return reportIfHidden(w, name, inaccessible, NULL) ? NULL : module;
}

// The module of a path that starts with `self` or `super`
static Module *relativeModuleOfUse(Walker *w, const Token *path) {
  Token before;
  Token last;

  if (!splitPath(path, &before, &last) || tokenTextEquals(&last, "super"))
    return moduleWritten(w, path, NULL);

  Module *parent = relativeModuleOfUse(w, &before);

  if (parent == NULL)
    return NULL;

  return finalizeSegment(w, parent, &last);
}

static Module *moduleOfUse(Walker *w, const Token *path) {
  Token before;
  Token last;

  if (startsRelative(path))
    return hasBadSuper(w, path) ? NULL : relativeModuleOfUse(w, path);

  if (!splitPath(path, &before, &last))
    return rootOfUse(w, path);

  Module *parent = moduleOfUse(w, &before);

  if (parent == NULL)
    return NULL;

  return finalizeSegment(w, parent, &last);
}

static bool haveSameBinding(const Import *a, const Import *b) {
  for (int ns = 0; ns < NS_COUNT; ns++) {
    Binding first = a->sourceBindings[ns].binding;
    Binding second = b->sourceBindings[ns].binding;

    if (isFound(first) && first.decl == second.decl &&
        first.module == second.module)
      return true;
  }

  return false;
}

// Reports an import whose name the file has already. The first one keeps the
// name
static void reportConflict(Walker *w, const Token *name, const Import *import) {
  for (int i = 0; w->module->imports[i] != import; i++) {
    const Import *earlier = w->module->imports[i];

    if (!isNamed(earlier, name) || !hasBinding(earlier, /*onlyPublic=*/false))
      continue;

    // A session can repeat a line
    if (w->isSnippet && haveSameBinding(earlier, import))
      return;

    reportUse(w, name,
              "'%.*s' is already used from another line. Give one of them "
              "another name with 'as'.",
              name->length, name->start);
    return;
  }

  const Module *block = childNamed(w->module, name);

  // `cart::Name` would be a variant and a name of the module
  if (isReexport(import) && block != NULL &&
      block != import->sourceBindings[NS_TYPE].binding.module &&
      isFound(import->sourceBindings[NS_TYPE].binding)) {
    reportUse(w, name, "'%.*s' is also the name of a module.", name->length,
              name->start);
    return;
  }

  Decl *own = declIn(w->module, NS_VALUE, name);

  if (own == NULL)
    own = declIn(w->module, NS_TYPE, name);

  if (own == NULL)
    return;

  Token declared = {.start = nameOf(own),
                    .type = TOKEN_IDENTIFIER,
                    .file = (unsigned)(own->nameSpan.fileId + 1) & 0xffff,
                    .length = name->length,
                    .line = own->nameSpan.startLine,
                    .column = own->nameSpan.startColumn};
  reportUse(w, &declared,
            "'%.*s' is also the name of a 'use' line. Give that one another "
            "name with 'as'.",
            name->length, name->start);
}

// Reports an import that found nothing it can use. It still gets what it can't
// use, so that the uses of its name are not reported too
static void finalizeFailedImport(Walker *w, Module *parent, Import *import,
                                 const Token *name) {
  for (int ns = 0; ns < NS_COUNT; ns++) {
    Binding *binding = &import->sourceBindings[ns].binding;

    *binding = resolveNameInModule(parent, (Namespace)ns, name);
    binding->vis = restrictedTo(import->parentModule);
  }

  if (hasBinding(import, /*onlyPublic=*/false)) {
    reportIfHidden(w, name, import->sourceBindings[NS_TYPE].binding.module,
                   declOfImport(import));
    return;
  }

  const Import *private = privateImportIn(w, parent, name);

  for (int ns = 0; private != NULL && ns < NS_COUNT; ns++)
    import->sourceBindings[ns].binding = importBinding(private, (Namespace)ns);

  reportUnresolvedImport(w, name, parent);
}

// Reports what is wrong with an import, after all of them are resolved
static void finalizeImport(Walker *w, Module *parent, UseItem *item) {
  Import *import = item->import;

  if (import == NULL)
    return;

  if (!hasBinding(import, /*onlyPublic=*/false) && parent == NULL)
    rootOfUse(w, &item->name);
  else if (!hasBinding(import, /*onlyPublic=*/false))
    finalizeFailedImport(w, parent, import, &item->name);
  else if (isReexport(import) && !hasBinding(import, /*onlyPublic=*/true))
    reportUse(w, &item->name,
              "'%.*s' is private, so a 'pub use' can't bring it in. Mark it "
              "'pub' where it is declared.",
              item->name.length, item->name.start);

  item->name.decl = declOfImport(import);

  if (hasBinding(import, /*onlyPublic=*/false))
    reportConflict(w, &item->alias, import);
}

static void finalizeImports(Walker *w, AstNode **ast, int count) {
  for (int i = 0; i < count; i++) {
    if (ast[i]->kind != NODE_USE)
      continue;

    UseNode *use = &ast[i]->as.use;
    Module *parent = NULL;

    if (use->path.length > 0) {
      parent = moduleOfUse(w, &use->path);

      if (parent == NULL)
        continue;
    }

    for (int j = 0; j < use->itemCount; j++)
      finalizeImport(w, parent, &use->items[j]);
  }
}

// The declaration of a top-level node that has a signature, or NULL
static const Decl *declOfNode(const AstNode *node) {
  switch (node->kind) {
  case NODE_FUNCTION:
    return node->as.function.name.decl;
  case NODE_STRUCT:
    return node->as.struct_.name.decl;
  case NODE_ENUM:
    return node->as.enum_.name.decl;
  case NODE_TRAIT:
    return node->as.trait_.name.decl;
  case NODE_TYPE_ALIAS:
    return node->as.typeAlias.name.decl;
  case NODE_VAR_DECL:
    return node->as.varDecl.name.decl;
  default:
    return NULL;
  }
}

NamesResult modulesResolve(Module *module, AstNode **ast, int count,
                           bool isSnippet) {
  Walker w = {.module = module, .isSnippet = isSnippet};

  resolveNewNames();
  finalizeImports(&w, ast, count);

  for (int i = 0; i < count; i++) {
    AstNode *node = ast[i];

    node->module = module;
    w.exposedBy = node->isPublic ? declOfNode(node) : NULL;

    if (node->kind == NODE_MODULE) {
      ModuleNode *block = &node->as.module;

      if (block->module != NULL) {
        NamesResult inside = modulesResolve(block->module, block->items,
                                            block->itemCount, isSnippet);
        w.result = inside > w.result ? inside : w.result;
      }
      // A top-level declaration is not a local, so only its insides are walked
    } else if (node->kind == NODE_FUNCTION) {
      walkFunction(&w, &node->as.function);
    } else if (node->kind == NODE_VAR_DECL) {
      walk(&w, node->as.varDecl.declaredType);
      w.exposedBy = NULL;
      walk(&w, node->as.varDecl.initializer);
    } else if (node->kind == NODE_PATTERN_DECL) {
      walk(&w, node->as.patternDecl.initializer);
      walkPattern(&w, node->as.patternDecl.pattern, /*isTopLevel=*/true);
    } else {
      walk(&w, node);
    }
  }

  free(w.typeLocals.items);
  free(w.valueLocals.items);
  return w.result;
}

bool moduleCanUse(const Module *from, const Decl *decl) {
  if (from == NULL || decl == NULL)
    return true;

  return isAccessibleFrom(decl->effectiveVis.reexported, from);
}

bool moduleHasTrait(const Module *from, const Decl *trait) {
  if (from == NULL || trait == NULL || trait->module == from)
    return true;

  for (int i = 0; i < from->importCount; i++) {
    if (from->imports[i]->sourceBindings[NS_TYPE].binding.decl == trait)
      return true;
  }

  const Module *prelude = findModule(PRELUDE, strlen(PRELUDE));

  for (int i = 0; prelude != NULL && i < prelude->declCount; i++) {
    if (prelude->decls[i] == trait)
      return true;
  }

  return false;
}

bool moduleCanUseBoth(const Decl *a, const Decl *b) {
  if (a == NULL || b == NULL)
    return true;

  Visibility visOfA = a->effectiveVis.reexported;
  Visibility visOfB = b->effectiveVis.reexported;

  return visOfA.kind == VISIBILITY_PUBLIC ||
         isAccessibleFrom(visOfB, visOfA.module) ||
         isAccessibleFrom(visOfA, visOfB.module);
}

bool moduleIsInside(const Module *module, const Module *outer) {
  return module == NULL ? outer->path == NULL : isInside(module, outer);
}

SessionModules modulesInSession(void) {
  // First, as it adds the module when there is none yet
  const Module *program = moduleOfProgram();

  return (SessionModules){.modules = modules.count,
                          .imports = program->importCount};
}

static void freeImport(Import *import) {
  free(import->target);
  free(import);
}

void modulesForgetAfter(SessionModules before) {
  Module *program = moduleOfProgram();

  for (int i = before.modules; i < modules.count; i++)
    modules.items[i]->isForgotten = true;

  while (program->importCount > before.imports)
    freeImport(program->imports[--program->importCount]);
}

const Module *moduleHolding(const char *path, int fileId, int offset) {
  const Module *module =
      path != NULL ? findModule(path, strlen(path)) : moduleOfProgram();

  // A block is added after the module around it
  for (int i = 0; i < modules.count; i++) {
    const Module *block = modules.items[i];

    if (block->isBlock && block->parent == module &&
        block->span.fileId == fileId && block->span.startOffset <= offset &&
        offset < block->span.endOffset)
      module = block;
  }

  return module;
}

const char *modulePath(const Module *module) { return module->path; }

const Span *moduleBlockName(const Module *module) {
  return module->isBlock ? &module->nameSpan : NULL;
}

const char *moduleFile(const Module *module) {
  while (module->isBlock)
    module = module->parent;

  return module->file;
}

const Decl *moduleFindDecl(const Module *module, Namespace ns,
                           const char *name) {
  Walker w = {.module = (Module *)module};
  Token token = tokenFromCString(name);
  Token before;
  Token last;

  if (!splitPath(&token, &before, &last))
    return lookUp(&w, ns, &token);

  const Module *inaccessible = NULL;
  Module *owner = moduleWritten(&w, &before, &inaccessible);

  if (owner == NULL || inaccessible != NULL)
    return NULL;

  const Decl *decl = resolveNameInModule(owner, ns, &last).decl;
  return decl != NULL && canUse(&w, decl) ? decl : NULL;
}

static Module *resolvePath(Walker *w, const char *path, bool inUseLine,
                           const Module **inaccessible) {
  Token token = tokenFromCString(path);

  return (inUseLine ? resolveUsePath : moduleWritten)(w, &token, inaccessible);
}

const Module *moduleFind(const Module *from, const char *path, bool inUseLine) {
  Walker w = {.module = (Module *)from};

  return resolvePath(&w, path, inUseLine, NULL);
}

static void visitModule(const Module *module, const char *name,
                        ModuleNameVisitor visit, void *context) {
  visit(&(ModuleName){.name = name, .module = module}, context);
}

static void visitImport(const Import *import, bool onlyPublic,
                        ModuleNameVisitor visit, void *context) {
  for (int ns = 0; ns < NS_COUNT; ns++) {
    Binding binding = importBinding(import, (Namespace)ns);

    if (isFound(binding) &&
        (!onlyPublic || binding.vis.kind == VISIBILITY_PUBLIC))
      visit(&(ModuleName){.name = import->target,
                          .decl = binding.decl,
                          .module = binding.module},
            context);
  }
}

// The names after `path::`
static void visitInside(Walker *w, const Module *module,
                        ModuleNameVisitor visit, void *context) {
  for (int i = module->declCount - 1; i >= 0; i--) {
    const Decl *decl = module->decls[i];

    if (canUse(w, decl))
      visit(&(ModuleName){.name = nameOf(decl), .decl = decl}, context);
  }

  for (int i = 0; i < modules.count; i++) {
    const Module *child = modules.items[i];

    // Its names need no path
    if (child->parent == module && hiddenModule(w, child) != child &&
        strcmp(child->path, PRELUDE) != 0)
      visitModule(child, ownName(child->path), visit, context);
  }

  for (int i = 0; i < module->importCount; i++)
    visitImport(module->imports[i], /*onlyPublic=*/true, visit, context);
}

// The names that a `use` line can start with
static void visitRoots(const Module *from, ModuleNameVisitor visit,
                       void *context) {
  if (project.name != NULL)
    visitModule(findModule(project.name, strlen(project.name)), project.name,
                visit, context);

  visitModule(findModule(STANDARD, strlen(STANDARD)), STANDARD, visit, context);

  if (from->isBlock)
    visitModule(from->parent, "super", visit, context);
}

void moduleForEachName(const Module *from, const char *path, bool inUseLine,
                       ModuleNameVisitor visit, void *context) {
  Walker w = {.module = (Module *)from};

  if (path != NULL) {
    const Module *inaccessible = NULL;
    const Module *module = resolvePath(&w, path, inUseLine, &inaccessible);

    if (module != NULL && inaccessible == NULL)
      visitInside(&w, module, visit, context);

    return;
  }

  if (inUseLine) {
    visitRoots(from, visit, context);
    return;
  }

  visitInside(&w, from, visit, context);

  for (int i = 0; i < from->importCount; i++)
    visitImport(from->imports[i], /*onlyPublic=*/false, visit, context);

  const Module *prelude = findModule(PRELUDE, strlen(PRELUDE));

  if (prelude != NULL)
    visitInside(&w, prelude, visit, context);
}

// Adds the path of `module` for a `use` line of `from`, through the modules it
// is in
static void appendDeclaredPath(StrBuf *out, const Module *from,
                               const Module *module) {
  const Module *file = module;

  while (file->isBlock)
    file = file->parent;

  if (file->path != NULL) {
    sb_append(out, module->path);
    return;
  }

  // Only a program has no path, so the path is from the block or file that
  // both are in
  const Module *shared = from;

  for (; !isInside(module, shared); shared = shared->parent)
    sb_append(out, shared == from ? "super" : "::super");

  if (shared == from)
    sb_append(out, "self");

  if (module != shared) {
    size_t skipped = shared->path != NULL ? strlen(shared->path) + 2 : 0;
    sb_appendf(out, "::%s", module->path + skipped);
  }
}

// Adds how `module` is written in a `use` line of `w->module`, or in its code.
// False when there is no way to. A module that isVisited is not tried again
static bool appendModule(StrBuf *out, const Walker *w, Module *module,
                         bool inUseLine) {
  if (inUseLine && hiddenModule(w, module) == NULL) {
    appendDeclaredPath(out, w->module, module);
    return true;
  }

  for (int i = 0; !inUseLine && i < w->module->importCount; i++) {
    const Import *import = w->module->imports[i];

    if (import->sourceBindings[NS_TYPE].binding.module == module) {
      sb_append(out, import->target);
      return true;
    }
  }

  if (!inUseLine && module->isBlock && module->parent == w->module) {
    sb_append(out, ownName(module->path));
    return true;
  }

  if (module->isVisited)
    return false;

  module->isVisited = true;

  if (module->parent != NULL && hiddenModule(w, module) != module &&
      appendModule(out, w, module->parent, inUseLine)) {
    sb_appendf(out, "::%s", ownName(module->path));
    return true;
  }

  for (int i = 0; i < modules.count; i++) {
    for (int j = 0; j < modules.items[i]->importCount; j++) {
      const Import *import = modules.items[i]->imports[j];
      Binding binding = importBinding(import, NS_TYPE);

      if (binding.vis.kind == VISIBILITY_PUBLIC && binding.module == module &&
          appendModule(out, w, modules.items[i], inUseLine)) {
        sb_appendf(out, "::%s", import->target);
        return true;
      }
    }
  }

  return false;
}

static bool appendVisibleModulePath(StrBuf *out, const Walker *w,
                                    Module *module, bool inUseLine) {
  for (int i = 0; i < modules.count; i++)
    modules.items[i]->isVisited = false;

  return appendModule(out, w, module, inUseLine);
}

// Adds a path to `decl`: through the module that declares it, or else through
// one with a `pub use` for it. False when there is none
static bool appendVisibleDeclPath(StrBuf *out, const Walker *w,
                                  const Decl *decl, bool inUseLine) {
  if (canUse(w, decl) &&
      appendVisibleModulePath(out, w, decl->module, inUseLine)) {
    sb_appendf(out, "::%s", nameOf(decl));
    return true;
  }

  for (int i = 0; i < modules.count; i++) {
    for (int j = 0; j < modules.items[i]->importCount; j++) {
      const Import *import = modules.items[i]->imports[j];
      Binding binding = importBinding(import, decl->ns);

      if (binding.vis.kind == VISIBILITY_PUBLIC && binding.decl == decl &&
          appendVisibleModulePath(out, w, modules.items[i], inUseLine)) {
        sb_appendf(out, "::%s", import->target);
        return true;
      }
    }
  }

  return false;
}

void moduleWriteUsePath(const Module *from, const Decl *decl, StrBuf *out) {
  Walker w = {.module = (Module *)from};

  if (!appendVisibleDeclPath(out, &w, decl, /*inUseLine=*/true))
    sb_append(out, decl->fullName);
}

// Adds how `decl` is written in a file of `w->module`: its full name when there
// is no other way
static void appendWritten(StrBuf *out, Walker *w, const Decl *decl) {
  Token name = tokenFromCString(nameOf(decl));

  if (lookUp(w, decl->ns, &name) == decl) {
    sb_append(out, nameOf(decl));
    return;
  }

  for (int i = 0; i < w->module->importCount; i++) {
    const Import *import = w->module->imports[i];

    if (import->sourceBindings[decl->ns].binding.decl == decl) {
      sb_append(out, import->target);
      return;
    }
  }

  if (!appendVisibleDeclPath(out, w, decl, /*inUseLine=*/false))
    sb_append(out, decl->fullName);
}

static const Decl *typeWithFullName(const char *name, size_t length) {
  for (int i = 0; i < modules.count; i++) {
    const Module *module = modules.items[i];

    for (int j = 0; j < module->declCount; j++) {
      const Decl *decl = module->decls[j];

      if (decl->ns == NS_TYPE && (size_t)decl->fullLength == length &&
          memcmp(decl->fullName, name, length) == 0)
        return decl;
    }
  }

  return NULL;
}

static size_t nameLengthAt(const char *text) {
  size_t length = 0;

  while (isalnum((unsigned char)text[length]) || text[length] == '_')
    length++;

  return length;
}

void moduleWriteTypes(const Module *from, const char *text, StrBuf *out) {
  Walker w = {.module = (Module *)from};

  while (*text != '\0') {
    size_t length = nameLengthAt(text);

    if (length == 0) {
      sb_append_bytes(out, text++, 1);
      continue;
    }

    const Decl *found = typeWithFullName(text, length);
    size_t foundLength = length;

    // `shop::Size::Small` has the name of a type and then a variant
    while (found == NULL && text[length] == ':' && text[length + 1] == ':' &&
           nameLengthAt(text + length + 2) > 0) {
      length += 2 + nameLengthAt(text + length + 2);
      found = typeWithFullName(text, length);
      foundLength = length;
    }

    if (found != NULL)
      appendWritten(out, &w, found);
    else
      sb_append_bytes(out, text, foundLength);

    text += foundLength;
  }
}

void modulesEnd(void) {
  for (int i = 0; i < modules.count; i++) {
    Module *module = modules.items[i];

    for (int j = 0; j < module->declCount; j++) {
      Decl *decl = module->decls[j];

      // The prelude only has the names of other modules
      if (module->path != NULL && strcmp(module->path, PRELUDE) == 0)
        continue;

      free(decl->fullName);
      free(decl);
    }

    for (int j = 0; j < module->importCount; j++)
      freeImport(module->imports[j]);

    free(module->imports);
    free(module->decls);
    free(module->file);
    free(module->path);
    free(module);
  }

  free(modules.items);
  modules.items = NULL;
  modules.count = 0;
  modules.capacity = 0;
  modulesSetProject(false, NULL);
}
