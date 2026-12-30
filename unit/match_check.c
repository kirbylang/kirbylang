#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "../src/match_check.h"

static const MatchShape boolShape = {.kind = MATCH_SHAPE_BOOL};
static const MatchShape openShape = {.kind = MATCH_SHAPE_OPEN};

static const MatchPattern wildcard = {.kind = MATCH_PATTERN_WILDCARD};
static const MatchPattern yes = {.kind = MATCH_PATTERN_BOOL, .boolean = true};
static const MatchPattern no = {.kind = MATCH_PATTERN_BOOL, .boolean = false};

static MatchPattern integer(uint64_t bits) {
  MatchPattern p = {.kind = MATCH_PATTERN_VALUE};
  p.value.kind = MATCH_VALUE_INTEGER;
  p.value.as.integer = bits;
  return p;
}

static MatchPattern floating(double number) {
  MatchPattern p = {.kind = MATCH_PATTERN_VALUE};
  p.value.kind = MATCH_VALUE_FLOAT;
  p.value.as.floating = number;
  return p;
}

static MatchPattern string(const char *chars) {
  MatchPattern p = {.kind = MATCH_PATTERN_VALUE};
  p.value.kind = MATCH_VALUE_STRING;
  p.value.as.string.chars = chars;
  p.value.as.string.length = (int)strlen(chars);
  return p;
}

static MatchPattern identity(const void *which) {
  MatchPattern p = {.kind = MATCH_PATTERN_VALUE};
  p.value.kind = MATCH_VALUE_IDENTITY;
  p.value.as.identity = which;
  return p;
}

static const MatchShape variantsShape = {.kind = MATCH_SHAPE_VARIANTS,
                                         .variantCount = 3};

static MatchPattern variant(int which) {
  MatchPattern p = {.kind = MATCH_PATTERN_VARIANT, .variant = which};
  return p;
}

static MatchWitness *missingOf(const MatchShape *shape,
                               const MatchPattern *const *patterns, int count) {
  return matchFindMissing(shape, patterns, count);
}

static void test_bool_with_only_true_misses_false(void) {
  const MatchPattern *arms[] = {&yes};
  MatchWitness *witness = missingOf(&boolShape, arms, 1);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_BOOL);
  assert(witness->boolean == false);

  matchWitnessFree(witness);
}

static void test_bool_with_only_false_misses_true(void) {
  const MatchPattern *arms[] = {&no};
  MatchWitness *witness = missingOf(&boolShape, arms, 1);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_BOOL);
  assert(witness->boolean == true);

  matchWitnessFree(witness);
}

static void test_bool_with_true_and_false_misses_nothing(void) {
  const MatchPattern *arms[] = {&yes, &no};

  assert(missingOf(&boolShape, arms, 2) == NULL);
}

static void test_bool_with_a_wildcard_misses_nothing(void) {
  const MatchPattern *arms[] = {&yes, &wildcard};

  assert(missingOf(&boolShape, arms, 2) == NULL);
}

static void test_a_wildcard_after_true_and_false_is_useless(void) {
  const MatchPattern *arms[] = {&yes, &no, &wildcard};

  assert(matchArmIsUseless(&boolShape, arms, 0) == false);
  assert(matchArmIsUseless(&boolShape, arms, 1) == false);
  assert(matchArmIsUseless(&boolShape, arms, 2) == true);
}

static void test_a_wildcard_before_anything_makes_the_rest_useless(void) {
  const MatchPattern *arms[] = {&wildcard, &yes};

  assert(matchArmIsUseless(&boolShape, arms, 1) == true);
}

static void test_numbers_need_a_wildcard(void) {
  MatchPattern one = integer(1);
  MatchPattern two = integer(2);
  const MatchPattern *arms[] = {&one, &two};
  MatchWitness *witness = missingOf(&openShape, arms, 2);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_ANY);

  matchWitnessFree(witness);
}

static void test_numbers_with_a_wildcard_miss_nothing(void) {
  MatchPattern one = integer(1);
  const MatchPattern *arms[] = {&one, &wildcard};

  assert(missingOf(&openShape, arms, 2) == NULL);
}

