#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>

#include "../src/lsp_text_range.h"
#include "../src/token.h"

static bool positionIs(LspTextPosition position, int line, int character) {
  return position.line == line && position.character == character;
}

static bool rangeIs(LspTextRange range, int startLine, int startCharacter,
                    int endLine, int endCharacter) {
  return positionIs(range.start, startLine, startCharacter) &&
         positionIs(range.end, endLine, endCharacter);
}

static const char *const shop = "fun main() {\n"
                                "  let total = price * 2;\n"
                                "}\n";

/* Positions */

static void test_a_column_in_plain_text_is_the_same_number(void) {
  assert(positionIs(lspTextPositionFromBytes("let total = 3;", 0, 10), 0, 10));
}

static void test_a_position_on_a_later_line_counts_from_that_line(void) {
  assert(positionIs(lspTextPositionFromBytes(shop, 1, 6), 1, 6));
}

static void test_a_two_byte_character_is_one_unit(void) {
  // "é" is the bytes 7 and 8
  assert(positionIs(lspTextPositionFromBytes("let café = 1;", 0, 9), 0, 8));
}

static void test_a_three_byte_character_is_one_unit(void) {
  // "€" is the bytes 13 to 15
  assert(positionIs(lspTextPositionFromBytes("let price = \"€5\";", 0, 16), 0,
                    14));
}

static void test_a_four_byte_character_is_two_units(void) {
  // The emoji is the bytes 12 to 15
  assert(
      positionIs(lspTextPositionFromBytes("let mood = \"😀\";", 0, 16), 0, 14));
}

static void test_a_column_inside_a_character_counts_the_whole_character(void) {
  // The column is on the second byte of "é"
  assert(positionIs(lspTextPositionFromBytes("let café = 1;", 0, 8), 0, 8));
}

static void test_a_column_before_a_character_does_not_count_it(void) {
  assert(positionIs(lspTextPositionFromBytes("let café = 1;", 0, 7), 0, 7));
}

static void
test_a_column_past_the_end_of_the_line_gives_the_end_of_the_line(void) {
  assert(positionIs(
      lspTextPositionFromBytes("let total = 3;\nlet tax = 1;\n", 0, 99), 0,
      14));
}

static void
test_a_column_past_the_end_of_a_windows_line_leaves_out_its_return(void) {
  assert(positionIs(
      lspTextPositionFromBytes("let total = 3;\r\nlet tax = 1;\r\n", 0, 99), 0,
      14));
}

static void
test_a_line_past_the_end_of_the_text_gives_the_end_of_the_last_line(void) {
  assert(positionIs(
      lspTextPositionFromBytes("let total = 3;\nlet tax = 1;", 5, 2), 1, 2));
}

static void test_a_byte_that_is_not_utf8_is_one_unit(void) {
  assert(positionIs(lspTextPositionFromBytes("let x = \"\xff\xff\";", 0, 11), 0,
                    11));
}

static void
test_a_cut_off_character_at_the_end_of_a_line_is_one_unit_per_byte(void) {
  // The first two bytes of the three byte "€", then the line ends
  assert(positionIs(lspTextPositionFromBytes("let x = \"\xe2\x82\n", 0, 99), 0,
                    11));
}

static void
test_a_lead_byte_not_followed_by_continuation_bytes_is_one_unit(void) {
  // A three byte lead, then plain letters
  assert(positionIs(lspTextPositionFromBytes("let x = \"\xe2"
                                             "ab\";",
                                             0, 12),
                    0, 12));
}

static void test_a_position_in_empty_text_is_the_start(void) {
  assert(positionIs(lspTextPositionFromBytes("", 0, 4), 0, 0));
}

/* Ranges */

static void test_a_range_on_one_line_converts_both_ends(void) {
  // "price" in the second line
  assert(rangeIs(lspTextRangeFromBytes(shop, 1, 14, 1, 19), 1, 14, 1, 19));
}

