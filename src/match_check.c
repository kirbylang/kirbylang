#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "match_check.h"

// A pattern in a matrix cell
typedef const MatchPattern *Cell;

// The arms before the one being looked at. Each row has `width` cells, one per
// part of the value that is still left to compare.
typedef struct {
  Cell **rows;
  int count;
  int width;
} Matrix;

// One way to build a value of a shape, with the shapes of its parts
typedef struct {
  MatchPatternKind kind;
  bool boolean;
  int variant;
  MatchValue value;
  int arity;
  const MatchShape *const *fieldShapes;
} Ctor;

static const MatchPattern wildcardPattern = {.kind = MATCH_PATTERN_WILDCARD};

static void *allocate(size_t count, size_t size) {
  // At least one byte, so a zero length array is still a valid pointer
  void *result = calloc(count == 0 ? 1 : count, size);

  if (result == NULL) {
    fprintf(stderr, "calloc failed in match check\n");
    exit(EXIT_CODE_OS_ERR);
  }

  return result;
}

static bool valuesEqual(const MatchValue *a, const MatchValue *b) {
  if (a->kind != b->kind)
    return false;

  switch (a->kind) {
  case MATCH_VALUE_INTEGER:
    return a->as.integer == b->as.integer;
  case MATCH_VALUE_FLOAT:
    // As `==` compares them, so 0.0 and -0.0 are the same value
    return a->as.floating == b->as.floating;
  case MATCH_VALUE_STRING:
    return a->as.string.length == b->as.string.length &&
           memcmp(a->as.string.chars, b->as.string.chars,
                  (size_t)a->as.string.length) == 0;
  case MATCH_VALUE_IDENTITY:
    return a->as.identity == b->as.identity;
  }

  return false;
}

static Ctor ctorOfPattern(const MatchPattern *pattern,
                          const MatchShape *shape) {
  Ctor c = {.kind = pattern->kind,
            .boolean = pattern->boolean,
            .variant = pattern->variant,
            .value = pattern->value,
            .arity = 0,
            .fieldShapes = NULL};

  if (pattern->kind == MATCH_PATTERN_PRODUCT) {
    c.arity = pattern->fieldCount;
    c.fieldShapes = shape->fields;
  }

  return c;
}

static bool patternHasCtor(const MatchPattern *pattern, const Ctor *c) {
  if (pattern->kind != c->kind)
    return false;

  switch (c->kind) {
  case MATCH_PATTERN_BOOL:
    return pattern->boolean == c->boolean;
  case MATCH_PATTERN_VARIANT:
    return pattern->variant == c->variant;
  case MATCH_PATTERN_VALUE:
    return valuesEqual(&pattern->value, &c->value);
  case MATCH_PATTERN_PRODUCT:
    return true;
  case MATCH_PATTERN_WILDCARD:
    return false;
  }

  return false;
}

// The number of constructors that together build every value of the shape, or
// 0 when there are too many to list
static int signatureSize(const MatchShape *shape) {
  switch (shape->kind) {
  case MATCH_SHAPE_BOOL:
    return 2;
  case MATCH_SHAPE_VARIANTS:
    return shape->variantCount;
  case MATCH_SHAPE_PRODUCT:
    return 1;
  case MATCH_SHAPE_OPEN:
    return 0;
  }

  return 0;
}

static Ctor signatureCtor(const MatchShape *shape, int index) {
  Ctor c = {.arity = 0, .fieldShapes = NULL};

  if (shape->kind == MATCH_SHAPE_BOOL) {
    c.kind = MATCH_PATTERN_BOOL;
    c.boolean = index == 1;
  } else if (shape->kind == MATCH_SHAPE_VARIANTS) {
    c.kind = MATCH_PATTERN_VARIANT;
    c.variant = index;
  } else {
    c.kind = MATCH_PATTERN_PRODUCT;
    c.arity = shape->fieldCount;
    c.fieldShapes = shape->fields;
  }

  return c;
}

static bool columnHasCtor(const Matrix *p, const Ctor *c) {
  for (int i = 0; i < p->count; i++) {
    if (patternHasCtor(p->rows[i][0], c))
      return true;
  }

  return false;
}

static bool columnHasAnyCtor(const Matrix *p) {
  for (int i = 0; i < p->count; i++) {
    if (p->rows[i][0]->kind != MATCH_PATTERN_WILDCARD)
      return true;
  }

  return false;
}

// Whether the first column names every constructor of the shape
static bool signatureIsComplete(const MatchShape *shape, const Matrix *p) {
  int size = signatureSize(shape);

  if (size == 0)
    return false;

  for (int i = 0; i < size; i++) {
    Ctor c = signatureCtor(shape, i);

    if (!columnHasCtor(p, &c))
      return false;
  }

  return true;
}