static void test_a_repeated_number_is_useless(void) {
  MatchPattern one = integer(1);
  MatchPattern two = integer(2);
  MatchPattern oneAgain = integer(1);
  const MatchPattern *arms[] = {&one, &two, &oneAgain};

  assert(matchArmIsUseless(&openShape, arms, 1) == false);
  assert(matchArmIsUseless(&openShape, arms, 2) == true);
}

static void test_a_number_after_a_wildcard_is_useless(void) {
  MatchPattern one = integer(1);
  const MatchPattern *arms[] = {&wildcard, &one};

  assert(matchArmIsUseless(&openShape, arms, 1) == true);
}

static void test_a_wildcard_after_numbers_is_not_useless(void) {
  MatchPattern one = integer(1);
  const MatchPattern *arms[] = {&one, &wildcard};

  assert(matchArmIsUseless(&openShape, arms, 1) == false);
}

static void test_floats_are_the_same_value_when_they_are_equal(void) {
  MatchPattern zero = floating(0.0);
  MatchPattern negativeZero = floating(-0.0);
  MatchPattern half = floating(0.5);
  MatchPattern halfAgain = floating(0.50);
  const MatchPattern *arms[] = {&zero, &negativeZero, &half, &halfAgain};

  assert(matchArmIsUseless(&openShape, arms, 1) == true);
  assert(matchArmIsUseless(&openShape, arms, 2) == false);
  assert(matchArmIsUseless(&openShape, arms, 3) == true);
}

static void test_strings_are_the_same_value_when_the_text_is_equal(void) {
  MatchPattern stop = string("stop");
  MatchPattern stopAgain = string("stop");
  MatchPattern stopped = string("stopped");
  MatchPattern sto = string("sto");
  const MatchPattern *arms[] = {&stop, &stopAgain, &stopped, &sto};

  assert(matchArmIsUseless(&openShape, arms, 1) == true);
  assert(matchArmIsUseless(&openShape, arms, 2) == false);
  assert(matchArmIsUseless(&openShape, arms, 3) == false);
}

// A value of two bools, such as a tuple
static const MatchShape *const pairFields[] = {&boolShape, &boolShape};
static const MatchShape pairShape = {
    .kind = MATCH_SHAPE_PRODUCT, .fieldCount = 2, .fields = pairFields};

static MatchPattern pair(const MatchPattern *first,
                         const MatchPattern *second) {
  static const MatchPattern *fieldStore[16][2];
  static int next = 0;

  fieldStore[next][0] = first;
  fieldStore[next][1] = second;

  MatchPattern p = {.kind = MATCH_PATTERN_PRODUCT,
                    .fieldCount = 2,
                    .fields = fieldStore[next]};
  next++;
  return p;
}

static void test_a_pair_names_what_is_missing_in_each_part(void) {
  MatchPattern yesAny = pair(&yes, &wildcard);
  MatchPattern anyYes = pair(&wildcard, &yes);
  const MatchPattern *arms[] = {&yesAny, &anyYes};
  MatchWitness *witness = missingOf(&pairShape, arms, 2);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_PRODUCT);
  assert(witness->fieldCount == 2);
  assert(witness->fields[0]->kind == MATCH_WITNESS_BOOL);
  assert(witness->fields[0]->boolean == false);
  assert(witness->fields[1]->kind == MATCH_WITNESS_BOOL);
  assert(witness->fields[1]->boolean == false);

  matchWitnessFree(witness);
}

static void test_a_pair_is_covered_when_every_combination_is_named(void) {
  MatchPattern yesYes = pair(&yes, &yes);
  MatchPattern yesNo = pair(&yes, &no);
  MatchPattern noAny = pair(&no, &wildcard);
  const MatchPattern *arms[] = {&yesYes, &yesNo, &noAny};

  assert(missingOf(&pairShape, arms, 3) == NULL);
}