static void test_a_range_over_several_lines_converts_both_ends(void) {
  assert(rangeIs(lspTextRangeFromBytes(shop, 0, 11, 2, 1), 0, 11, 2, 1));
}

static void test_a_range_after_wide_characters_counts_them_in_units(void) {
  // The accent takes one byte more than its unit, and the emoji two more
  const char *text = "let café = \"😀\"; total";

  assert(rangeIs(lspTextRangeFromBytes(text, 0, 20, 0, 25), 0, 17, 0, 22));
}

static void test_a_range_with_no_extent_covers_the_next_character(void) {
  assert(
      rangeIs(lspTextRangeFromBytes("let total = 3;", 0, 4, 0, 4), 0, 4, 0, 5));
}

static void
test_a_range_with_no_extent_before_a_wide_character_covers_all_of_it(void) {
  assert(rangeIs(lspTextRangeFromBytes("let mood = \"😀\";", 0, 12, 0, 12), 0,
                 12, 0, 14));
}

static void
test_a_range_with_no_extent_at_the_end_of_a_line_covers_the_last_character(
    void) {
  assert(rangeIs(
      lspTextRangeFromBytes("let total = 3\nlet tax = 1\n", 0, 13, 0, 13), 0,
      12, 0, 13));
}

static void
test_a_range_with_no_extent_at_the_end_of_a_line_covers_a_last_wide_character(
    void) {
  assert(rangeIs(lspTextRangeFromBytes("let mood = \"😀", 0, 16, 0, 16), 0, 12,
                 0, 14));
}

static void test_a_range_with_no_extent_on_an_empty_line_stays_empty(void) {
  assert(rangeIs(lspTextRangeFromBytes("fun main() {\n\n}\n", 1, 0, 1, 0), 1, 0,
                 1, 0));
}

static void
test_a_range_that_ends_before_it_starts_is_treated_as_having_no_extent(void) {
  assert(
      rangeIs(lspTextRangeFromBytes("let total = 3;", 0, 4, 0, 2), 0, 4, 0, 5));
}

static void test_a_range_on_an_unknown_line_is_the_top_of_the_text(void) {
  assert(rangeIs(
      lspTextRangeFromBytes(shop, NO_LINE, NO_COLUMN, NO_LINE, NO_COLUMN), 0, 0,
      0, 0));
}

/* Byte offsets */

static LspTextPosition at(int line, int character) {
  return (LspTextPosition){line, character};
}

static void test_a_position_in_plain_text_is_the_same_offset(void) {
  assert(lspByteOffsetFromPosition("let total = 3;", at(0, 10)) == 10);
}

static void test_a_position_on_a_later_line_adds_the_lines_before_it(void) {
  // The second line starts at byte 13
  assert(lspByteOffsetFromPosition(shop, at(1, 6)) == 19);
}

static void test_a_two_byte_character_is_one_unit_in_an_offset(void) {
  // "é" is the bytes 7 and 8, so the "=" after it is the byte 10
  assert(lspByteOffsetFromPosition("let café = 1;", at(0, 9)) == 10);
}

static void test_a_four_byte_character_is_two_units_in_an_offset(void) {
  // The emoji is the bytes 12 to 15, so the quote after it is the byte 16
  assert(lspByteOffsetFromPosition("let mood = \"😀\";", at(0, 14)) == 16);
}

static void
test_a_position_between_the_units_of_a_character_is_its_start(void) {
  assert(lspByteOffsetFromPosition("let mood = \"😀\";", at(0, 13)) == 12);
}

static void
test_a_position_past_the_end_of_the_line_is_the_end_of_the_line(void) {
  assert(lspByteOffsetFromPosition("let total = 3;\nlet tax = 1;\n",
                                   at(0, 99)) == 14);
}

static void
test_a_position_past_the_end_of_a_windows_line_leaves_out_its_return(void) {
  assert(lspByteOffsetFromPosition("let total = 3;\r\nlet tax = 1;\r\n",
                                   at(0, 99)) == 14);
}

