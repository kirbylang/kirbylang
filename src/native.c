// setenv is POSIX, not C99, so <stdlib.h> only declares it when asked to.
#define _POSIX_C_SOURCE 200112L

#include "sys/stat.h"
#include <ctype.h>
#include <errno.h>
#include <limits.h>
#include <math.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>

#include "asserts.h"
#include "gc.h"
#include "native.h"
#include "object.h"
#include "random.h"
#include "version.h"
#include "vm.h"

static double numberArg(Value value) {
  return numberToDouble(value.as.number.kind, value.as.number.as);
}

static Value optionSome(VM *vm, Value value);
static Value optionNone(VM *vm);
static Value resultOk(VM *vm, Value value);
static Value resultErr(VM *vm, const char *format, ...);

// Reads a whole file. An `Err` holds why it could not be read.
static Value readFile(VM *vm, const char *path) {
  struct stat info;

  if (stat(path, &info) == 0 && S_ISDIR(info.st_mode))
    return resultErr(vm, "cannot read '%s': %s", path, strerror(EISDIR));

  FILE *file = fopen(path, "rb");

  if (!file)
    return resultErr(vm, "cannot read '%s': %s", path, strerror(errno));

  if (fseek(file, 0, SEEK_END) != 0) {
    int reason = errno;
    fclose(file);
    return resultErr(vm, "cannot read '%s': %s", path, strerror(reason));
  }

  long size = ftell(file);

  if (size < 0) {
    int reason = errno;
    fclose(file);
    return resultErr(vm, "cannot read '%s': %s", path, strerror(reason));
  }

  if (size >= INT_MAX) {
    fclose(file);
    return resultErr(vm, "cannot read '%s': the file is too large", path);
  }

  rewind(file);

  // One more byte for the null terminator
  char *buffer = ALLOCATE(vm->gc, char, (size_t)size + 1);

  size_t bytesRead = fread(buffer, 1, (size_t)size, file);

  if (bytesRead != (size_t)size) {
    int reason = errno;
    FREE_ARRAY(vm->gc, char, buffer, (size_t)size + 1);
    fclose(file);
    return resultErr(vm, "cannot read '%s': %s", path, strerror(reason));
  }

  buffer[size] = '\0';

  fclose(file);

  return resultOk(vm, OBJ_VAL(takeString(vm->gc, buffer, (int)size)));
}

// Replaces a file's contents. An `Err` holds why it could not be written.
static Value writeFile(VM *vm, const char *path, const char *text) {
  FILE *file = fopen(path, "wb");

  if (!file)
    return resultErr(vm, "cannot write '%s': %s", path, strerror(errno));

  size_t length = strlen(text);
  bool written = fwrite(text, 1, length, file) == length;
  int reason = errno;

  // Closing flushes what is left, so it can fail too
  if (fclose(file) != 0 && written) {
    written = false;
    reason = errno;
  }

  if (!written)
    return resultErr(vm, "cannot write '%s': %s", path, strerror(reason));

  return resultOk(vm, NIL_VAL);
}

void defineNative(VM *vm, const char *name, NativeFn function) {
  pushOnStack(OBJ_VAL(copyString(vm->gc, name, (int)strlen(name))));
  pushOnStack(OBJ_VAL(newNative(vm->gc, function)));
  tableSet(vm->gc, &vm->globals, AS_STRING(vm->stack[0]), vm->stack[1]);
  popFromStack();
  popFromStack();
}

static Value clockNative(VM *vm, int argCount, Value *args) {
  (void)args;

  assertArgCount(vm, "@clock", 0, argCount);

  return NUMBER_F64_VAL((double)clock() / CLOCKS_PER_SEC);
}

static Value versionNative(VM *vm, int argCount, Value *args) {
  (void)args;

  assertArgCount(vm, "@version", 0, argCount);

  return OBJ_VAL(copyString(vm->gc, KIRBY_VERSION, KIRBY_VERSION_len));
}

static Value exitNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@exit", 1, argCount);
  assertArgIsNumber(vm, "@exit", args, 0);

  double exitCode = numberArg(args[0]);

  assertGtEq(vm, "@exit", exitCode, /**>=*/0, /**arg=*/0);
  assertLtEq(vm, "@exit", exitCode, /**<=*/255, /**arg=*/0);

  exit(exitCode);

  return NIL_VAL;
}

static Value randNative(VM *vm, int argCount, Value *args) {
  (void)args;

  assertArgCount(vm, "@rand", 0, argCount);

  return NUMBER_F64_VAL((double)randomNext());
}

static Value rand01Native(VM *vm, int argCount, Value *args) {
  (void)args;

  assertArgCount(vm, "@rand01", 0, argCount);

  return NUMBER_F64_VAL((double)randomNext() / (double)RANDOM_MAX);
}

static Value randBetweenNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@rand_between", 2, argCount);
  assertArgIsNumber(vm, "@rand_between", args, 0);
  assertArgIsNumber(vm, "@rand_between", args, 1);

  int64_t min = args[0].as.number.as.i64;
  int64_t max = args[1].as.number.as.i64;

  if (min > max) {
    raiseError(vm, "function @rand_between expects argument 1 to be less than "
                   "or equal to argument 2.");
  }

  // Unsigned arithmetic, since `max - min` can be too large for an i64.
  uint64_t offset = randomUpTo((uint64_t)max - (uint64_t)min);

  return NUMBER_I64_VAL((int64_t)((uint64_t)min + offset));
}

static Value ceilNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@ceil", 1, argCount);
  assertArgIsNumber(vm, "@ceil", args, 0);

  Value value = args[0];

  return NUMBER_F64_VAL(ceil(numberArg(value)));
}

Value fileExists(char *filename) {
  struct stat buffer;
  return BOOL_VAL((stat(filename, &buffer) == 0));
}

static Value fileExistsNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@file_exists", 1, argCount);
  assertArgIsString(vm, "@file_exists", args, 0);

  Value value = args[0];

  ObjString *path = AS_STRING(value);

  return fileExists(path->chars);
}

static Value readFileToStringNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@read_file_to_string", 1, argCount);
  assertArgIsString(vm, "@read_file_to_string", args, 0);

  Value value = args[0];

  ObjString *path = AS_STRING(value);

  return readFile(vm, path->chars);
}

static Value writeStringToFileNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@write_string_to_file", 2, argCount);
  assertArgIsString(vm, "@write_string_to_file", args, 0);
  assertArgIsString(vm, "@write_string_to_file", args, 1);

  Value path_arg = args[0];
  Value text_arg = args[1];

  ObjString *path = AS_STRING(path_arg);
  char *text = AS_CSTRING(text_arg);

  return writeFile(vm, path->chars, text);
}