static void test_a_pair_of_wildcards_covers_every_pair(void) {
  MatchPattern anyAny = pair(&wildcard, &wildcard);
  const MatchPattern *arms[] = {&anyAny};

  assert(missingOf(&pairShape, arms, 1) == NULL);
}

static void test_a_pair_inside_an_earlier_pair_is_useless(void) {
  MatchPattern yesAny = pair(&yes, &wildcard);
  MatchPattern yesNo = pair(&yes, &no);
  MatchPattern noNo = pair(&no, &no);
  const MatchPattern *arms[] = {&yesAny, &yesNo, &noNo};

  assert(matchArmIsUseless(&pairShape, arms, 1) == true);
  assert(matchArmIsUseless(&pairShape, arms, 2) == false);
}

static void test_a_pair_is_useless_when_earlier_pairs_cover_it_together(void) {
  MatchPattern yesAny = pair(&yes, &wildcard);
  MatchPattern noAny = pair(&no, &wildcard);
  MatchPattern anyNo = pair(&wildcard, &no);
  const MatchPattern *arms[] = {&yesAny, &noAny, &anyNo};

  assert(matchArmIsUseless(&pairShape, arms, 2) == true);
}

static void test_identity_values_are_never_the_same_as_each_other(void) {
  int first = 0, second = 0;
  MatchPattern a = identity(&first);
  MatchPattern b = identity(&second);
  const MatchPattern *arms[] = {&a, &b};

  assert(matchArmIsUseless(&openShape, arms, 0) == false);
  assert(matchArmIsUseless(&openShape, arms, 1) == false);
}

static void test_identity_values_need_a_wildcard(void) {
  int first = 0;
  MatchPattern a = identity(&first);
  const MatchPattern *arms[] = {&a};
  MatchWitness *witness = missingOf(&openShape, arms, 1);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_ANY);

  matchWitnessFree(witness);
}

static void test_an_identity_value_after_a_wildcard_is_useless(void) {
  int first = 0;
  MatchPattern a = identity(&first);
  const MatchPattern *arms[] = {&wildcard, &a};

  assert(matchArmIsUseless(&openShape, arms, 1) == true);
}

static void test_variants_name_the_first_one_that_is_missing(void) {
  MatchPattern first = variant(0);
  MatchPattern third = variant(2);
  const MatchPattern *arms[] = {&first, &third};
  MatchWitness *witness = missingOf(&variantsShape, arms, 2);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_VARIANT);
  assert(witness->variant == 1);

  matchWitnessFree(witness);
}

static void test_every_variant_misses_nothing(void) {
  MatchPattern first = variant(0), second = variant(1), third = variant(2);
  const MatchPattern *arms[] = {&first, &second, &third};

  assert(missingOf(&variantsShape, arms, 3) == NULL);
}

static void test_a_wildcard_covers_the_variants_left_out(void) {
  MatchPattern first = variant(0);
  const MatchPattern *arms[] = {&first, &wildcard};

  assert(missingOf(&variantsShape, arms, 2) == NULL);
  assert(matchArmIsUseless(&variantsShape, arms, 1) == false);
}

static void test_a_repeated_variant_is_useless(void) {
  MatchPattern first = variant(0), again = variant(0), second = variant(1);
  const MatchPattern *arms[] = {&first, &again, &second};

  assert(matchArmIsUseless(&variantsShape, arms, 0) == false);
  assert(matchArmIsUseless(&variantsShape, arms, 1) == true);
  assert(matchArmIsUseless(&variantsShape, arms, 2) == false);
}

static void test_a_wildcard_after_every_variant_is_useless(void) {
  MatchPattern first = variant(0), second = variant(1), third = variant(2);
  const MatchPattern *arms[] = {&first, &second, &third, &wildcard};

  assert(matchArmIsUseless(&variantsShape, arms, 3) == true);
}

// A list of bools
static const MatchShape *const listFields[] = {&boolShape};
static const MatchShape listShape = {
    .kind = MATCH_SHAPE_LIST, .fieldCount = 1, .fields = listFields};