static void matrixFree(Matrix *m) {
  for (int i = 0; i < m->count; i++)
    free(m->rows[i]);

  free(m->rows);
  m->rows = NULL;
  m->count = 0;
}

// Writes the row that remains once the first value is known to be built by `c`.
// Returns false when the row's first pattern is a different constructor.
static bool specializeRow(const Cell *row, int width, const Ctor *c,
                          Cell *out) {
  Cell head = row[0];

  if (head->kind == MATCH_PATTERN_WILDCARD) {
    for (int i = 0; i < c->arity; i++)
      out[i] = &wildcardPattern;
  } else if (patternHasCtor(head, c)) {
    for (int i = 0; i < c->arity; i++)
      out[i] = head->fields[i];
  } else {
    return false;
  }

  for (int i = 1; i < width; i++)
    out[c->arity + i - 1] = row[i];

  return true;
}

static Matrix specialize(const Matrix *p, const Ctor *c) {
  Matrix result = {.rows = (Cell **)allocate((size_t)p->count, sizeof(Cell *)),
                   .count = 0,
                   .width = p->width - 1 + c->arity};

  for (int i = 0; i < p->count; i++) {
    Cell *row = (Cell *)allocate((size_t)result.width, sizeof(Cell));

    if (specializeRow(p->rows[i], p->width, c, row))
      result.rows[result.count++] = row;
    else
      free(row);
  }

  return result;
}

// The rows that take any first value, without that column
static Matrix defaultMatrix(const Matrix *p) {
  Matrix result = {.rows = (Cell **)allocate((size_t)p->count, sizeof(Cell *)),
                   .count = 0,
                   .width = p->width - 1};

  for (int i = 0; i < p->count; i++) {
    if (p->rows[i][0]->kind != MATCH_PATTERN_WILDCARD)
      continue;

    Cell *row = (Cell *)allocate((size_t)result.width, sizeof(Cell));

    for (int j = 1; j < p->width; j++)
      row[j - 1] = p->rows[i][j];

    result.rows[result.count++] = row;
  }

  return result;
}

// The shapes of the columns after the first is replaced by the parts of `c`
static const MatchShape **
shapesAfterCtor(const Ctor *c, const MatchShape **shapes, int width) {
  const MatchShape **result = (const MatchShape **)allocate(
      (size_t)(width - 1 + c->arity), sizeof(const MatchShape *));

  for (int i = 0; i < c->arity; i++)
    result[i] = c->fieldShapes[i];

  for (int i = 1; i < width; i++)
    result[c->arity + i - 1] = shapes[i];

  return result;
}

static bool useful(const MatchShape **shapes, const Matrix *p, const Cell *q);

static bool usefulWithCtor(const MatchShape **shapes, const Matrix *p,
                           const Cell *q, const Ctor *c) {
  Matrix specialized = specialize(p, c);
  Cell *specializedRow =
      (Cell *)allocate((size_t)specialized.width, sizeof(Cell));
  const MatchShape **specializedShapes = shapesAfterCtor(c, shapes, p->width);

  specializeRow(q, p->width, c, specializedRow);

  bool result = useful(specializedShapes, &specialized, specializedRow);

  free(specializedShapes);
  free(specializedRow);
  matrixFree(&specialized);
  return result;
}

// Whether some value fits the row `q` and none of the rows of `p`
static bool useful(const MatchShape **shapes, const Matrix *p, const Cell *q) {
  if (p->width == 0)
    return p->count == 0;

  const MatchShape *shape = shapes[0];

  if (q[0]->kind != MATCH_PATTERN_WILDCARD) {
    Ctor c = ctorOfPattern(q[0], shape);
    return usefulWithCtor(shapes, p, q, &c);
  }

  if (signatureIsComplete(shape, p)) {
    for (int i = 0; i < signatureSize(shape); i++) {
      Ctor c = signatureCtor(shape, i);

      if (usefulWithCtor(shapes, p, q, &c))
        return true;
    }

    return false;
  }

  // The first column leaves some constructor out, so only the rows that take
  // any value can matter for the values built by the missing ones
  Matrix defaults = defaultMatrix(p);
  bool result = useful(shapes + 1, &defaults, q + 1);

  matrixFree(&defaults);
  return result;
}

static MatchWitness *newWitness(MatchWitnessKind kind) {
  MatchWitness *witness = (MatchWitness *)allocate(1, sizeof(MatchWitness));
  witness->kind = kind;
  return witness;
}

