#ifndef kirby_type_info_h
#define kirby_type_info_h

#include <stdbool.h>

#include "span.h"
#include "types.h"

/**
 * What the type checker found out about a program, for tools such as hover and
 * go to definition. The caller owns a TypeInfo, passes it to
 * typchkCheckProgramWithInfo(), and reads it afterwards.
 *
 * A table is not sorted, and entries refer to each other by position in their
 * table.
 */

typedef enum {
  DEF_VARIABLE,
  DEF_PARAMETER,
  DEF_FUNCTION,
  DEF_STRUCT,
  DEF_ENUM,
  DEF_VARIANT,
  DEF_FIELD,
  DEF_METHOD,
  DEF_TRAIT,
  DEF_TYPE_ALIAS,
  DEF_GENERIC_PARAM,
  // A builtin type or trait, which is declared in no file
  DEF_BUILTIN,
} DefKind;

// The tables of a TypeInfo
typedef enum { INFO_EXPR, INFO_PAT, INFO_DEF, INFO_USE } InfoTable;

// An entry of one of the tables
typedef struct {
  InfoTable table;
  // Position in the table, or -1 for no entry
  int index;
} InfoRef;

// Refers to no entry
#define INFO_NO_REF ((InfoRef){.table = INFO_EXPR, .index = -1})

// An expression and its type
typedef struct {
  Span span;
  // NULL when the checker found no type
  Type *type;
  // The enclosing expression, or none
  InfoRef parent;
  // A block or the body of a function, from its opening brace to its closing
  // one
  bool isBlock;
} InfoExpr;

// A pattern and the type it matches
typedef struct {
  Span span;
  Type *type;
  InfoRef parent;
} InfoPat;

// A declared name
typedef struct {
  // The name alone, such as the `x` in `let x = 1;`
  Span nameSpan;
  // The whole declaration, such as all of `let x = 1;`
  Span wholeSpan;
  // False for DEF_BUILTIN
  bool hasPlace;
  DefKind kind;
  InternedName name;
  // NULL when the checker found no type
  Type *type;
  // The expression the name is declared in, or none
  InfoRef parent;
  // For a method of a list, array or tuple impl: the type the impl is for as
  // it is written, such as `[T]`. NULL for any other declaration. Valid as long
  // as a `Type *` is.
  const char *owner;
  // For a method of a trait's impl: one more than the position in `defs` of
  // the trait's method it implements. 0 for any other declaration
  int implements;
} InfoDef;

// A name where it is used, and the declaration it refers to
typedef struct {
  Span span;
  // Position in `defs`
  int def;
  // The expression the name is used in
  InfoRef parent;
} InfoUse;

// A field or method read or assigned on a value whose type is not known, so it
// has no declaration to refer to
typedef struct {
  Span span;
  InternedName name;
  // The expression the name is used in
  InfoRef parent;
} InfoMember;

// A match that does not cover every value
typedef struct {
  Span span;
  // A pattern for each case that is missing, as it can be written in an arm
  char **missing;
  int missingCount;
} InfoMatch;

// A part of a file where names can be used
typedef struct {
  Span span;
  // The scope of the names declared outside any function or block. It holds
  // every place of every file, and `span` is empty
  bool isTopLevel;
} InfoScope;

// A name that can be used in a scope
typedef struct {
  // Position in `scopes`
  int scope;
  // Position in `defs`
  int def;
  // The byte offset from which the name can be used
  int visibleFrom;
} InfoScopeName;

// Finds the entry of a table that has a given span and key. `spans` and `keys`
// hold the span and the key of each entry by position. The key tells apart
// entries that have one span, and is 0 where a table has no such entries. A
// slot holds a position plus one, and 0 for an empty slot. The slot count is a
// power of two.
typedef struct {
  Span *spans;
  int *keys;
  int count;
  int capacity;
  int *slots;
  int slotCount;
} SpanIndex;

/**
 * The tables. A `Type *` points into the checker's memory and stays valid
 * until typchkSessionEnd().
 */
// The built-in types a TypeInfo can declare: unit, never, bool, string and each
// number kind
#define BUILTIN_TYPE_COUNT (4 + NUMBER_KIND_COUNT)