static Value nowNative(VM *vm, int argCount, Value *args) {
  (void)args;
  assertArgCount(vm, "@now", 0, argCount);

  time_t t = time(NULL);

  return NUMBER_I64_VAL((int64_t)t);
}

static Value getEnvNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@getenv", 1, argCount);
  assertArgIsString(vm, "@getenv", args, 0);

  Value name = args[0];

  char *name_str = AS_CSTRING(name);

  char *env_value = getenv(name_str);

  if (env_value == NULL)
    return optionNone(vm);

  return optionSome(
      vm, OBJ_VAL(copyString(vm->gc, env_value, (int)strlen(env_value))));
}

static Value setEnvNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@setenv", 2, argCount);
  assertArgIsString(vm, "@setenv", args, 0);
  assertArgIsString(vm, "@setenv", args, 1);

  ObjString *name = AS_STRING(args[0]);
  ObjString *value = AS_STRING(args[1]);

  // overwrite = 1 means always replace existing value
  int result = setenv(name->chars, value->chars, 1);

  if (result != 0)
    return resultErr(vm, "cannot set environment variable '%s': %s",
                     name->chars, strerror(errno));

  return resultOk(vm, NIL_VAL);
}

static Value strLenNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_len", 1, argCount);
  assertArgIsString(vm, "@str_len", args, 0);

  return NUMBER_I64_VAL(AS_STRING(args[0])->length);
}

static Value listLenNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_len", 1, argCount);
  assertArgIsList(vm, "@list_len", args, 0);

  return NUMBER_I64_VAL(AS_LIST(args[0])->count);
}

// @print, @println, @eprint, and @eprintln write a value the way the print
// statement does. A value whose type implements Display arrives already
// converted: the compiler calls its to_string() first.

static Value printNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@print", 1, argCount);
  printValue(args[0]);
  return NIL_VAL;
}

static Value printlnNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@println", 1, argCount);
  printValue(args[0]);
  printf("\n");
  return NIL_VAL;
}

static Value eprintNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@eprint", 1, argCount);
  printValueToErr(args[0]);
  return NIL_VAL;
}

static Value eprintlnNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@eprintln", 1, argCount);
  printValueToErr(args[0]);
  fprintf(stderr, "\n");
  return NIL_VAL;
}

static Value typeofNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@typeof", 1, argCount);

  Value value = args[0];

  // Longest value/object type is function (8 chars) + null terminator
  char *buffer = malloc(9);

  if (buffer == NULL) {
    raiseError(vm, "typeof(value) unable to allocate string for type string.");
  }

  valueTypeToString(value, buffer, 9);

  return OBJ_VAL(takeString(vm->gc, buffer, strlen(buffer)));
}

static bool isHelper(Value value, char *type) {
  char *buffer = malloc(9);

  if (buffer == NULL) {
    return false;
  }

  valueTypeToString(value, buffer, 9);

  bool equals = strcmp(type, buffer) == 0;

  free(buffer);

  return equals;
}

static Value isNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@is", 2, argCount);
  assertArgIsString(vm, "@is", args, 1);

  Value value = args[0];
  Value type = args[1];

  bool equals = isHelper(value, AS_STRING(type)->chars);

  return BOOL_VAL(equals);
}

static Value isNumberNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@is_number", 1, argCount);

  return BOOL_VAL(IS_NUMBER(args[0]));
}

static Value isFunctionNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@is_function", 1, argCount);

  Value value = args[0];

  bool equals = isHelper(value, "function");

  return BOOL_VAL(equals);
}

static Value isBoolNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@is_bool", 1, argCount);

  Value value = args[0];

  bool equals = isHelper(value, "bool");

  return BOOL_VAL(equals);
}

static Value isStringNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@is_string", 1, argCount);

  Value value = args[0];

  bool equals = isHelper(value, "string");

  return BOOL_VAL(equals);
}

static Value isNilNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@is_nil", 1, argCount);

  Value value = args[0];

  bool equals = isHelper(value, "nil");

  return BOOL_VAL(equals);
}

static Value listPushNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_push", 2, argCount);
  assertArgIsList(vm, "@list_push", args, 0);

  ObjList *list = AS_LIST(args[0]);
  Value value = args[1];

  writeValueToListObj(vm->gc, list, value);

  return NIL_VAL;
}

static Value listPopNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_pop", 1, argCount);
  assertArgIsList(vm, "@list_pop", args, 0);

  ObjList *list = AS_LIST(args[0]);

  if (list->count == 0)
    return optionNone(vm);

  Value value = list->values[list->count - 1];

  list->count--;

  return optionSome(vm, value);
}

static Value listIndexOfNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_index_of", 2, argCount);
  assertArgIsList(vm, "@list_index_of", args, 0);

  ObjList *list = AS_LIST(args[0]);
  Value value = args[1];

  for (size_t i = 0; i < list->count; i++) {
    Value v = list->values[i];

    bool valuesAreEqual = valuesEqual(value, v);

    if (valuesAreEqual) {
      return optionSome(vm, NUMBER_I64_VAL(i));
    }
  }

  return optionNone(vm);
}

static Value listInsertNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_insert", 3, argCount);
  assertArgIsList(vm, "@list_insert", args, 0);
  assertArgIsNumber(vm, "@list_insert", args, 1);

  ObjList *list = AS_LIST(args[0]);
  assertWholeNumber(vm, "@list_insert", numberArg(args[1]), 1);
  int index = (int)numberArg(args[1]);
  Value value = args[2];

  assertIsInListBounds(vm, list, index);

  writeValueToListObj(vm->gc, list, NIL_VAL);

  for (int i = list->count - 1; i > index; i--) {
    list->values[i] = list->values[i - 1];
  }

  list->values[index] = value;

  return NIL_VAL;
}

static Value listRemoveNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_remove", 2, argCount);
  assertArgIsList(vm, "@list_remove", args, 0);
  assertArgIsNumber(vm, "@list_remove", args, 1);

  ObjList *list = AS_LIST(args[0]);
  assertWholeNumber(vm, "@list_remove", numberArg(args[1]), 1);
  int index = (int)numberArg(args[1]);

  assertIsInListBounds(vm, list, index);

  if (index == list->count) {
    runtimeError(vm, "index %d out of bounds. list length: %d", index,
                 list->count);
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  Value removed = list->values[index];

  for (int i = index; i < list->count - 1; i++) {
    list->values[i] = list->values[i + 1];
  }

  list->count--;

  return removed;
}

static Value listClearNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_clear", 1, argCount);
  assertArgIsList(vm, "@list_clear", args, 0);

  ObjList *list = AS_LIST(args[0]);

  list->count = 0;

  return NIL_VAL;
}