void matchWitnessFree(MatchWitness *witness) {
  if (witness == NULL)
    return;

  for (int i = 0; i < witness->fieldCount; i++)
    matchWitnessFree(witness->fields[i]);

  free(witness->fields);
  free(witness);
}

// The witness for a value built by `c`, taking ownership of its parts
static MatchWitness *witnessOfCtor(const Ctor *c, MatchWitness **parts) {
  MatchWitness *witness;

  if (c->kind == MATCH_PATTERN_BOOL) {
    witness = newWitness(MATCH_WITNESS_BOOL);
    witness->boolean = c->boolean;
  } else if (c->kind == MATCH_PATTERN_VARIANT) {
    witness = newWitness(MATCH_WITNESS_VARIANT);
    witness->variant = c->variant;
  } else {
    witness = newWitness(MATCH_WITNESS_PRODUCT);
    witness->fieldCount = c->arity;
    witness->fields =
        (MatchWitness **)allocate((size_t)c->arity, sizeof(MatchWitness *));

    for (int i = 0; i < c->arity; i++)
      witness->fields[i] = parts[i];
  }

  return witness;
}

// The first value that the first column leaves out. It is any value when the
// column names no constructor, or the shape has too many to list.
static MatchWitness *missingHead(const MatchShape *shape, const Matrix *p) {
  if (columnHasAnyCtor(p)) {
    for (int i = 0; i < signatureSize(shape); i++) {
      Ctor c = signatureCtor(shape, i);

      if (!columnHasCtor(p, &c))
        return witnessOfCtor(&c, NULL);
    }
  }

  return newWitness(MATCH_WITNESS_ANY);
}

static bool missing(const MatchShape **shapes, const Matrix *p,
                    MatchWitness **out);

static bool missingWithCtor(const MatchShape **shapes, const Matrix *p,
                            const Ctor *c, MatchWitness **out) {
  Matrix specialized = specialize(p, c);
  const MatchShape **specializedShapes = shapesAfterCtor(c, shapes, p->width);
  MatchWitness **parts = (MatchWitness **)allocate((size_t)specialized.width,
                                                   sizeof(MatchWitness *));

  bool found = missing(specializedShapes, &specialized, parts);

  if (found) {
    out[0] = witnessOfCtor(c, parts);

    for (int i = 1; i < p->width; i++)
      out[i] = parts[c->arity + i - 1];
  }

  free(parts);
  free(specializedShapes);
  matrixFree(&specialized);
  return found;
}

// Looks for a row of values that no row of `p` covers. `out` holds one witness
// for each column when it finds one.
static bool missing(const MatchShape **shapes, const Matrix *p,
                    MatchWitness **out) {
  if (p->width == 0)
    return p->count == 0;

  const MatchShape *shape = shapes[0];

  if (signatureIsComplete(shape, p)) {
    for (int i = 0; i < signatureSize(shape); i++) {
      Ctor c = signatureCtor(shape, i);

      if (missingWithCtor(shapes, p, &c, out))
        return true;
    }

    return false;
  }

  Matrix defaults = defaultMatrix(p);
  MatchWitness **rest =
      (MatchWitness **)allocate((size_t)defaults.width, sizeof(MatchWitness *));

  bool found = missing(shapes + 1, &defaults, rest);

  if (found) {
    out[0] = missingHead(shape, p);

    for (int i = 1; i < p->width; i++)
      out[i] = rest[i - 1];
  }

  free(rest);
  matrixFree(&defaults);
  return found;
}

// The first `count` patterns as rows of one cell
static Matrix matrixOfPatterns(const MatchPattern *const *patterns, int count) {
  Matrix result = {.rows = (Cell **)allocate((size_t)count, sizeof(Cell *)),
                   .count = count,
                   .width = 1};

  for (int i = 0; i < count; i++) {
    result.rows[i] = (Cell *)allocate(1, sizeof(Cell));
    result.rows[i][0] = patterns[i];
  }

  return result;
}

bool matchArmIsUseless(const MatchShape *shape,
                       const MatchPattern *const *patterns, int armIndex) {
  Matrix earlier = matrixOfPatterns(patterns, armIndex);
  const MatchShape *shapes[1] = {shape};
  Cell arm[1] = {patterns[armIndex]};

  bool result = !useful(shapes, &earlier, arm);

  matrixFree(&earlier);
  return result;
}

MatchWitness *matchFindMissing(const MatchShape *shape,
                               const MatchPattern *const *patterns, int count) {
  Matrix all = matrixOfPatterns(patterns, count);
  const MatchShape *shapes[1] = {shape};
  MatchWitness *out[1] = {NULL};

  bool found = missing(shapes, &all, out);

  matrixFree(&all);
  return found ? out[0] : NULL;
}