typedef struct {
  InfoExpr *exprs;
  int exprCount;
  int exprCapacity;
  SpanIndex exprIndex;

  InfoPat *pats;
  int patCount;
  int patCapacity;
  SpanIndex patIndex;

  InfoDef *defs;
  int defCount;
  int defCapacity;
  // Keyed by the name's span
  SpanIndex defIndex;

  InfoUse *uses;
  int useCount;
  int useCapacity;
  SpanIndex useIndex;

  InfoMember *members;
  int memberCount;
  int memberCapacity;
  SpanIndex memberIndex;

  InfoMatch *matches;
  int matchCount;
  int matchCapacity;
  SpanIndex matchIndex;

  InfoScope *scopes;
  int scopeCount;
  int scopeCapacity;
  SpanIndex scopeIndex;

  // In each scope, in the order they were declared
  InfoScopeName *scopeNames;
  int scopeNameCount;
  int scopeNameCapacity;
  // Keyed by the scope, with the span of the declaration's name
  SpanIndex scopeNameIndex;

  // The position plus one in `defs` of each built-in type's declaration, and 0
  // for one that is not declared yet
  int builtinDefs[BUILTIN_TYPE_COUNT];
} TypeInfo;

// Makes the tables empty
void typeInfoInit(TypeInfo *info);

// Adds an expression with no type yet and returns its position. `parent` is
// the enclosing expression. An expression with the same span is only added
// once: the call returns the position it already has and leaves it as it is.
int typeInfoAddExpr(TypeInfo *info, Span span, InfoRef parent);

// Adds a pattern with no type yet and returns its position. `parent` is the
// enclosing expression, pattern or declaration. A pattern with the same span is
// only added once: the call returns the position it already has and leaves it
// as it is.
int typeInfoAddPat(TypeInfo *info, Span span, InfoRef parent);

// Adds a declared name and returns its position. A name with the same
// `nameSpan` is only added once: the call replaces the entry it already has.
int typeInfoAddDef(TypeInfo *info, InfoDef def);

// Gives the position of the declaration of the built-in type `type`, which
// no file declares: it is added the first time and is the same one afterwards.
// It has no place, and it is not looked up by name span. Gives -1 when `type`
// is not a built-in type.
int typeInfoBuiltinDef(TypeInfo *info, Type *type, InternedName name);

// Adds a use of the declaration at position `def` and returns its position. A
// use with the same span and the same declaration is only added once: the call
// replaces the entry it already has. A name that refers to two declarations,
// such as the `x` of `Point { x }`, has two uses with one span.
int typeInfoAddUse(TypeInfo *info, Span span, int def, InfoRef parent);

// Adds a member of a value with an unknown type and returns its position. A
// member with the same span is only added once: the call replaces the entry it
// already has.
int typeInfoAddMember(TypeInfo *info, Span span, InternedName name,
                      InfoRef parent);

// Adds a match and returns its position. It takes ownership of `match.missing`
// and its strings. A match with the same span is only added once: the call
// replaces the entry it already has.
int typeInfoAddMatch(TypeInfo *info, InfoMatch match);

// Gives the position of the top level scope, which is added the first time
int typeInfoTopLevelScope(TypeInfo *info);

// Adds a scope and returns its position. A scope with the same span is only
// added once: the call returns the position it already has.
int typeInfoAddScope(TypeInfo *info, Span span);

// Adds the declaration at position `def` to the scope at position `scope`. It
// can be used from byte `visibleFrom` to the end of the scope. A declaration is
// only added to a scope once: the call replaces the entry it already has.
void typeInfoAddScopeName(TypeInfo *info, int scope, int def, int visibleFrom);

// Is given the position in `defs` of a declaration
typedef void (*InfoNameVisitor)(const TypeInfo *info, int def, void *context);

// Gives `visit` each name that can be used at byte `offset` of the file
// `fileId`. It goes from the innermost scope to the top level, and from the
// last declared name of a scope to the first. A name that is hidden by another
// is given too, after the one that hides it, so the first of each name is the
// one the language uses.
void typeInfoForEachVisibleName(const TypeInfo *info, int fileId, int offset,
                                InfoNameVisitor visit, void *context);

// What is at byte `offset` of the file `fileId`, for a tool that points at the
// source. It gives, in this order:
//   - a declaration whose name holds the offset,
//   - a use that holds it,
//   - the smallest expression or pattern that holds it.
// An entry whose type the checker did not find is skipped, unless it is a
// block. A declaration that has no place in a file is skipped too, but a use of
// one is found.
// The result has index -1 when nothing is there.
// A span holds the offsets from its start up to, but not including, its end.
InfoRef typeInfoFindAt(const TypeInfo *info, int fileId, int offset);

// The declarations the name at byte `offset` of the file `fileId` refers to. It
// takes the first use that holds the offset, as typeInfoFindAt() does, and
// gives every use with that use's span. It writes their positions to `uses` in
// the order they were added, up to `max` of them, and returns how many it
// wrote. A declaration is not a use of itself, so it gives 0 there. It skips a
// use of a declaration that has no place, which has nowhere to go to.
int typeInfoFindUsesAt(const TypeInfo *info, int fileId, int offset, int *uses,
                       int max);

// Frees the tables and leaves them empty
void typeInfoFree(TypeInfo *info);

#endif