static MatchPattern list(const MatchPattern *const *items, int count,
                         bool hasRest) {
  MatchPattern p = {.kind = MATCH_PATTERN_LIST,
                    .fieldCount = count,
                    .hasRest = hasRest,
                    .fields = items};
  return p;
}

static void test_an_empty_list_and_a_list_with_a_rest_cover_every_list(void) {
  const MatchPattern *one[] = {&wildcard};
  MatchPattern empty = list(NULL, 0, false);
  MatchPattern nonEmpty = list(one, 1, true);
  const MatchPattern *arms[] = {&empty, &nonEmpty};

  assert(missingOf(&listShape, arms, 2) == NULL);
}

static void test_only_the_empty_list_misses_every_longer_list(void) {
  MatchPattern empty = list(NULL, 0, false);
  const MatchPattern *arms[] = {&empty};
  MatchWitness *w = missingOf(&listShape, arms, 1);

  assert(w != NULL && w->kind == MATCH_WITNESS_LIST);
  assert(w->fieldCount == 1 && w->open == true);
  matchWitnessFree(w);
}

static void test_a_missing_length_is_named(void) {
  const MatchPattern *two[] = {&wildcard, &wildcard};
  MatchPattern empty = list(NULL, 0, false);
  MatchPattern atLeastTwo = list(two, 2, true);
  const MatchPattern *arms[] = {&empty, &atLeastTwo};
  MatchWitness *w = missingOf(&listShape, arms, 2);

  assert(w != NULL && w->kind == MATCH_WITNESS_LIST);
  assert(w->fieldCount == 1 && w->open == false);
  matchWitnessFree(w);
}

static void test_items_of_a_list_are_checked(void) {
  const MatchPattern *trueFirst[] = {&yes};
  MatchPattern empty = list(NULL, 0, false);
  MatchPattern startsTrue = list(trueFirst, 1, true);
  const MatchPattern *arms[] = {&empty, &startsTrue};
  MatchWitness *w = missingOf(&listShape, arms, 2);

  assert(w != NULL && w->kind == MATCH_WITNESS_LIST);
  assert(w->fieldCount == 1 && w->fields[0]->kind == MATCH_WITNESS_BOOL);
  assert(w->fields[0]->boolean == false);
  matchWitnessFree(w);
}

static void test_a_list_after_lists_that_cover_it_is_useless(void) {
  const MatchPattern *one[] = {&wildcard};
  const MatchPattern *two[] = {&wildcard, &wildcard};
  MatchPattern empty = list(NULL, 0, false);
  MatchPattern nonEmpty = list(one, 1, true);
  MatchPattern pairOfItems = list(two, 2, false);
  const MatchPattern *arms[] = {&empty, &nonEmpty, &pairOfItems};

  assert(matchArmIsUseless(&listShape, arms, 1) == false);
  assert(matchArmIsUseless(&listShape, arms, 2) == true);
}

static void test_a_repeated_list_pattern_is_useless(void) {
  const MatchPattern *one[] = {&yes};
  MatchPattern first = list(one, 1, false);
  MatchPattern again = list(one, 1, false);
  const MatchPattern *arms[] = {&first, &again};

  assert(matchArmIsUseless(&listShape, arms, 1) == true);
}

static void
test_a_longer_list_pattern_is_not_covered_by_a_shorter_exact_one(void) {
  const MatchPattern *one[] = {&wildcard};
  const MatchPattern *two[] = {&wildcard, &wildcard};
  MatchPattern single = list(one, 1, false);
  MatchPattern atLeastOne = list(one, 1, true);
  MatchPattern pairOfItems = list(two, 2, false);
  const MatchPattern *arms[] = {&single, &pairOfItems, &atLeastOne};

  assert(matchArmIsUseless(&listShape, arms, 2) == false);
}

// An enum with `Circle(bool)`, `Pair(bool, bool)` and `Empty`
static const MatchShape *const circleParts[] = {&boolShape};
static const MatchShape *const pairParts[] = {&boolShape, &boolShape};
static const MatchShape *const *const shapeVariantParts[] = {circleParts,
                                                             pairParts, NULL};
