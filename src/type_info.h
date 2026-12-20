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

// An expression and its type
typedef struct {
  Span span;
  // NULL when the checker found no type
  Type *type;
  // Position in `exprs` of the enclosing expression, or -1 for none
  int parent;
} InfoExpr;

// A pattern and the type it matches
typedef struct {
  Span span;
  Type *type;
  int parent;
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
  int parent;
} InfoDef;

// A name where it is used, and the declaration it refers to
typedef struct {
  Span span;
  // Position in `defs`
  int def;
  int parent;
} InfoUse;

/**
 * The four tables. A `Type *` points into the checker's memory and stays valid
 * until typchkSessionEnd().
 */
typedef struct {
  InfoExpr *exprs;
  int exprCount;
  int exprCapacity;
  // Finds an entry of `exprs` by its span. A slot holds a position plus one,
  // and 0 for an empty slot. The size is a power of two.
  int *exprSlots;
  int exprSlotCount;

  InfoPat *pats;
  int patCount;
  int patCapacity;

  InfoDef *defs;
  int defCount;
  int defCapacity;

  InfoUse *uses;
  int useCount;
  int useCapacity;
} TypeInfo;

// Makes the tables empty
void typeInfoInit(TypeInfo *info);

// Adds an expression with no type yet and returns its position. `parent` is
// the position of the enclosing expression, or -1. An expression with the same
// span is only added once: the call returns the position it already has and
// leaves it as it is.
int typeInfoAddExpr(TypeInfo *info, Span span, int parent);

// Frees the tables and leaves them empty
void typeInfoFree(TypeInfo *info);

#endif
