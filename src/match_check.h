#ifndef kirby_match_check_h
#define kirby_match_check_h

#include <stdbool.h>
#include <stdint.h>

/**
 * Finds the cases a `match` leaves out and the arms that can never run.
 *
 * It follows Maranget's "Warnings for pattern matching". The arms are the rows
 * of a matrix, and each column is one part of the matched value. A pattern is
 * either a wildcard or a constructor, which is one way a value can be built: a
 * bool literal, a variant of an enum (with the values it holds), a number or
 * string literal, or a product
 * (a value with a fixed list of parts, such as a tuple), or a list of a given
 * length.
 */

// How many values a type has, and what a value is made of
typedef enum {
  // `true` and `false`. A constructor of each.
  MATCH_SHAPE_BOOL,
  // The variants of an enum, each a constructor with the parts that its values
  // make
  MATCH_SHAPE_VARIANTS,
  // Too many values to list, such as numbers and strings. Only a wildcard
  // covers everything.
  MATCH_SHAPE_OPEN,
  // One way to build a value, made of `fieldCount` parts
  MATCH_SHAPE_PRODUCT,
  // A list of any length. `fields[0]` is the shape of an item.
  MATCH_SHAPE_LIST,
} MatchShapeKind;

typedef struct MatchShape {
  MatchShapeKind kind;
  int variantCount;
  int fieldCount;
  const struct MatchShape *const *fields;
  // For MATCH_SHAPE_VARIANTS: the number of values of each variant and the
  // shape of each. Both are NULL when no variant holds values.
  const int *variantFieldCounts;
  const struct MatchShape *const *const *variantFields;
} MatchShape;

typedef enum {
  MATCH_VALUE_INTEGER,
  MATCH_VALUE_FLOAT,
  MATCH_VALUE_STRING,
  // A value that equals only itself, for a pattern that names a value the
  // check can't compare, such as a list of a certain length
  MATCH_VALUE_IDENTITY,
} MatchValueKind;

// A literal of a type with too many values to list
typedef struct {
  MatchValueKind kind;
  union {
    // The bits of the number, held as the number kind holds them
    uint64_t integer;
    double floating;
    struct {
      const char *chars;
      int length;
    } string;
    const void *identity;
  } as;
} MatchValue;

typedef enum {
  MATCH_PATTERN_WILDCARD,
  MATCH_PATTERN_BOOL,
  MATCH_PATTERN_VARIANT,
  MATCH_PATTERN_VALUE,
  MATCH_PATTERN_PRODUCT,
  // A list of `fieldCount` items, or at least that many when `hasRest` is set
  MATCH_PATTERN_LIST,
} MatchPatternKind;

typedef struct MatchPattern {
  MatchPatternKind kind;
  bool boolean;
  // Which variant, counting from 0, for MATCH_PATTERN_VARIANT, whose
  // `fieldCount` patterns are for the values of the variant, in declared order
  int variant;
  MatchValue value;
  int fieldCount;
  bool hasRest;
  const struct MatchPattern *const *fields;
} MatchPattern;

typedef enum {
  // Any value that the patterns so far don't name
  MATCH_WITNESS_ANY,
  MATCH_WITNESS_BOOL,
  // A variant, with `fieldCount` values
  MATCH_WITNESS_VARIANT,
  MATCH_WITNESS_PRODUCT,
  // A list of `fieldCount` items, or more than that when `open` is set
  MATCH_WITNESS_LIST,
} MatchWitnessKind;

// A value that no arm covers
typedef struct MatchWitness {
  MatchWitnessKind kind;
  bool boolean;
  int variant;
  int fieldCount;
  bool open;
  struct MatchWitness **fields;
} MatchWitness;

// Whether the arm at `armIndex` covers only values that earlier arms cover
bool matchArmIsUseless(const MatchShape *shape,
                       const MatchPattern *const *patterns, int armIndex);

// A value that no arm covers, or NULL when the arms cover every value. Free it
// with matchWitnessFree.
MatchWitness *matchFindMissing(const MatchShape *shape,
                               const MatchPattern *const *patterns, int count);

void matchWitnessFree(MatchWitness *witness);

typedef void (*MatchWitnessVisitor)(const MatchWitness *witness, void *context);

/**
 * Gives `visit` values that together with the patterns cover everything. With
 * no patterns, a bool or an enum gives each of its values. When there are more
 * than `max`, it gives none and returns false.
 */
bool matchForEachMissing(const MatchShape *shape,
                         const MatchPattern *const *patterns, int count,
                         int max, MatchWitnessVisitor visit, void *context);

#endif