static void
test_a_line_past_the_end_of_the_text_is_the_end_of_the_last_line(void) {
  assert(lspByteOffsetFromPosition("let total = 3;\nlet tax = 1;", at(5, 2)) ==
         27);
}

static void test_a_position_in_empty_text_is_offset_0(void) {
  assert(lspByteOffsetFromPosition("", at(3, 4)) == 0);
}

static void test_an_offset_and_a_position_agree(void) {
  // The position of a byte column turns back into the same byte
  const char *text = "let café = \"😀\";\nlet tax = 1;\n";
  LspTextPosition position = lspTextPositionFromBytes(text, 0, 17);

  assert(lspByteOffsetFromPosition(text, position) == 17);
}

static void test_an_offset_after_a_wide_character_counts_its_units(void) {
  const char *text = "let a = 1;\nlet tea = \"\xF0\x9F\x8D\xB5\";";
  LspTextPosition position =
      lspTextPositionFromOffset(text, (int)strlen(text) - 1);

  assert(position.line == 1);
  assert(position.character == 14);
}

static void test_an_offset_after_a_line_ending_is_the_next_line(void) {
  LspTextPosition position = lspTextPositionFromOffset("let a = 1;\n", 11);

  assert(position.line == 1);
  assert(position.character == 0);
}

int main(void) {
  test_a_column_in_plain_text_is_the_same_number();
  test_a_position_on_a_later_line_counts_from_that_line();
  test_a_two_byte_character_is_one_unit();
  test_a_three_byte_character_is_one_unit();
  test_a_four_byte_character_is_two_units();
  test_a_column_inside_a_character_counts_the_whole_character();
  test_a_column_before_a_character_does_not_count_it();
  test_a_column_past_the_end_of_the_line_gives_the_end_of_the_line();
  test_a_column_past_the_end_of_a_windows_line_leaves_out_its_return();
  test_a_line_past_the_end_of_the_text_gives_the_end_of_the_last_line();
  test_a_byte_that_is_not_utf8_is_one_unit();
  test_a_cut_off_character_at_the_end_of_a_line_is_one_unit_per_byte();
  test_a_lead_byte_not_followed_by_continuation_bytes_is_one_unit();
  test_a_position_in_empty_text_is_the_start();

  test_a_range_on_one_line_converts_both_ends();
  test_a_range_over_several_lines_converts_both_ends();
  test_a_range_after_wide_characters_counts_them_in_units();
  test_a_range_with_no_extent_covers_the_next_character();
  test_a_range_with_no_extent_before_a_wide_character_covers_all_of_it();
  test_a_range_with_no_extent_at_the_end_of_a_line_covers_the_last_character();
  test_a_range_with_no_extent_at_the_end_of_a_line_covers_a_last_wide_character();
  test_a_range_with_no_extent_on_an_empty_line_stays_empty();
  test_a_range_that_ends_before_it_starts_is_treated_as_having_no_extent();
  test_a_range_on_an_unknown_line_is_the_top_of_the_text();

  test_a_position_in_plain_text_is_the_same_offset();
  test_a_position_on_a_later_line_adds_the_lines_before_it();
  test_a_two_byte_character_is_one_unit_in_an_offset();
  test_a_four_byte_character_is_two_units_in_an_offset();
  test_a_position_between_the_units_of_a_character_is_its_start();
  test_a_position_past_the_end_of_the_line_is_the_end_of_the_line();
  test_a_position_past_the_end_of_a_windows_line_leaves_out_its_return();
  test_a_line_past_the_end_of_the_text_is_the_end_of_the_last_line();
  test_a_position_in_empty_text_is_offset_0();
  test_an_offset_and_a_position_agree();
  test_an_offset_after_a_wide_character_counts_its_units();
  test_an_offset_after_a_line_ending_is_the_next_line();

  puts("All text range tests passed");
  return 0;
}
