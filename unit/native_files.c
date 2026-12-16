// setenv is POSIX, not C99, so <stdlib.h> only declares it when asked to.
#define _POSIX_C_SOURCE 200112L

#include <assert.h>
#include <stdbool.h>
#include <stdio.h>
#include <string.h>
#include <unistd.h>

// Importing *.c files to access the static helpers
#include "../src/vm.c"

#include "../src/native.c"

// Declares `Result` the way the standard library does, so natives can build it
static void declareResult(void) {
  ObjString *name = copyString(vm.gc, "Result", 6);
  pushOnStack(OBJ_VAL(name));
  ObjEnum *enum_ = newEnum(vm.gc, name);
  pushOnStack(OBJ_VAL(enum_));

  ObjString *err = copyString(vm.gc, "Err", 3);
  pushOnStack(OBJ_VAL(err));
  enumAddVariant(vm.gc, enum_, err, 1);
  popFromStack();

  ObjString *ok = copyString(vm.gc, "Ok", 2);
  pushOnStack(OBJ_VAL(ok));
  enumAddVariant(vm.gc, enum_, ok, 1);
  popFromStack();

  tableSet(vm.gc, &vm.globals, name, OBJ_VAL(enum_));

  popFromStack();
  popFromStack();
}

static bool isVariant(Value value, const char *name) {
  if (!IS_VARIANT(value))
    return false;

  ObjString *actual = variantName(AS_VARIANT(value));

  return strlen(name) == (size_t)actual->length &&
         memcmp(actual->chars, name, actual->length) == 0;
}

static bool errorMentions(Value result, const char *text) {
  if (!isVariant(result, "Err"))
    return false;

  ObjString *message = AS_STRING(AS_VARIANT(result)->values[0]);

  return strstr(message->chars, text) != NULL;
}

// The text of a small write waits in the stdio buffer, so the failure shows
// when the file is closed. That is still an `Err`.
static void test_write_reports_a_failure_when_the_file_is_closed(void) {
  if (access("/dev/full", W_OK) != 0)
    return;

  initVM(0, NULL);
  declareResult();

  Value result = writeFile(&vm, "/dev/full", "hello");

  assert(errorMentions(result, "cannot write '/dev/full'"));
  assert(errorMentions(result, strerror(ENOSPC)));

  freeVM();
}

// Text larger than the stdio buffer fails while it is being written
static void test_write_reports_a_failure_while_writing(void) {
  if (access("/dev/full", W_OK) != 0)
    return;

  initVM(0, NULL);
  declareResult();

  size_t length = 1024 * 1024;
  char *text = malloc(length + 1);
  memset(text, 'x', length);
  text[length] = '\0';

  Value result = writeFile(&vm, "/dev/full", text);

  assert(errorMentions(result, "cannot write '/dev/full'"));
  assert(errorMentions(result, strerror(ENOSPC)));

  free(text);
  freeVM();
}

static void test_write_then_read_gives_the_text_back(void) {
  initVM(0, NULL);
  declareResult();

  const char *path = "/tmp/kirby_unit_native_files.txt";

  Value written = writeFile(&vm, path, "first\nsecond\n");
  assert(isVariant(written, "Ok"));

  Value read = readFile(&vm, path);
  assert(isVariant(read, "Ok"));
  assert(strcmp(AS_STRING(AS_VARIANT(read)->values[0])->chars,
                "first\nsecond\n") == 0);

  remove(path);
  freeVM();
}

static void test_read_of_a_missing_file_is_an_error(void) {
  initVM(0, NULL);
  declareResult();

  Value result = readFile(&vm, "/tmp/kirby_unit_native_files_missing.txt");

  assert(errorMentions(result, "cannot read"));
  assert(errorMentions(result, strerror(ENOENT)));

  freeVM();
}

int main(void) {
  test_write_reports_a_failure_when_the_file_is_closed();
  test_write_reports_a_failure_while_writing();
  test_write_then_read_gives_the_text_back();
  test_read_of_a_missing_file_is_an_error();

  printf("native_files: ok\n");
  return 0;
}