static Value listContainsNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_contains", 2, argCount);
  assertArgIsList(vm, "@list_contains", args, 0);

  ObjList *list = AS_LIST(args[0]);
  Value value = args[1];

  for (int i = 0; i < list->count; i++) {
    if (valuesEqual(list->values[i], value)) {
      return BOOL_VAL(true);
    }
  }

  return BOOL_VAL(false);
}

static Value listCopyNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_copy", 1, argCount);
  assertArgIsList(vm, "@list_copy", args, 0);

  ObjList *list = AS_LIST(args[0]);
  ObjList *listCopy = newList(vm->gc);

  pushOnStack(OBJ_VAL(listCopy)); // Protect from GC

  for (int i = 0; i < list->count; i++) {
    writeValueToListObj(vm->gc, listCopy, list->values[i]);
  }

  popFromStack(); // Clean up after GC protection

  return OBJ_VAL(listCopy);
}

static Value listIsEmptyNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_is_empty", 1, argCount);
  assertArgIsList(vm, "@list_is_empty", args, 0);

  ObjList *list = AS_LIST(args[0]);

  bool isEmpty = list->count == 0;

  return BOOL_VAL(isEmpty);
}

static Value strIsEmptyNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_is_empty", 1, argCount);
  assertArgIsString(vm, "@str_is_empty", args, 0);

  ObjString *string = AS_STRING(args[0]);

  bool isEmpty = string->length == 0;

  return BOOL_VAL(isEmpty);
}

static Value listEqualNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_equal", 2, argCount);
  assertArgIsList(vm, "@list_equal", args, 0);
  assertArgIsList(vm, "@list_equal", args, 1);

  ObjList *list_a = AS_LIST(args[0]);
  ObjList *list_b = AS_LIST(args[1]);

  if (list_a->count != list_b->count) {
    return BOOL_VAL(false);
  }

  bool areEqual = true;

  for (int i = 0; i < list_a->count; i++) {
    bool i_equal = valuesEqual(list_a->values[i], list_b->values[i]);

    if (!i_equal) {
      areEqual = false;
      break;
    }
  }

  return BOOL_VAL(areEqual);
}

static Value listSliceNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_slice", 3, argCount);
  assertArgIsList(vm, "@list_slice", args, 0);
  assertArgIsNumber(vm, "@list_slice", args, 1);
  assertArgIsNumber(vm, "@list_slice", args, 2);

  ObjList *list = AS_LIST(args[0]);

  double start = numberArg(args[1]);
  assertNonNegativeNumber(vm, "@list_slice", start, 1);
  assertWholeNumber(vm, "@list_slice", start, 1);
  assertIsInListBounds(vm, list, start);

  double end = numberArg(args[2]);
  assertNonNegativeNumber(vm, "@list_slice", end, 2);
  assertWholeNumber(vm, "@list_slice", end, 2);
  assertIsInListBounds(vm, list, end);

  if (start > end) {
    runtimeError(vm,
                 "function @list_slice expects argument 2 to be less than or "
                 "equal to argument 3.");
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  ObjList *result = newList(vm->gc);

  pushOnStack(OBJ_VAL(result));

  for (int i = start; i < end; i++) {
    writeValueToListObj(vm->gc, result, list->values[i]);
  }

  popFromStack();

  return OBJ_VAL(result);
}

static Value listConcatNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_concat", 2, argCount);
  assertArgIsList(vm, "@list_concat", args, 0);
  assertArgIsList(vm, "@list_concat", args, 1);

  ObjList *array_a = AS_LIST(args[0]);
  ObjList *array_b = AS_LIST(args[1]);

  ObjList *new_array = newList(vm->gc);

  pushOnStack(OBJ_VAL(new_array)); // Protect from GC

  for (int i = 0; i < array_a->count; i++) {
    writeValueToListObj(vm->gc, new_array, array_a->values[i]);
  }

  for (int i = 0; i < array_b->count; i++) {
    writeValueToListObj(vm->gc, new_array, array_b->values[i]);
  }

  popFromStack(); // Clean up after GC protection

  return OBJ_VAL(new_array);
}

static Value listReverseNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_reverse", 1, argCount);
  assertArgIsList(vm, "@list_reverse", args, 0);

  ObjList *array_a = AS_LIST(args[0]);

  ObjList *new_array = newList(vm->gc);

  pushOnStack(OBJ_VAL(new_array)); // Protect from GC

  for (int i = array_a->count - 1; i >= 0; i--) {
    writeValueToListObj(vm->gc, new_array, array_a->values[i]);
  }

  popFromStack(); // Clean up after GC protection

  return OBJ_VAL(new_array);
}

/**
 * Joins an array of strings into one string, with `separator` between them.
 * `name` is the calling native, for error messages.
 *
 * Measures first so the result is allocated and copied once.
 */
static Value joinStrings(VM *vm, const char *name, Value *values, int count,
                         const char *separator, int separatorLength) {
  int length = 0;

  for (int i = 0; i < count; i++) {
    if (!IS_STRING(values[i])) {
      char type[VALUE_STRING_MAX];

      valueTypeToString(values[i], type, sizeof(type));

      runtimeError(vm,
                   "function %s expects every element of argument 1 to be "
                   "a string but element %d has type %s.",
                   name, i, type);
      exit(EXIT_CODE_RUNTIME_ERR);
    }

    length += AS_STRING(values[i])->length;
  }

  if (count > 1) {
    length += separatorLength * (count - 1);
  }

  // args stay on the VM stack for the duration of a native call, so the list
  // and its strings are reachable if this allocation triggers a collection.
  char *chars = ALLOCATE(vm->gc, char, length + 1);
  int offset = 0;

  for (int i = 0; i < count; i++) {
    if (i > 0) {
      memcpy(chars + offset, separator, separatorLength);
      offset += separatorLength;
    }

    ObjString *element = AS_STRING(values[i]);

    memcpy(chars + offset, element->chars, element->length);
    offset += element->length;
  }

  chars[length] = '\0';

  return OBJ_VAL(takeString(vm->gc, chars, length));
}

/**
 * Concatenate every element of an array into one string, separated by a
 * separator string. Elements must already be strings; the language has no
 * implicit conversion to string.
 */
static Value listJoinNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@list_join", 2, argCount);
  assertArgIsList(vm, "@list_join", args, 0);
  assertArgIsString(vm, "@list_join", args, 1);

  ObjString *separator = AS_STRING(args[1]);

  ObjList *list = AS_LIST(args[0]);

  return joinStrings(vm, "@list_join", list->values, list->count,
                     separator->chars, separator->length);
}

/**
 * Concatenate an array of strings into one string. Interpolated strings and
 * `+` chains of three or more strings compile to this, after converting any
 * non-string values themselves.
 */
static Value strConcatNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_concat", 1, argCount);
  assertArgIsList(vm, "@str_concat", args, 0);

  ObjList *list = AS_LIST(args[0]);

  return joinStrings(vm, "@str_concat", list->values, list->count, "", 0);
}

