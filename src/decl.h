#ifndef kirby_decl_h
#define kirby_decl_h

#include <stdbool.h>
#include <string.h>

#include "span.h"
#include "token.h"

struct Module;

// A value and a type can have one name, as they are in different namespaces. A
// module is in the same one as a type
typedef enum {
  NS_VALUE, // a function or a variable
  NS_TYPE,  // a struct, an enum, a trait or a type alias
  NS_COUNT,
} Namespace;

// The modules that can use something
typedef struct {
  enum {
    VISIBILITY_RESTRICTED, // `module` and the `module` blocks in it
    VISIBILITY_PUBLIC,
  } kind;
  const struct Module *module;
} Visibility;

// Who can use something in the end, which can differ from how it is marked. A
// `pub` function in a private `module` block can't be used everywhere
typedef struct {
  // By naming it, also through a re-export
  Visibility reexported;
  // Also without naming it, such as a type that a function returns
  Visibility reachable;
} EffectiveVisibility;

// A top-level declaration. It lives until the end of the session.
typedef struct Decl {
  // The module that declares it
  struct Module *module;
  Namespace ns;
  // Whether it is marked `pub`. Otherwise only its own module can use it, and
  // the `module` blocks inside that
  bool isPublic;
  EffectiveVisibility effectiveVis;
  // The name with its module in front, such as `shop::cart::total`. Programs
  // find globals by it. The names of `std::prelude` have nothing in front, and
  // `self` is in front of a program's own name when it is one of those.
  char *fullName;
  int fullLength;
  // How long the name itself is, which ends `fullName`
  int nameLength;
  // The name where it is declared
  Span nameSpan;
} Decl;

// `name` as a token whose text is the full name of what it refers to. Any other
// name is given as it is.
static inline Token declFullName(Token name) {
  if (name.decl != NULL) {
    name.start = name.decl->fullName;
    name.length = name.decl->fullLength;
    name.decl = NULL;
  }

  return name;
}

#endif
