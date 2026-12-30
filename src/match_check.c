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
  // For a list: whether it stands for every length from `arity` up, and the
  // shape of each of its items
  bool open;
  const MatchShape *item;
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

// Sets the parts of a variant's constructor, which are the values it holds
static void variantParts(const MatchShape *shape, int variant, Ctor *c) {
  if (shape->variantFieldCounts == NULL)
    return;

  c->arity = shape->variantFieldCounts[variant];
  c->fieldShapes = shape->variantFields[variant];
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
  } else if (pattern->kind == MATCH_PATTERN_VARIANT) {
    variantParts(shape, pattern->variant, &c);
  } else if (pattern->kind == MATCH_PATTERN_LIST) {
    c.arity = pattern->fieldCount;
    c.item = shape->fields[0];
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
  case MATCH_PATTERN_LIST:
    // A list pattern with a rest fits every length from its item count up. The
    // lengths of the constructors stop at the longest pattern, so that one
    // stands for all longer lists.
    if (pattern->hasRest)
      return c->arity >= pattern->fieldCount;

    return !c->open && c->arity == pattern->fieldCount;
  case MATCH_PATTERN_WILDCARD:
    return false;
  }

  return false;
}

// The most items that a list pattern in the first column names
static int columnListMax(const Matrix *p, const MatchPattern *extra) {
  int max = 0;

  for (int i = 0; i < p->count; i++) {
    if (p->rows[i][0]->kind == MATCH_PATTERN_LIST &&
        p->rows[i][0]->fieldCount > max)
      max = p->rows[i][0]->fieldCount;
  }

  if (extra != NULL && extra->kind == MATCH_PATTERN_LIST &&
      extra->fieldCount > max)
    max = extra->fieldCount;

  return max;
}

// The number of constructors that together build every value of the shape, or
// 0 when there are too many to list
static int signatureSize(const MatchShape *shape, int listMax) {
  switch (shape->kind) {
  case MATCH_SHAPE_BOOL:
    return 2;
  case MATCH_SHAPE_VARIANTS:
    return shape->variantCount;
  case MATCH_SHAPE_PRODUCT:
    return 1;
  case MATCH_SHAPE_LIST:
    // Each length up to the longest pattern, and one for all longer lists
    return listMax + 2;
  case MATCH_SHAPE_OPEN:
    return 0;
  }

  return 0;
}