static Value arrLenNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_len", 1, argCount);
  assertArgIsArray(vm, "@arr_len", args, 0);

  return NUMBER_I64_VAL(AS_ARRAY(args[0])->count);
}

static Value arrContainsNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_contains", 2, argCount);
  assertArgIsArray(vm, "@arr_contains", args, 0);

  ObjArray *array = AS_ARRAY(args[0]);
  Value value = args[1];

  for (int i = 0; i < array->count; i++) {
    if (valuesEqual(array->values[i], value)) {
      return BOOL_VAL(true);
    }
  }

  return BOOL_VAL(false);
}

static Value arrEqualNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_equal", 2, argCount);
  assertArgIsArray(vm, "@arr_equal", args, 0);
  assertArgIsArray(vm, "@arr_equal", args, 1);

  ObjArray *a = AS_ARRAY(args[0]);
  ObjArray *b = AS_ARRAY(args[1]);

  if (a->count != b->count) {
    return BOOL_VAL(false);
  }

  for (int i = 0; i < a->count; i++) {
    if (!valuesEqual(a->values[i], b->values[i])) {
      return BOOL_VAL(false);
    }
  }

  return BOOL_VAL(true);
}

static Value arrCopyNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_copy", 1, argCount);
  assertArgIsArray(vm, "@arr_copy", args, 0);

  ObjArray *array = AS_ARRAY(args[0]);
  ObjArray *result = newArray(vm->gc, array->count);

  for (int i = 0; i < array->count; i++) {
    result->values[i] = array->values[i];
  }

  return OBJ_VAL(result);
}

static Value arrReverseNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_reverse", 1, argCount);
  assertArgIsArray(vm, "@arr_reverse", args, 0);

  ObjArray *array = AS_ARRAY(args[0]);
  ObjArray *result = newArray(vm->gc, array->count);

  for (int i = 0; i < array->count; i++) {
    result->values[i] = array->values[array->count - 1 - i];
  }

  return OBJ_VAL(result);
}

static Value arrJoinNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_join", 2, argCount);
  assertArgIsArray(vm, "@arr_join", args, 0);
  assertArgIsString(vm, "@arr_join", args, 1);

  ObjString *separator = AS_STRING(args[1]);
  ObjArray *array = AS_ARRAY(args[0]);

  return joinStrings(vm, "@arr_join", array->values, array->count,
                     separator->chars, separator->length);
}

static Value arrSliceNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_slice", 3, argCount);
  assertArgIsArray(vm, "@arr_slice", args, 0);
  assertArgIsNumber(vm, "@arr_slice", args, 1);
  assertArgIsNumber(vm, "@arr_slice", args, 2);

  ObjArray *array = AS_ARRAY(args[0]);

  double start = numberArg(args[1]);
  assertNonNegativeNumber(vm, "@arr_slice", start, 1);
  assertWholeNumber(vm, "@arr_slice", start, 1);
  assertIsInArrayBounds(vm, array, start);

  double end = numberArg(args[2]);
  assertNonNegativeNumber(vm, "@arr_slice", end, 2);
  assertWholeNumber(vm, "@arr_slice", end, 2);
  assertIsInArrayBounds(vm, array, end);

  if (start > end) {
    runtimeError(vm,
                 "function @arr_slice expects argument 2 to be less than or "
                 "equal to argument 3.");
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  ObjList *result = newList(vm->gc);

  pushOnStack(OBJ_VAL(result)); // Protect from GC

  for (int i = start; i < end; i++) {
    writeValueToListObj(vm->gc, result, array->values[i]);
  }

  popFromStack();

  return OBJ_VAL(result);
}

static Value arrConcatNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_concat", 2, argCount);
  assertArgIsArray(vm, "@arr_concat", args, 0);
  assertArgIsArray(vm, "@arr_concat", args, 1);

  ObjArray *a = AS_ARRAY(args[0]);
  ObjArray *b = AS_ARRAY(args[1]);

  ObjList *result = newList(vm->gc);

  pushOnStack(OBJ_VAL(result)); // Protect from GC

  for (int i = 0; i < a->count; i++) {
    writeValueToListObj(vm->gc, result, a->values[i]);
  }

  for (int i = 0; i < b->count; i++) {
    writeValueToListObj(vm->gc, result, b->values[i]);
  }

  popFromStack();

  return OBJ_VAL(result);
}

static Value arrToListNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@arr_to_list", 1, argCount);
  assertArgIsArray(vm, "@arr_to_list", args, 0);

  ObjArray *array = AS_ARRAY(args[0]);
  ObjList *result = newList(vm->gc);

  pushOnStack(OBJ_VAL(result)); // Protect from GC

  for (int i = 0; i < array->count; i++) {
    writeValueToListObj(vm->gc, result, array->values[i]);
  }

  popFromStack();

  return OBJ_VAL(result);
}

static Value stdinNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@stdin", 0, argCount);
  (void)args;

  const size_t MAX_INPUT_BYTES = 1024 * 1024 * 5; // 5 MB cap

  size_t capacity = 64;
  size_t length = 0;
  char *buffer = ALLOCATE(vm->gc, char, capacity);

  int c;
  while ((c = getchar()) != EOF) {
    // Handle Windows CRLF: skip '\r'
    if (c == '\r')
      continue;

    if (length + 1 >= capacity) {
      size_t newCapacity = capacity * 2;

      if (newCapacity > MAX_INPUT_BYTES) {
        newCapacity = MAX_INPUT_BYTES;
      }

      if (capacity == MAX_INPUT_BYTES) {
        FREE_ARRAY(vm->gc, char, buffer, capacity);
        runtimeError(vm, "stdin() exceeded maximum length.");
        return NIL_VAL;
      }

      buffer = GROW_ARRAY(vm->gc, char, buffer, capacity, newCapacity);
      capacity = newCapacity;
    }

    buffer[length++] = (char)c;
  }

  buffer[length] = '\0';

  return OBJ_VAL(takeString(vm->gc, buffer, length));
}

static Value promptNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@prompt", 1, argCount);
  assertArgIsString(vm, "@prompt", args, 0);

  ObjString *message = AS_STRING(args[0]);
  fwrite(message->chars, sizeof(char), message->length, stdout);
  fflush(stdout);

  const size_t MAX_INPUT_BYTES = 1024 * 1024; // 1 MB cap

  size_t capacity = 64;
  size_t length = 0;
  char *buffer = ALLOCATE(vm->gc, char, capacity);

  int c;
  while ((c = getchar()) != '\n' && c != EOF) {
    // Handle Windows CRLF: skip '\r'
    if (c == '\r')
      continue;

    if (length + 1 >= capacity) {
      size_t newCapacity = capacity * 2;

      if (newCapacity > MAX_INPUT_BYTES) {
        newCapacity = MAX_INPUT_BYTES;
      }

      if (capacity == MAX_INPUT_BYTES) {
        FREE_ARRAY(vm->gc, char, buffer, capacity);
        runtimeError(vm, "input() exceeded maximum length.");
        return NIL_VAL;
      }

      buffer = GROW_ARRAY(vm->gc, char, buffer, capacity, newCapacity);
      capacity = newCapacity;
    }

    buffer[length++] = (char)c;
  }

  if (c == EOF && length == 0) {
    FREE_ARRAY(vm->gc, char, buffer, capacity);
    return optionNone(vm);
  }

  buffer[length] = '\0';

  return optionSome(vm, OBJ_VAL(takeString(vm->gc, buffer, length)));
}

