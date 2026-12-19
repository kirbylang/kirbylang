#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "../src/lsp_file_uri.h"

// True if the URI gives exactly this path, and frees the path
static bool pathIs(const char *uri, const char *expected) {
  char *path = lspFileUriToPath(uri);
  bool same = path != NULL && strcmp(path, expected) == 0;

  free(path);
  return same;
}

static void test_a_file_uri_with_no_host_gives_its_path(void) {
  assert(pathIs("file:///work/shop/bin/main.krb", "/work/shop/bin/main.krb"));
}

static void test_a_file_uri_for_localhost_gives_its_path(void) {
  assert(pathIs("file://localhost/work/shop/bin/main.krb",
                "/work/shop/bin/main.krb"));
}

static void test_the_scheme_and_host_can_be_in_any_case(void) {
  assert(pathIs("FILE://LocalHost/work/shop/main.krb", "/work/shop/main.krb"));
}

static void test_a_file_uri_for_another_machine_gives_nothing(void) {
  assert(lspFileUriToPath("file://fileserver/share/shop/main.krb") == NULL);
}

static void test_a_uri_that_is_not_a_file_gives_nothing(void) {
  assert(lspFileUriToPath("https://example.com/shop/main.krb") == NULL);
}

static void test_the_uri_of_an_unsaved_file_gives_nothing(void) {
  assert(lspFileUriToPath("untitled:Untitled-1") == NULL);
}

static void test_a_file_uri_with_no_path_gives_nothing(void) {
  assert(lspFileUriToPath("file://") == NULL);
}

static void test_a_file_uri_with_a_host_and_no_path_gives_nothing(void) {
  assert(lspFileUriToPath("file://localhost") == NULL);
}

static void test_an_encoded_space_becomes_a_space(void) {
  assert(pathIs("file:///work/My%20Shop/main.krb", "/work/My Shop/main.krb"));
}

static void test_encoded_utf8_bytes_become_the_character(void) {
  assert(
      pathIs("file:///work/caf%C3%A9/main.krb", "/work/caf\xc3\xa9/main.krb"));
}

static void test_the_hex_digits_of_an_escape_can_be_lowercase(void) {
  assert(
      pathIs("file:///work/caf%c3%a9/main.krb", "/work/caf\xc3\xa9/main.krb"));
}

static void test_an_encoded_percent_sign_stays_one_percent_sign(void) {
  assert(pathIs("file:///work/100%25/main.krb", "/work/100%/main.krb"));
}

static void test_an_encoded_hash_stays_in_the_path(void) {
  assert(pathIs("file:///work/c%23/main.krb", "/work/c#/main.krb"));
}

static void test_a_fragment_is_not_part_of_the_path(void) {
  assert(pathIs("file:///work/shop/main.krb#L12", "/work/shop/main.krb"));
}

static void test_a_query_is_not_part_of_the_path(void) {
  assert(pathIs("file:///work/shop/main.krb?version=3", "/work/shop/main.krb"));
}

static void test_an_escape_that_is_not_hex_gives_nothing(void) {
  assert(lspFileUriToPath("file:///work/shop%zz/main.krb") == NULL);
}

static void test_an_escape_cut_off_at_the_end_gives_nothing(void) {
  assert(lspFileUriToPath("file:///work/shop%2") == NULL);
}

static void test_an_encoded_zero_byte_gives_nothing(void) {
  assert(lspFileUriToPath("file:///work/shop%00/main.krb") == NULL);
}

int main(void) {
  test_a_file_uri_with_no_host_gives_its_path();
  test_a_file_uri_for_localhost_gives_its_path();
  test_the_scheme_and_host_can_be_in_any_case();
  test_a_file_uri_for_another_machine_gives_nothing();
  test_a_uri_that_is_not_a_file_gives_nothing();
  test_the_uri_of_an_unsaved_file_gives_nothing();
  test_a_file_uri_with_no_path_gives_nothing();
  test_a_file_uri_with_a_host_and_no_path_gives_nothing();
  test_an_encoded_space_becomes_a_space();
  test_encoded_utf8_bytes_become_the_character();
  test_the_hex_digits_of_an_escape_can_be_lowercase();
  test_an_encoded_percent_sign_stays_one_percent_sign();
  test_an_encoded_hash_stays_in_the_path();
  test_a_fragment_is_not_part_of_the_path();
  test_a_query_is_not_part_of_the_path();
  test_an_escape_that_is_not_hex_gives_nothing();
  test_an_escape_cut_off_at_the_end_gives_nothing();
  test_an_encoded_zero_byte_gives_nothing();

  printf("All file uri tests passed\n");
  return 0;
}