static const int shapeVariantCounts[] = {1, 2, 0};
static const MatchShape shapeWithValues = {.kind = MATCH_SHAPE_VARIANTS,
                                           .variantCount = 3,
                                           .variantFieldCounts =
                                               shapeVariantCounts,
                                           .variantFields = shapeVariantParts};

static MatchPattern variantOf(int which, const MatchPattern *const *items,
                              int count) {
  MatchPattern p = {.kind = MATCH_PATTERN_VARIANT,
                    .variant = which,
                    .fieldCount = count,
                    .fields = items};
  return p;
}

static void test_a_variant_with_values_misses_the_values_left_out(void) {
  const MatchPattern *items[] = {&yes};
  MatchPattern circle = variantOf(0, items, 1);
  MatchPattern empty = variant(2);
  const MatchPattern *pairWild[] = {&wildcard, &wildcard};
  MatchPattern pair = variantOf(1, pairWild, 2);
  const MatchPattern *arms[] = {&circle, &pair, &empty};
  MatchWitness *witness = missingOf(&shapeWithValues, arms, 3);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_VARIANT);
  assert(witness->variant == 0);
  assert(witness->fieldCount == 1);
  assert(witness->fields[0]->kind == MATCH_WITNESS_BOOL);
  assert(witness->fields[0]->boolean == false);

  matchWitnessFree(witness);
}

static void test_a_witness_for_a_variant_with_values_holds_one_part_each(void) {
  const MatchPattern *items[] = {&yes, &wildcard};
  MatchPattern pair = variantOf(1, items, 2);
  const MatchPattern *arms[] = {&pair};
  MatchWitness *witness = missingOf(&shapeWithValues, arms, 1);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_VARIANT);
  assert(witness->variant == 0);
  assert(witness->fieldCount == 1);
  assert(witness->fields[0]->kind == MATCH_WITNESS_ANY);

  matchWitnessFree(witness);
}

static void test_values_of_a_variant_are_covered_together(void) {
  const MatchPattern *yesItem[] = {&yes};
  const MatchPattern *noItem[] = {&no};
  const MatchPattern *pairYes[] = {&yes, &wildcard};
  const MatchPattern *pairNo[] = {&no, &wildcard};
  MatchPattern circleYes = variantOf(0, yesItem, 1);
  MatchPattern circleNo = variantOf(0, noItem, 1);
  MatchPattern pairA = variantOf(1, pairYes, 2);
  MatchPattern pairB = variantOf(1, pairNo, 2);
  MatchPattern empty = variant(2);
  const MatchPattern *arms[] = {&circleYes, &circleNo, &pairA, &pairB, &empty};

  assert(missingOf(&shapeWithValues, arms, 5) == NULL);
}

static void test_a_variant_with_values_after_a_wildcard_value_is_useless(void) {
  const MatchPattern *anyItem[] = {&wildcard};
  const MatchPattern *yesItem[] = {&yes};
  MatchPattern circleAny = variantOf(0, anyItem, 1);
  MatchPattern circleYes = variantOf(0, yesItem, 1);
  const MatchPattern *arms[] = {&circleAny, &circleYes};

  assert(matchArmIsUseless(&shapeWithValues, arms, 1) == true);
}

static void test_a_variant_with_other_values_is_not_useless(void) {
  const MatchPattern *yesItem[] = {&yes};
  const MatchPattern *noItem[] = {&no};
  MatchPattern circleYes = variantOf(0, yesItem, 1);
  MatchPattern circleNo = variantOf(0, noItem, 1);
  const MatchPattern *arms[] = {&circleYes, &circleNo};

  assert(matchArmIsUseless(&shapeWithValues, arms, 1) == false);
}