// The names the standard library gives the enums in `StdlibEnumId`, in the same
// order
static const char *const stdlibEnumNames[STDLIB_ENUM_COUNT] = {
    [STDLIB_ENUM_OPTION] = "Option",
    [STDLIB_ENUM_RESULT] = "Result",
};

ObjEnum *stdlibEnum(VM *vm, StdlibEnumId id) {
  if (vm->stdlibEnums[id] != NULL)
    return vm->stdlibEnums[id];

  const char *enumName = stdlibEnumNames[id];
  Value declared;
  ObjString *name = copyString(vm->gc, enumName, (int)strlen(enumName));

  if (!tableGet(&vm->globals, name, &declared) || !IS_ENUM(declared)) {
    runtimeError(vm, "The standard library doesn't declare '%s'.", enumName);
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  vm->stdlibEnums[id] = AS_ENUM(declared);
  return vm->stdlibEnums[id];
}

// Builds a variant of an enum that the standard library declares, such as
// Option. The values are kept reachable while the variant is allocated, since
// they are often new objects.
static Value stdlibVariant(VM *vm, StdlibEnumId id, const char *variantName,
                           const Value *values, int valueCount) {
  ObjEnum *enum_ = stdlibEnum(vm, id);
  const char *enumName = stdlibEnumNames[id];
  size_t variantLength = strlen(variantName);

  for (int i = 0; i < enum_->variantCount; i++) {
    const VariantInfo *info = &enum_->variants[i];

    if ((size_t)info->name->length != variantLength ||
        memcmp(info->name->chars, variantName, variantLength) != 0 ||
        info->valueCount != valueCount)
      continue;

    if (valueCount == 0)
      return OBJ_VAL(info->shared);

    for (int j = 0; j < valueCount; j++)
      pushOnStack(values[j]);

    ObjVariant *variant = newVariant(vm->gc, enum_, i, valueCount);

    for (int j = valueCount - 1; j >= 0; j--) {
      variant->values[j] = values[j];
      popFromStack();
    }

    return OBJ_VAL(variant);
  }

  runtimeError(vm, "'%s' has no variant '%s' that holds %d value(s).", enumName,
               variantName, valueCount);
  exit(EXIT_CODE_RUNTIME_ERR);
}

static Value optionSome(VM *vm, Value value) {
  return stdlibVariant(vm, STDLIB_ENUM_OPTION, "Some", &value, 1);
}

static Value optionNone(VM *vm) {
  return stdlibVariant(vm, STDLIB_ENUM_OPTION, "None", NULL, 0);
}

static Value resultOk(VM *vm, Value value) {
  return stdlibVariant(vm, STDLIB_ENUM_RESULT, "Ok", &value, 1);
}

// Every `Err` a native returns is built here, so the type of the error is
// decided in one place. It is a string for now.
static Value resultErr(VM *vm, const char *format, ...) {
  va_list args;
  va_start(args, format);
  va_list sizing;
  va_copy(sizing, args);
  int length = vsnprintf(NULL, 0, format, sizing);
  va_end(sizing);

  char *buffer = ALLOCATE(vm->gc, char, (size_t)length + 1);
  vsnprintf(buffer, (size_t)length + 1, format, args);
  va_end(args);

  Value error = OBJ_VAL(takeString(vm->gc, buffer, length));

  return stdlibVariant(vm, STDLIB_ENUM_RESULT, "Err", &error, 1);
}

static Value argvNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@argv", 1, argCount);
  assertArgIsNumber(vm, "@argv", args, 0);

  Value index = args[0];

  assertWholeNumber(vm, "@argv", numberArg(index), 0);
  int idx = (int)numberArg(index);
  if (idx < 0 || idx >= vm->argc) {
    return optionNone(vm);
  }

  const char *c_arg = vm->argv[idx];
  ObjString *kirbyStr = copyString(vm->gc, c_arg, (int)strlen(c_arg));

  return optionSome(vm, OBJ_VAL(kirbyStr));
}

static Value argcNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@argc", 0, argCount);

  (void)args;

  int argc = vm->argc;

  return NUMBER_I64_VAL(argc);
}

typedef enum {
  // An optional sign and digits, such as `-42`
  NUMBER_TEXT_WHOLE,
  // A whole number, then an optional `.` and digits, then an optional
  // exponent, such as `-1.5`, `2.5e-4` or `1E3`
  NUMBER_TEXT_DECIMAL,
} NumberTextKind;

// Moves `c` past one or more digits. Returns false if there are none.
static bool skipDigits(const char **c, const char *end) {
  if (*c == end || !isdigit((unsigned char)**c))
    return false;

  while (*c < end && isdigit((unsigned char)**c))
    (*c)++;

  return true;
}

static void skipSign(const char **c, const char *end) {
  if (*c < end && (**c == '+' || **c == '-'))
    (*c)++;
}

// Whether all of `text` is a number of `kind`. Nothing else, such as spaces,
// may come before or after.
static bool isNumberText(const char *text, int length, NumberTextKind kind) {
  const char *c = text;
  const char *end = text + length;

  skipSign(&c, end);

  if (!skipDigits(&c, end))
    return false;

  if (kind == NUMBER_TEXT_DECIMAL) {
    if (c < end && *c == '.') {
      c++;

      if (!skipDigits(&c, end))
        return false;
    }

    if (c < end && (*c == 'e' || *c == 'E')) {
      c++;
      skipSign(&c, end);

      if (!skipDigits(&c, end))
        return false;
    }
  }

  return c == end;
}

// The `Err` for text that is not the kind of number a parse expects
static Value parseFailure(VM *vm, const char *expectation, ObjString *text) {
  return resultErr(vm, "expected %s but got \"%.*s\"", expectation,
                   text->length, text->chars);
}