static Ctor signatureCtor(const MatchShape *shape, int index, int listMax) {
  Ctor c = {.arity = 0, .fieldShapes = NULL};

  if (shape->kind == MATCH_SHAPE_BOOL) {
    c.kind = MATCH_PATTERN_BOOL;
    c.boolean = index == 1;
  } else if (shape->kind == MATCH_SHAPE_VARIANTS) {
    c.kind = MATCH_PATTERN_VARIANT;
    c.variant = index;
    variantParts(shape, index, &c);
  } else if (shape->kind == MATCH_SHAPE_LIST) {
    c.kind = MATCH_PATTERN_LIST;
    c.arity = index;
    c.open = index == listMax + 1;
    c.item = shape->fields[0];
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
static bool signatureIsComplete(const MatchShape *shape, const Matrix *p,
                                int listMax) {
  int size = signatureSize(shape, listMax);

  if (size == 0)
    return false;

  for (int i = 0; i < size; i++) {
    Ctor c = signatureCtor(shape, i, listMax);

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
    // A list pattern with a rest has fewer items than a longer list
    for (int i = 0; i < c->arity; i++)
      out[i] = i < head->fieldCount ? head->fields[i] : &wildcardPattern;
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
    result[i] = c->kind == MATCH_PATTERN_LIST ? c->item : c->fieldShapes[i];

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
  int listMax = shape->kind == MATCH_SHAPE_LIST ? columnListMax(p, q[0]) : 0;

  if (q[0]->kind == MATCH_PATTERN_LIST && q[0]->hasRest) {
    // It fits lists of every length from its item count up
    for (int length = q[0]->fieldCount; length <= listMax + 1; length++) {
      Ctor c = signatureCtor(shape, length, listMax);

      if (usefulWithCtor(shapes, p, q, &c))
        return true;
    }

    return false;
  }

  if (q[0]->kind != MATCH_PATTERN_WILDCARD) {
    Ctor c = ctorOfPattern(q[0], shape);
    return usefulWithCtor(shapes, p, q, &c);
  }

  if (signatureIsComplete(shape, p, listMax)) {
    for (int i = 0; i < signatureSize(shape, listMax); i++) {
      Ctor c = signatureCtor(shape, i, listMax);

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
    witness->fieldCount = c->arity;
    witness->fields =
        (MatchWitness **)allocate((size_t)c->arity, sizeof(MatchWitness *));

    for (int i = 0; i < c->arity; i++)
      witness->fields[i] =
          parts != NULL ? parts[i] : newWitness(MATCH_WITNESS_ANY);
  } else if (c->kind == MATCH_PATTERN_LIST) {
    witness = newWitness(MATCH_WITNESS_LIST);
    witness->fieldCount = c->arity;
    witness->open = c->open;
    witness->fields =
        (MatchWitness **)allocate((size_t)c->arity, sizeof(MatchWitness *));

    for (int i = 0; i < c->arity; i++)
      witness->fields[i] =
          parts != NULL ? parts[i] : newWitness(MATCH_WITNESS_ANY);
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
static MatchWitness *missingHead(const MatchShape *shape, const Matrix *p,
                                 int listMax) {
  if (columnHasAnyCtor(p)) {
    for (int i = 0; i < signatureSize(shape, listMax); i++) {
      Ctor c = signatureCtor(shape, i, listMax);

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
  int listMax = shape->kind == MATCH_SHAPE_LIST ? columnListMax(p, NULL) : 0;

  if (signatureIsComplete(shape, p, listMax)) {
    for (int i = 0; i < signatureSize(shape, listMax); i++) {
      Ctor c = signatureCtor(shape, i, listMax);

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
    out[0] = missingHead(shape, p, listMax);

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

static void patternFree(MatchPattern *pattern) {
  for (int i = 0; i < pattern->fieldCount; i++)
    patternFree((MatchPattern *)pattern->fields[i]);

  free((void *)pattern->fields);
  free(pattern);
}

// The pattern that covers a missing value
static MatchPattern *patternOfWitness(const MatchWitness *witness) {
  MatchPattern *pattern = (MatchPattern *)allocate(1, sizeof(MatchPattern));

  switch (witness->kind) {
  case MATCH_WITNESS_ANY:
    pattern->kind = MATCH_PATTERN_WILDCARD;
    break;
  case MATCH_WITNESS_BOOL:
    pattern->kind = MATCH_PATTERN_BOOL;
    break;
  case MATCH_WITNESS_VARIANT:
    pattern->kind = MATCH_PATTERN_VARIANT;
    break;
  case MATCH_WITNESS_PRODUCT:
    pattern->kind = MATCH_PATTERN_PRODUCT;
    break;
  case MATCH_WITNESS_LIST:
    pattern->kind = MATCH_PATTERN_LIST;
    break;
  }

  const MatchPattern **fields = (const MatchPattern **)allocate(
      (size_t)witness->fieldCount, sizeof(const MatchPattern *));

  for (int i = 0; i < witness->fieldCount; i++)
    fields[i] = patternOfWitness(witness->fields[i]);

  pattern->boolean = witness->boolean;
  pattern->variant = witness->variant;
  pattern->hasRest = witness->open;
  pattern->fieldCount = witness->fieldCount;
  pattern->fields = fields;
  return pattern;
}

// The next missing value. `found` is how many came before it.
static MatchWitness *nextMissing(const MatchShape *shape,
                                 const MatchPattern *const *patterns, int count,
                                 int found) {
  bool isListed =
      shape->kind == MATCH_SHAPE_BOOL || shape->kind == MATCH_SHAPE_VARIANTS;

  // With nothing written, any value is missing, which says less than each one
  if (count == 0 && isListed) {
    // `true` is the last constructor of a bool, and the one written first
    int index = shape->kind == MATCH_SHAPE_BOOL ? 1 - found : found;

    if (found >= signatureSize(shape, 0))
      return NULL;

    Ctor c = signatureCtor(shape, index, 0);
    return witnessOfCtor(&c, NULL);
  }

  return matchFindMissing(shape, patterns, count + found);
}

bool matchForEachMissing(const MatchShape *shape,
                         const MatchPattern *const *patterns, int count,
                         int max, MatchWitnessVisitor visit, void *context) {
  const MatchPattern **all = (const MatchPattern **)allocate(
      (size_t)(count + max), sizeof(const MatchPattern *));
  MatchWitness **witnesses =
      (MatchWitness **)allocate((size_t)max, sizeof(MatchWitness *));
  int found = 0;
  MatchWitness *next;

  for (int i = 0; i < count; i++)
    all[i] = patterns[i];

  while ((next = nextMissing(shape, all, count, found)) != NULL &&
         found < max) {
    all[count + found] = patternOfWitness(next);
    witnesses[found++] = next;
  }

  bool isWhole = next == NULL;

  matchWitnessFree(next);

  for (int i = 0; i < found; i++) {
    if (isWhole)
      visit(witnesses[i], context);

    matchWitnessFree(witnesses[i]);
    patternFree((MatchPattern *)all[count + i]);
  }

  free(witnesses);
  free(all);
  return isWhole;
}