// `Link(bool, Chain)` and `End`, where a chain holds a chain
static const MatchShape chainShape;
static const MatchShape *const linkParts[] = {&boolShape, &chainShape};
static const MatchShape *const *const chainVariantParts[] = {linkParts, NULL};
static const int chainVariantCounts[] = {2, 0};
static const MatchShape chainShape = {.kind = MATCH_SHAPE_VARIANTS,
                                      .variantCount = 2,
                                      .variantFieldCounts = chainVariantCounts,
                                      .variantFields = chainVariantParts};

static void test_a_variant_that_holds_its_own_enum_names_the_missing_end(void) {
  MatchPattern end = variant(1);
  const MatchPattern *endItem[] = {&wildcard, &end};
  MatchPattern linkToEnd = variantOf(0, endItem, 2);
  const MatchPattern *arms[] = {&linkToEnd, &end};
  MatchWitness *witness = missingOf(&chainShape, arms, 2);

  assert(witness != NULL);
  assert(witness->kind == MATCH_WITNESS_VARIANT);
  assert(witness->variant == 0);
  assert(witness->fieldCount == 2);
  assert(witness->fields[0]->kind == MATCH_WITNESS_ANY);
  assert(witness->fields[1]->kind == MATCH_WITNESS_VARIANT);
  assert(witness->fields[1]->variant == 0);

  matchWitnessFree(witness);
}

static void test_a_chain_is_covered_by_a_link_of_anything_and_an_end(void) {
  MatchPattern end = variant(1);
  const MatchPattern *anyItems[] = {&wildcard, &wildcard};
  MatchPattern link = variantOf(0, anyItems, 2);
  const MatchPattern *arms[] = {&link, &end};

  assert(missingOf(&chainShape, arms, 2) == NULL);
}

typedef struct {
  MatchWitness first;
  MatchWitness second;
  int count;
} Missing;

// Keeps what the tests look at of the first two missing values
static void keepMissing(const MatchWitness *witness, void *context) {
  Missing *missing = context;

  if (missing->count == 0) {
    missing->first = *witness;
  } else if (missing->count == 1) {
    missing->second = *witness;
  }

  missing->count++;
}

static void keepVariant(const MatchWitness *witness, void *context) {
  int *next = context;

  assert(witness->kind == MATCH_WITNESS_VARIANT);
  assert(witness->variant == *next);
  (*next)++;
}

static void test_each_missing_of_a_bool_with_only_true_is_false(void) {
  const MatchPattern *arms[] = {&yes};
  Missing missing = {0};

  assert(matchForEachMissing(&boolShape, arms, 1, 256, keepMissing, &missing));

  assert(missing.count == 1);
  assert(missing.first.kind == MATCH_WITNESS_BOOL);
  assert(missing.first.boolean == false);
}

static void test_each_missing_of_a_bool_with_no_arms_starts_with_true(void) {
  Missing missing = {0};

  assert(matchForEachMissing(&boolShape, NULL, 0, 256, keepMissing, &missing));

  assert(missing.count == 2);
  assert(missing.first.boolean == true);
  assert(missing.second.boolean == false);
}

static void test_each_missing_of_an_enum_with_no_arms_is_in_order(void) {
  int next = 0;

  assert(matchForEachMissing(&variantsShape, NULL, 0, 256, keepVariant, &next));

  assert(next == 3);
}

static void checkPairPart(const MatchWitness *witness, void *context) {
  int *count = context;

  // First what is missing whatever the second part is, then the rest
  assert(witness->kind == MATCH_WITNESS_PRODUCT);
  assert(witness->fields[0]->boolean == (*count == 1));
  assert(witness->fields[1]->kind ==
         (*count == 0 ? MATCH_WITNESS_ANY : MATCH_WITNESS_BOOL));
  (*count)++;
}

static void test_each_missing_of_a_pair_covers_the_rest_together(void) {
  MatchPattern yesYes = pair(&yes, &yes);
  const MatchPattern *arms[] = {&yesYes};
  int count = 0;

  assert(matchForEachMissing(&pairShape, arms, 1, 256, checkPairPart, &count));

  assert(count == 2);
}