static Value parseIntNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@parse_int", 1, argCount);
  assertArgIsString(vm, "@parse_int", args, 0);

  ObjString *text = AS_STRING(args[0]);

  if (!isNumberText(text->chars, text->length, NUMBER_TEXT_WHOLE))
    return parseFailure(vm, "a whole number", text);

  errno = 0;
  long long value = strtoll(text->chars, NULL, 10);

  if (errno == ERANGE)
    return parseFailure(vm,
                        "a whole number from -9223372036854775808 to "
                        "9223372036854775807",
                        text);

  return resultOk(vm, NUMBER_I64_VAL((int64_t)value));
}

static Value parseFloatNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@parse_float", 1, argCount);
  assertArgIsString(vm, "@parse_float", args, 0);

  ObjString *text = AS_STRING(args[0]);

  if (!isNumberText(text->chars, text->length, NUMBER_TEXT_DECIMAL))
    return parseFailure(vm, "a number such as 1.5 or 2.5e-4", text);

  errno = 0;
  double value = strtod(text->chars, NULL);

  if (errno == ERANGE && isinf(value))
    return parseFailure(vm, "a number small enough for an f64", text);

  return resultOk(vm, NUMBER_F64_VAL(value));
}

static Value numberToStringNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@number_to_string", 1, argCount);
  assertArgIsAnyNumber(vm, "@number_to_string", args, 0);

  Value value = args[0];

  char buffer[NUMBER_STRING_MAX];

  formatNumber(value.as.number.kind, value.as.number.as, buffer,
               sizeof(buffer));

  return OBJ_VAL(copyString(vm->gc, buffer, (int)strlen(buffer)));
}

static Value boolToStringNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@bool_to_string", 1, argCount);
  assertArgIsBool(vm, "@bool_to_string", args, 0);

  const char *text = AS_BOOL(args[0]) ? "true" : "false";

  return OBJ_VAL(copyString(vm->gc, text, (int)strlen(text)));
}

static Value floorNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@floor", 1, argCount);
  assertArgIsNumber(vm, "@floor", args, 0);

  return NUMBER_F64_VAL(floor(numberArg(args[0])));
}

// Rounds halves away from zero: round(2.5) is 3, round(-2.5) is -3.
static Value roundNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@round", 1, argCount);
  assertArgIsNumber(vm, "@round", args, 0);

  return NUMBER_F64_VAL(round(numberArg(args[0])));
}

// Drops the fractional part, moving toward zero: trunc(-2.7) is -2.
static Value truncNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@trunc", 1, argCount);
  assertArgIsNumber(vm, "@trunc", args, 0);

  return NUMBER_F64_VAL(trunc(numberArg(args[0])));
}

static Value absNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@abs", 1, argCount);
  assertArgIsNumber(vm, "@abs", args, 0);

  return NUMBER_F64_VAL(fabs(numberArg(args[0])));
}

static Value sqrtNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@sqrt", 1, argCount);
  assertArgIsNumber(vm, "@sqrt", args, 0);

  double number = numberArg(args[0]);

  assertNonNegativeNumber(vm, "@sqrt", number, 0);

  return NUMBER_F64_VAL(sqrt(number));
}

// Raising 0 to a negative power divides by zero, and a negative number to a
// fractional power has no real result. Both raise an error, like `/` with a
// zero divisor and `@sqrt` of a negative number.
static Value powNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@pow", 2, argCount);
  assertArgIsNumber(vm, "@pow", args, 0);
  assertArgIsNumber(vm, "@pow", args, 1);

  double base = numberArg(args[0]);
  double exponent = numberArg(args[1]);

  if (base == 0 && exponent < 0) {
    runtimeError(vm, "function @pow can't raise 0 to a negative power (%g).",
                 exponent);
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  if (base < 0 && exponent != floor(exponent)) {
    runtimeError(vm,
                 "function @pow can't raise a negative number (%g) to a "
                 "fractional power (%g).",
                 base, exponent);
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  return NUMBER_F64_VAL(pow(base, exponent));
}

static Value minNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@min", 2, argCount);
  assertArgIsNumber(vm, "@min", args, 0);
  assertArgIsNumber(vm, "@min", args, 1);

  return NUMBER_F64_VAL(fmin(numberArg(args[0]), numberArg(args[1])));
}

static Value maxNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@max", 2, argCount);
  assertArgIsNumber(vm, "@max", args, 0);
  assertArgIsNumber(vm, "@max", args, 1);

  return NUMBER_F64_VAL(fmax(numberArg(args[0]), numberArg(args[1])));
}

// Stops the program with a message written by the script, after a fixed
// prefix. The message is printed as is, never used as a format string.
static void raiseScriptMessage(VM *vm, const char *prefix, ObjString *message) {
  runtimeError(vm, "%s%.*s", prefix, message->length, message->chars);
  exit(EXIT_CODE_RUNTIME_ERR);
}

static Value assertNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@assert", 2, argCount);
  assertArgIsBool(vm, "@assert", args, 0);
  assertArgIsString(vm, "@assert", args, 1);

  if (!AS_BOOL(args[0])) {
    raiseScriptMessage(vm, "assertion failed: ", AS_STRING(args[1]));
  }

  return NIL_VAL;
}

static Value panicNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@panic", 1, argCount);
  assertArgIsString(vm, "@panic", args, 0);

  raiseScriptMessage(vm, "panic: ", AS_STRING(args[0]));

  return NIL_VAL;
}

// Finds the first place `needle` appears in `haystack` at or after `start`.
// Returns its byte offset, or -1 if it doesn't appear. An empty needle is
// found at `start`.
static int findBytes(const char *haystack, int haystackLength, int start,
                     const char *needle, int needleLength) {
  for (int i = start; i + needleLength <= haystackLength; i++) {
    if (memcmp(haystack + i, needle, needleLength) == 0) {
      return i;
    }
  }

  return -1;
}

static Value strContainsNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_contains", 2, argCount);
  assertArgIsString(vm, "@str_contains", args, 0);
  assertArgIsString(vm, "@str_contains", args, 1);

  ObjString *string = AS_STRING(args[0]);
  ObjString *sub = AS_STRING(args[1]);

  int index =
      findBytes(string->chars, string->length, 0, sub->chars, sub->length);

  return BOOL_VAL(index >= 0);
}

static Value strStartsWithNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_starts_with", 2, argCount);
  assertArgIsString(vm, "@str_starts_with", args, 0);
  assertArgIsString(vm, "@str_starts_with", args, 1);

  ObjString *string = AS_STRING(args[0]);
  ObjString *prefix = AS_STRING(args[1]);

  bool startsWith = prefix->length <= string->length &&
                    memcmp(string->chars, prefix->chars, prefix->length) == 0;

  return BOOL_VAL(startsWith);
}

static Value strEndsWithNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_ends_with", 2, argCount);
  assertArgIsString(vm, "@str_ends_with", args, 0);
  assertArgIsString(vm, "@str_ends_with", args, 1);

  ObjString *string = AS_STRING(args[0]);
  ObjString *suffix = AS_STRING(args[1]);

  bool endsWith = suffix->length <= string->length &&
                  memcmp(string->chars + string->length - suffix->length,
                         suffix->chars, suffix->length) == 0;

  return BOOL_VAL(endsWith);
}

// The whitespace strTrim removes. Not isspace(), which depends on the locale.
static bool isTrimmedChar(char c) {
  return c == ' ' || c == '\t' || c == '\n' || c == '\r';
}

static Value strTrimNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_trim", 1, argCount);
  assertArgIsString(vm, "@str_trim", args, 0);

  ObjString *string = AS_STRING(args[0]);

  int start = 0;
  int end = string->length;

  while (start < end && isTrimmedChar(string->chars[start])) {
    start++;
  }

  while (end > start && isTrimmedChar(string->chars[end - 1])) {
    end--;
  }

  return OBJ_VAL(copyString(vm->gc, string->chars + start, end - start));
}

// Copies a string, changing only the ASCII letters 'a'-'z' (or 'A'-'Z'). Every
// other byte, including the bytes of multi-byte characters, is kept as is.
static Value changeAsciiCase(VM *vm, ObjString *string, bool toUpper) {
  // The string is still an argument on the VM stack, so it stays reachable if
  // this allocation triggers a collection.
  char *chars = ALLOCATE(vm->gc, char, string->length + 1);

  for (int i = 0; i < string->length; i++) {
    char c = string->chars[i];

    if (toUpper && c >= 'a' && c <= 'z') {
      c = (char)(c - 'a' + 'A');
    } else if (!toUpper && c >= 'A' && c <= 'Z') {
      c = (char)(c - 'A' + 'a');
    }

    chars[i] = c;
  }

  chars[string->length] = '\0';

  return OBJ_VAL(takeString(vm->gc, chars, string->length));
}

static Value strToUpperNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_to_upper", 1, argCount);
  assertArgIsString(vm, "@str_to_upper", args, 0);

  return changeAsciiCase(vm, AS_STRING(args[0]), true);
}

static Value strToLowerNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_to_lower", 1, argCount);
  assertArgIsString(vm, "@str_to_lower", args, 0);

  return changeAsciiCase(vm, AS_STRING(args[0]), false);
}

static Value strRepeatNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_repeat", 2, argCount);
  assertArgIsString(vm, "@str_repeat", args, 0);
  assertArgIsNumber(vm, "@str_repeat", args, 1);

  ObjString *string = AS_STRING(args[0]);
  double number = numberArg(args[1]);

  assertNonNegativeNumber(vm, "@str_repeat", number, 1);
  assertWholeNumber(vm, "@str_repeat", number, 1);

  // A count of 0 repeats nothing
  if (string->length == 0 || number < 1) {
    return OBJ_VAL(copyString(vm->gc, "", 0));
  }

  // Written as a negated comparison so NaN is rejected too. Checking before
  // converting to int keeps the conversion and the multiplication from
  // overflowing.
  if (!(number <= (double)(INT_MAX - 1) / string->length)) {
    raiseError(vm, "function @str_repeat result is too large.");
  }

  int count = (int)number;
  int length = string->length * count;

  char *chars = ALLOCATE(vm->gc, char, length + 1);

  for (int i = 0; i < count; i++) {
    memcpy(chars + i * string->length, string->chars, string->length);
  }

  chars[length] = '\0';

  return OBJ_VAL(takeString(vm->gc, chars, length));
}

// Appends a copy of `length` bytes to an array as a new string. The new string
// is held on the VM stack while the array grows, since growing the array can
// start a collection before the string is reachable from anywhere else.
static void appendStringCopy(VM *vm, ObjList *array, const char *chars,
                             int length) {
  ObjString *piece = copyString(vm->gc, chars, length);

  pushOnStack(OBJ_VAL(piece));
  writeValueToListObj(vm->gc, array, OBJ_VAL(piece));
  popFromStack();
}

static Value strSplitNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_split", 2, argCount);
  assertArgIsString(vm, "@str_split", args, 0);
  assertArgIsString(vm, "@str_split", args, 1);

  ObjString *string = AS_STRING(args[0]);
  ObjString *separator = AS_STRING(args[1]);

  ObjList *result = newList(vm->gc);

  pushOnStack(OBJ_VAL(result)); // Protect from GC

  if (separator->length == 0) {
    // With no separator every byte becomes its own string
    for (int i = 0; i < string->length; i++) {
      appendStringCopy(vm, result, string->chars + i, 1);
    }
  } else {
    int start = 0;
    int found;

    while ((found = findBytes(string->chars, string->length, start,
                              separator->chars, separator->length)) >= 0) {
      appendStringCopy(vm, result, string->chars + start, found - start);
      start = found + separator->length;
    }

    appendStringCopy(vm, result, string->chars + start, string->length - start);
  }

  popFromStack(); // Clean up after GC protection

  return OBJ_VAL(result);
}

static Value strIndexOfNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_index_of", 2, argCount);
  assertArgIsString(vm, "@str_index_of", args, 0);
  assertArgIsString(vm, "@str_index_of", args, 1);

  ObjString *string = AS_STRING(args[0]);
  ObjString *sub = AS_STRING(args[1]);

  int index =
      findBytes(string->chars, string->length, 0, sub->chars, sub->length);

  if (index < 0)
    return optionNone(vm);

  return optionSome(vm, NUMBER_I64_VAL(index));
}