static void test_each_missing_of_numbers_is_one_wildcard(void) {
  MatchPattern one = integer(1);
  const MatchPattern *arms[] = {&one};
  Missing missing = {0};

  assert(matchForEachMissing(&openShape, arms, 1, 256, keepMissing, &missing));

  assert(missing.count == 1);
  assert(missing.first.kind == MATCH_WITNESS_ANY);
}

static void test_each_missing_after_an_empty_list_is_any_longer_list(void) {
  MatchPattern empty = list(NULL, 0, false);
  const MatchPattern *arms[] = {&empty};
  Missing missing = {0};

  assert(matchForEachMissing(&listShape, arms, 1, 256, keepMissing, &missing));

  assert(missing.count == 1);
  assert(missing.first.kind == MATCH_WITNESS_LIST);
  assert(missing.first.fieldCount == 1);
  assert(missing.first.open);
}

static void test_more_missing_than_the_limit_gives_none(void) {
  const MatchShape sizes = {.kind = MATCH_SHAPE_VARIANTS, .variantCount = 257};
  Missing missing = {0};

  assert(!matchForEachMissing(&sizes, NULL, 0, 256, keepMissing, &missing));

  assert(missing.count == 0);
}

int main(void) {
  test_bool_with_only_true_misses_false();
  test_bool_with_only_false_misses_true();
  test_bool_with_true_and_false_misses_nothing();
  test_bool_with_a_wildcard_misses_nothing();
  test_a_wildcard_after_true_and_false_is_useless();
  test_a_wildcard_before_anything_makes_the_rest_useless();
  test_numbers_need_a_wildcard();
  test_numbers_with_a_wildcard_miss_nothing();
  test_a_repeated_number_is_useless();
  test_a_number_after_a_wildcard_is_useless();
  test_a_wildcard_after_numbers_is_not_useless();
  test_floats_are_the_same_value_when_they_are_equal();
  test_strings_are_the_same_value_when_the_text_is_equal();
  test_a_pair_names_what_is_missing_in_each_part();
  test_a_pair_is_covered_when_every_combination_is_named();
  test_a_pair_of_wildcards_covers_every_pair();
  test_a_pair_inside_an_earlier_pair_is_useless();
  test_a_pair_is_useless_when_earlier_pairs_cover_it_together();
  test_variants_name_the_first_one_that_is_missing();
  test_every_variant_misses_nothing();
  test_a_wildcard_covers_the_variants_left_out();
  test_a_repeated_variant_is_useless();
  test_a_wildcard_after_every_variant_is_useless();
  test_identity_values_are_never_the_same_as_each_other();
  test_identity_values_need_a_wildcard();
  test_an_identity_value_after_a_wildcard_is_useless();
  test_an_empty_list_and_a_list_with_a_rest_cover_every_list();
  test_only_the_empty_list_misses_every_longer_list();
  test_a_missing_length_is_named();
  test_items_of_a_list_are_checked();
  test_a_list_after_lists_that_cover_it_is_useless();
  test_a_repeated_list_pattern_is_useless();
  test_a_longer_list_pattern_is_not_covered_by_a_shorter_exact_one();
  test_a_variant_with_values_misses_the_values_left_out();
  test_a_witness_for_a_variant_with_values_holds_one_part_each();
  test_values_of_a_variant_are_covered_together();
  test_a_variant_with_values_after_a_wildcard_value_is_useless();
  test_a_variant_with_other_values_is_not_useless();
  test_a_variant_that_holds_its_own_enum_names_the_missing_end();
  test_a_chain_is_covered_by_a_link_of_anything_and_an_end();
  test_each_missing_of_a_bool_with_only_true_is_false();
  test_each_missing_of_a_bool_with_no_arms_starts_with_true();
  test_each_missing_of_an_enum_with_no_arms_is_in_order();
  test_each_missing_of_a_pair_covers_the_rest_together();
  test_each_missing_of_numbers_is_one_wildcard();
  test_each_missing_after_an_empty_list_is_any_longer_list();
  test_more_missing_than_the_limit_gives_none();

  printf("All match check tests passed\n");
  return 0;
}