// Asserts a number is a whole position in the string: 0 up to and including
// its length. Returns it as an int.
static int assertStringPosition(VM *vm, const char *function, ObjString *string,
                                double number, int index) {
  assertWholeNumber(vm, function, number, index);

  // Written as a negated comparison so NaN is rejected too
  if (!(number >= 0 && number <= string->length)) {
    runtimeError(
        vm,
        "function %s expects argument %d to be between 0 and %d but got %g.",
        function, index + 1, string->length, number);
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  return (int)number;
}

static Value strSliceNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_slice", 3, argCount);
  assertArgIsString(vm, "@str_slice", args, 0);
  assertArgIsNumber(vm, "@str_slice", args, 1);
  assertArgIsNumber(vm, "@str_slice", args, 2);

  ObjString *string = AS_STRING(args[0]);

  int start =
      assertStringPosition(vm, "@str_slice", string, numberArg(args[1]), 1);
  int end =
      assertStringPosition(vm, "@str_slice", string, numberArg(args[2]), 2);

  if (start > end) {
    runtimeError(vm,
                 "function @str_slice expects argument 2 to be less than or "
                 "equal to argument 3.");
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  return OBJ_VAL(copyString(vm->gc, string->chars + start, end - start));
}

// Every byte of the string, in order, becomes one u8 element. The read is
// cast to uint8_t so bytes 128..255 are preserved even where `char` is signed.
static Value strToBytesNative(VM *vm, int argCount, Value *args) {
  assertArgCount(vm, "@str_to_bytes", 1, argCount);
  assertArgIsString(vm, "@str_to_bytes", args, 0);

  ObjString *string = AS_STRING(args[0]);

  ObjList *result = newList(vm->gc);

  pushOnStack(OBJ_VAL(result)); // Protect from GC

  for (int i = 0; i < string->length; i++) {
    writeValueToListObj(vm->gc, result,
                        NUMBER_U8_VAL((uint8_t)string->chars[i]));
  }

  popFromStack(); // Clean up after GC protection

  return OBJ_VAL(result);
}

// Replaces the first match of `old` in a string, or every match when `all` is
// true. Matches are found left to right and never overlap. A string with no
// matches is returned as is. An empty `old` never matches.
static Value replaceMatches(VM *vm, const char *function, int argCount,
                            Value *args, bool all) {
  assertArgCount(vm, function, 3, argCount);
  assertArgIsString(vm, function, args, 0);
  assertArgIsString(vm, function, args, 1);
  assertArgIsString(vm, function, args, 2);

  ObjString *string = AS_STRING(args[0]);
  ObjString *old = AS_STRING(args[1]);
  ObjString *replacement = AS_STRING(args[2]);

  if (old->length == 0) {
    return args[0];
  }

  int matches = 0;
  int at = findBytes(string->chars, string->length, 0, old->chars, old->length);

  while (at >= 0) {
    matches++;

    if (!all) {
      break;
    }

    at = findBytes(string->chars, string->length, at + old->length, old->chars,
                   old->length);
  }

  if (matches == 0) {
    return args[0];
  }

  // Done in long long so a large replacement can't overflow before the check
  long long length =
      (long long)string->length +
      (long long)matches * ((long long)replacement->length - old->length);

  if (length >= INT_MAX) {
    runtimeError(vm, "function %s result is too large.", function);
    exit(EXIT_CODE_RUNTIME_ERR);
  }

  // The string is still an argument on the VM stack, so it stays reachable if
  // this allocation triggers a collection.
  char *chars = ALLOCATE(vm->gc, char, (int)length + 1);
  int read = 0;
  int write = 0;

  for (int i = 0; i < matches; i++) {
    int next =
        findBytes(string->chars, string->length, read, old->chars, old->length);

    memcpy(chars + write, string->chars + read, next - read);
    write += next - read;

    memcpy(chars + write, replacement->chars, replacement->length);
    write += replacement->length;

    read = next + old->length;
  }

  memcpy(chars + write, string->chars + read, string->length - read);
  chars[length] = '\0';

  return OBJ_VAL(takeString(vm->gc, chars, (int)length));
}

static Value strReplaceNative(VM *vm, int argCount, Value *args) {
  return replaceMatches(vm, "@str_replace", argCount, args, false);
}

static Value strReplaceAllNative(VM *vm, int argCount, Value *args) {
  return replaceMatches(vm, "@str_replace_all", argCount, args, true);
}

const NativeDefinition nativeDefinitions[] = {
    {"@clock", clockNative},
    {"@version", versionNative},
    {"@exit", exitNative},
    {"@rand", randNative},
    {"@rand01", rand01Native},
    {"@rand_between", randBetweenNative},
    {"@ceil", ceilNative},
    {"@read_file_to_string", readFileToStringNative},
    {"@write_string_to_file", writeStringToFileNative},
    {"@number_to_string", numberToStringNative},
    {"@bool_to_string", boolToStringNative},
    {"@file_exists", fileExistsNative},
    {"@getenv", getEnvNative},
    {"@setenv", setEnvNative},
    {"@str_len", strLenNative},
    {"@arr_len", arrLenNative},
    {"@arr_contains", arrContainsNative},
    {"@arr_equal", arrEqualNative},
    {"@arr_copy", arrCopyNative},
    {"@arr_reverse", arrReverseNative},
    {"@arr_join", arrJoinNative},
    {"@arr_slice", arrSliceNative},
    {"@arr_concat", arrConcatNative},
    {"@arr_to_list", arrToListNative},
    {"@list_len", listLenNative},
    {"@typeof", typeofNative},
    {"@print", printNative},
    {"@println", printlnNative},
    {"@eprint", eprintNative},
    {"@eprintln", eprintlnNative},
    {"@argv", argvNative},
    {"@argc", argcNative},
    {"@parse_int", parseIntNative},
    {"@parse_float", parseFloatNative},
    {"@prompt", promptNative},
    {"@stdin", stdinNative},
    {"@list_push", listPushNative},
    {"@list_pop", listPopNative},
    {"@list_index_of", listIndexOfNative},
    {"@list_insert", listInsertNative},
    {"@list_remove", listRemoveNative},
    {"@list_clear", listClearNative},
    {"@list_contains", listContainsNative},
    {"@list_copy", listCopyNative},
    {"@list_is_empty", listIsEmptyNative},
    {"@list_equal", listEqualNative},
    {"@list_slice", listSliceNative},
    {"@list_concat", listConcatNative},
    {"@list_reverse", listReverseNative},
    {"@list_join", listJoinNative},
    {"@str_concat", strConcatNative},
    {"@is", isNative},
    {"@is_number", isNumberNative},
    {"@is_function", isFunctionNative},
    {"@is_bool", isBoolNative},
    {"@is_string", isStringNative},
    {"@is_nil", isNilNative},
    {"@str_is_empty", strIsEmptyNative},
    {"@floor", floorNative},
    {"@round", roundNative},
    {"@trunc", truncNative},
    {"@abs", absNative},
    {"@sqrt", sqrtNative},
    {"@pow", powNative},
    {"@min", minNative},
    {"@max", maxNative},
    {"@assert", assertNative},
    {"@panic", panicNative},
    {"@str_contains", strContainsNative},
    {"@str_starts_with", strStartsWithNative},
    {"@str_ends_with", strEndsWithNative},
    {"@str_trim", strTrimNative},
    {"@str_to_upper", strToUpperNative},
    {"@str_to_lower", strToLowerNative},
    {"@str_repeat", strRepeatNative},
    {"@str_split", strSplitNative},
    {"@str_index_of", strIndexOfNative},
    {"@str_slice", strSliceNative},
    {"@str_replace", strReplaceNative},
    {"@str_replace_all", strReplaceAllNative},
    {"@str_to_bytes", strToBytesNative},
    {"@now", nowNative}};

const int nativeDefinitionCount =
    (int)(sizeof(nativeDefinitions) / sizeof(nativeDefinitions[0]));

void defineAllNatives(VM *vm) {
  for (int i = 0; i < nativeDefinitionCount; i++) {
    defineNative(vm, nativeDefinitions[i].name, nativeDefinitions[i].function);
  }
}
