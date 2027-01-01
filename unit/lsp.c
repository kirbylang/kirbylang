// -std=c11 hides the POSIX functions these tests use unless asked for them
#ifdef __APPLE__
#define _DARWIN_C_SOURCE
#else
#define _XOPEN_SOURCE 700
#endif
#undef NDEBUG

#include <assert.h>
#include <ftw.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "../lib/cjson/cJSON.h"
#include "../src/lsp.h"
#include "../src/lsp_file_uri.h"
#include "../src/lsp_stdlib_cache.h"

/* The files of a folder that exist only in memory */

typedef struct {
  const char *path;
  const char *text;
} FakeFile;

typedef struct {
  const FakeFile *files;
  int count;
} FakeFolder;

static const FakeFile *findFile(const FakeFolder *folder, const char *path) {
  for (int i = 0; i < folder->count; i++) {
    if (strcmp(folder->files[i].path, path) == 0)
      return &folder->files[i];
  }

  return NULL;
}

static char *fakeRead(void *data, const char *path) {
  const FakeFile *file = findFile(data, path);

  if (file == NULL)
    return NULL;

  char *copy = malloc(strlen(file->text) + 1);
  assert(copy != NULL);
  strcpy(copy, file->text);
  return copy;
}

static bool fakeExists(void *data, const char *path) {
  return findFile(data, path) != NULL;
}

// What is directly in `folder`: a file, or the next folder on the way to one
static char **fakeList(void *data, const char *folder, int *count) {
  const FakeFolder *files = data;
  size_t length = strlen(folder);
  char **names = NULL;

  *count = 0;

  for (int i = 0; i < files->count; i++) {
    const char *path = files->files[i].path;
    char name[64];

    if (strncmp(path, folder, length) != 0 || path[length] != '/')
      continue;

    snprintf(name, sizeof name, "%s", path + length + 1);
    name[strcspn(name, "/")] = '\0';
    names = fileListAdd(names, count, name);
  }

  return names;
}

/* What the editor sends, built message by message */

typedef struct {
  char *text;
  size_t length;
} Input;

static void send(Input *input, cJSON *message) {
  char *body = cJSON_PrintUnformatted(message);
  size_t size = strlen(body) + 64;

  input->text = realloc(input->text, input->length + size);
  assert(input->text != NULL);
  input->length +=
      (size_t)snprintf(input->text + input->length, size,
                       "Content-Length: %zu\r\n\r\n%s", strlen(body), body);
  cJSON_free(body);
  cJSON_Delete(message);
}

static cJSON *newMessage(const char *method) {
  cJSON *message = cJSON_CreateObject();

  cJSON_AddStringToObject(message, "jsonrpc", "2.0");
  cJSON_AddStringToObject(message, "method", method);
  return message;
}

static void sendInitialize(Input *input, const char *folderUri) {
  cJSON *message = newMessage("initialize");
  cJSON *params = cJSON_AddObjectToObject(message, "params");

  cJSON_AddNumberToObject(message, "id", 1);
  cJSON_AddObjectToObject(params, "capabilities");

  if (folderUri != NULL) {
    cJSON *folders = cJSON_AddArrayToObject(params, "workspaceFolders");
    cJSON *folder = cJSON_CreateObject();

    cJSON_AddStringToObject(folder, "uri", folderUri);
    cJSON_AddItemToArray(folders, folder);
  }

  send(input, message);
}

static void sendOpen(Input *input, const char *uri, int version,
                     const char *text) {
  cJSON *message = newMessage("textDocument/didOpen");
  cJSON *params = cJSON_AddObjectToObject(message, "params");
  cJSON *document = cJSON_AddObjectToObject(params, "textDocument");

  cJSON_AddStringToObject(document, "uri", uri);
  cJSON_AddStringToObject(document, "languageId", "kirby");
  cJSON_AddNumberToObject(document, "version", version);
  cJSON_AddStringToObject(document, "text", text);
  send(input, message);
}

static void sendChange(Input *input, const char *uri, int version,
                       const char *text) {
  cJSON *message = newMessage("textDocument/didChange");
  cJSON *params = cJSON_AddObjectToObject(message, "params");
  cJSON *document = cJSON_AddObjectToObject(params, "textDocument");
  cJSON *changes = cJSON_AddArrayToObject(params, "contentChanges");
  cJSON *change = cJSON_CreateObject();

  cJSON_AddStringToObject(document, "uri", uri);
  cJSON_AddNumberToObject(document, "version", version);
  cJSON_AddStringToObject(change, "text", text);
  cJSON_AddItemToArray(changes, change);
  send(input, message);
}

static void sendClose(Input *input, const char *uri) {
  cJSON *message = newMessage("textDocument/didClose");
  cJSON *params = cJSON_AddObjectToObject(message, "params");
  cJSON *document = cJSON_AddObjectToObject(params, "textDocument");

  cJSON_AddStringToObject(document, "uri", uri);
  send(input, message);
}

static void sendDefinition(Input *input, const char *uri, int line,
                           int character) {
  cJSON *message = newMessage("textDocument/definition");
  cJSON *params = cJSON_AddObjectToObject(message, "params");
  cJSON *document = cJSON_AddObjectToObject(params, "textDocument");
  cJSON *position = cJSON_AddObjectToObject(params, "position");

  cJSON_AddNumberToObject(message, "id", 2);
  cJSON_AddStringToObject(document, "uri", uri);
  cJSON_AddNumberToObject(position, "line", line);
  cJSON_AddNumberToObject(position, "character", character);
  send(input, message);
}

static void sendEnd(Input *input) {
  cJSON *shutdown = newMessage("shutdown");

  cJSON_AddNumberToObject(shutdown, "id", 9);
  send(input, shutdown);
  send(input, newMessage("exit"));
}

/* What the server answers */

typedef struct {
  cJSON *items[32];
  int count;
  int exitCode;
} Output;

static void parseOutput(const char *text, Output *output) {
  static const char header[] = "Content-Length: ";

  while ((text = strstr(text, header)) != NULL) {
    size_t length = (size_t)strtoul(text + strlen(header), NULL, 10);
    const char *body = strstr(text, "\r\n\r\n") + 4;

    assert(output->count < 32);
    output->items[output->count] = cJSON_ParseWithLength(body, length);
    assert(output->items[output->count] != NULL);
    output->count++;
    text = body + length;
  }
}

static void freeOutput(Output *output) {
  for (int i = 0; i < output->count; i++)
    cJSON_Delete(output->items[i]);
}

/* Runs a whole session on `folder`, which stands in for the disk */
static Output runSession(Input *input, const FakeFolder *folder) {
  FileSource disk = {fakeRead, fakeExists, (void *)folder, fakeList};
  Output output = {0};
  char *written = NULL;
  size_t writtenSize = 0;
  FILE *in = fmemopen(input->text, input->length, "r");
  FILE *out = open_memstream(&written, &writtenSize);

  assert(in != NULL && out != NULL);
  output.exitCode = lspServeOn(in, out, &disk);
  fclose(in);
  fclose(out);

  parseOutput(written, &output);
  free(written);
  free(input->text);
  *input = (Input){0};
  return output;
}

/* The diagnostics the server last published for `uri`, or NULL */
static const cJSON *lastDiagnostics(const Output *output, const char *uri) {
  const cJSON *found = NULL;

  for (int i = 0; i < output->count; i++) {
    const cJSON *method =
        cJSON_GetObjectItemCaseSensitive(output->items[i], "method");
    const cJSON *params =
        cJSON_GetObjectItemCaseSensitive(output->items[i], "params");

    if (cJSON_IsString(method) &&
        strcmp(method->valuestring, "textDocument/publishDiagnostics") == 0 &&
        strcmp(cJSON_GetObjectItemCaseSensitive(params, "uri")->valuestring,
               uri) == 0)
      found = cJSON_GetObjectItemCaseSensitive(params, "diagnostics");
  }

  return found;
}

/* The result of the definition request, which is a location, a list or null */
static const cJSON *definitionResult(const Output *output) {
  for (int i = 0; i < output->count; i++) {
    const cJSON *id = cJSON_GetObjectItemCaseSensitive(output->items[i], "id");

    if (cJSON_IsNumber(id) && id->valueint == 2)
      return cJSON_GetObjectItemCaseSensitive(output->items[i], "result");
  }

  return NULL;
}

/* True if the location is in the file at `uri` and covers exactly the lines and
 * characters given */
static bool locationIs(const cJSON *location, const char *uri, int line,
                       int startCharacter, int endCharacter) {
  const cJSON *range = cJSON_GetObjectItemCaseSensitive(location, "range");
  const cJSON *start = cJSON_GetObjectItemCaseSensitive(range, "start");
  const cJSON *end = cJSON_GetObjectItemCaseSensitive(range, "end");
  const cJSON *found = cJSON_GetObjectItemCaseSensitive(location, "uri");

  return cJSON_IsString(found) && strcmp(found->valuestring, uri) == 0 &&
         cJSON_GetObjectItemCaseSensitive(start, "line")->valueint == line &&
         cJSON_GetObjectItemCaseSensitive(start, "character")->valueint ==
             startCharacter &&
         cJSON_GetObjectItemCaseSensitive(end, "line")->valueint == line &&
         cJSON_GetObjectItemCaseSensitive(end, "character")->valueint ==
             endCharacter;
}

static const char *messageAt(const cJSON *diagnostics, int index) {
  const cJSON *diagnostic = cJSON_GetArrayItem(diagnostics, index);
  return cJSON_GetObjectItemCaseSensitive(diagnostic, "message")->valuestring;
}

#define SHOP_URI "file:///work"
#define PROGRAM_URI "file:///work/bin/main.krb"
#define TILL_URI "file:///work/src/till.krb"

static const char *const PROGRAM =
    "use shop::till::total; fun main(): unit {\n  let sum: i64 = total();\n}\n";

static const FakeFile SHOP_FILES[] = {
    {"/work/kirby.project.toml", "name = \"shop\"\n"},
    {"/work/src/till.krb", "pub fun total(): i64 { return 3; }\n"}};

static const FakeFolder SHOP = {SHOP_FILES, 2};

static void test_a_program_is_checked_with_the_modules_of_the_workspace(void) {
  Input input = {0};

  sendInitialize(&input, SHOP_URI);
  sendOpen(&input, PROGRAM_URI, 1, PROGRAM);
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);
  const cJSON *diagnostics = lastDiagnostics(&output, PROGRAM_URI);

  assert(output.exitCode == 0);
  assert(diagnostics != NULL);
  assert(cJSON_GetArraySize(diagnostics) == 0);
  freeOutput(&output);
}

static void
test_a_program_is_checked_against_the_unsaved_text_of_a_module(void) {
  Input input = {0};

  sendInitialize(&input, SHOP_URI);
  sendOpen(&input, TILL_URI, 1, "pub fun total(): i64 { return \"three\"; }\n");
  sendOpen(&input, PROGRAM_URI, 1, PROGRAM);
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);
  const cJSON *diagnostics = lastDiagnostics(&output, PROGRAM_URI);

  assert(output.exitCode == 0);
  assert(diagnostics != NULL);
  assert(cJSON_GetArraySize(diagnostics) == 1);
  assert(strncmp(messageAt(diagnostics, 0), "src/till.krb:1:", 15) == 0);
  freeOutput(&output);
}

static const char *const TILL_RETURNING_BOOL =
    "pub fun total(): bool { return true; }\n";

static void test_a_program_is_checked_again_when_its_module_is_edited(void) {
  Input input = {0};

  sendInitialize(&input, SHOP_URI);
  sendOpen(&input, TILL_URI, 1, "pub fun total(): i64 { return 3; }\n");
  sendOpen(&input, PROGRAM_URI, 1, PROGRAM);
  sendChange(&input, TILL_URI, 2, TILL_RETURNING_BOOL);
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);
  const cJSON *diagnostics = lastDiagnostics(&output, PROGRAM_URI);

  assert(output.exitCode == 0);
  assert(diagnostics != NULL);
  assert(cJSON_GetArraySize(diagnostics) == 1);
  assert(strncmp(messageAt(diagnostics, 0), "Expected i64", 12) == 0);
  freeOutput(&output);
}

static void
test_a_program_is_checked_again_when_its_edited_module_closes(void) {
  Input input = {0};

  sendInitialize(&input, SHOP_URI);
  sendOpen(&input, TILL_URI, 1, TILL_RETURNING_BOOL);
  sendOpen(&input, PROGRAM_URI, 1, PROGRAM);
  sendClose(&input, TILL_URI);
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);
  const cJSON *program = lastDiagnostics(&output, PROGRAM_URI);
  const cJSON *till = lastDiagnostics(&output, TILL_URI);

  assert(output.exitCode == 0);
  assert(program != NULL);
  assert(cJSON_GetArraySize(program) == 0);
  assert(till != NULL);
  assert(cJSON_GetArraySize(till) == 0);
  freeOutput(&output);
}

// True if the program, opened after the editor opened `folderUri`, has no
// errors
static bool programIsClean(const char *folderUri, const char *uri,
                           const FakeFolder *folder) {
  Input input = {0};

  sendInitialize(&input, folderUri);
  sendOpen(&input, uri, 1, PROGRAM);
  sendEnd(&input);

  Output output = runSession(&input, folder);
  const cJSON *diagnostics = lastDiagnostics(&output, uri);
  bool clean = diagnostics != NULL && cJSON_GetArraySize(diagnostics) == 0;

  freeOutput(&output);
  return clean;
}

static void test_a_program_is_checked_when_the_editor_opened_its_folder(void) {
  assert(programIsClean("file:///work/bin", PROGRAM_URI, &SHOP));
}

static void test_a_program_is_checked_when_the_editor_opened_no_folder(void) {
  assert(programIsClean(NULL, PROGRAM_URI, &SHOP));
}

static void
test_a_program_is_checked_when_the_editor_opened_a_folder_around_its_project(
    void) {
  assert(programIsClean("file:///", PROGRAM_URI, &SHOP));
}

static void test_a_program_is_checked_with_the_project_nearest_to_it(void) {
  static const FakeFile files[] = {
      {"/work/kirby.project.toml", "name = \"shop\"\n"},
      {"/work/src/till.krb", "pub fun total(): i64 { return 3; }\n"},
      {"/work/inner/kirby.project.toml", "name = \"shop\"\n"},
      {"/work/inner/src/own.krb", "pub fun other(): i64 { return 1; }\n"}};
  static const FakeFolder nested = {files, 4};

  assert(!programIsClean(SHOP_URI, "file:///work/inner/bin/main.krb", &nested));
}

static const FakeFile PRICE_FILES[] = {
    {"/work/my shop/kirby.project.toml", "name = \"shop\"\n"},
    {"/work/my shop/src/till.krb", "pub fun total(): i64 { return 3; }\n"}};

static const FakeFolder PRICE_SHOP = {PRICE_FILES, 2};

static void test_definition_of_a_module_function_is_in_the_module_file(void) {
  Input input = {0};

  sendInitialize(&input, SHOP_URI);
  sendOpen(&input, PROGRAM_URI, 1, PROGRAM);
  sendDefinition(&input, PROGRAM_URI, 1, 20);
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);

  assert(output.exitCode == 0);
  assert(locationIs(definitionResult(&output), TILL_URI, 0, 8, 13));
  freeOutput(&output);
}

static void test_definition_in_a_module_uses_the_text_the_editor_holds(void) {
  Input input = {0};

  // The name follows a character that takes two UTF-16 units, and the disk's
  // text has the name at another place
  sendInitialize(&input, SHOP_URI);
  sendOpen(&input, TILL_URI, 1,
           "fun face(): string { return \"\xf0\x9f\x98\x80\"; } "
           "pub fun total(): i64 { return 3; }\n");
  sendOpen(&input, PROGRAM_URI, 1, PROGRAM);
  sendDefinition(&input, PROGRAM_URI, 1, 20);
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);

  assert(locationIs(definitionResult(&output), TILL_URI, 0, 44, 49));
  freeOutput(&output);
}

static void test_the_uri_of_a_module_file_encodes_its_path(void) {
  Input input = {0};

  sendInitialize(&input, "file:///work/my%20shop");
  sendOpen(&input, "file:///work/my%20shop/bin/main.krb", 1, PROGRAM);
  sendDefinition(&input, "file:///work/my%20shop/bin/main.krb", 1, 20);
  sendEnd(&input);

  Output output = runSession(&input, &PRICE_SHOP);

  assert(locationIs(definitionResult(&output),
                    "file:///work/my%20shop/src/till.krb", 0, 8, 13));
  freeOutput(&output);
}

static const char *const OPTION_PROGRAM =
    "fun main(): unit {\n  let found: Option[i64] = Option::Some(1);\n}\n";

static int removeEntry(const char *path, const struct stat *info, int type,
                       struct FTW *position) {
  (void)info;
  (void)type;
  (void)position;
  return remove(path);
}

static void removeFolder(const char *folder) {
  assert(nftw(folder, removeEntry, 8, FTW_DEPTH | FTW_PHYS) == 0);
}

static char *makeCacheFolder(void) {
  char *folder = malloc(64);

  assert(folder != NULL);
  strcpy(folder, "/tmp/krb-lsp-unit-XXXXXX");
  assert(mkdtemp(folder) != NULL);
  setenv("KRB_LSP_CACHE_DIR", folder, 1);
  return folder;
}

static void test_definition_of_a_stdlib_enum_is_in_the_cache_file(void) {
  char *folder = makeCacheFolder();
  Input input = {0};

  sendInitialize(&input, SHOP_URI);
  sendOpen(&input, PROGRAM_URI, 1, OPTION_PROGRAM);
  sendDefinition(&input, PROGRAM_URI, 1, 15);
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);
  char *path = lspStdlibCacheFile();
  char *uri = lspFileUriFromPath(path);

  // `enum Option[T] {` is on line 1468 of the stdlib
  assert(locationIs(definitionResult(&output), uri, 1481, 13, 19));
  free(uri);
  free(path);
  removeFolder(folder);
  free(folder);
  freeOutput(&output);
  unsetenv("KRB_LSP_CACHE_DIR");
}

static void test_definition_of_a_stdlib_enum_is_nothing_without_a_cache(void) {
  char *folder = makeCacheFolder();
  char *plain = malloc(strlen(folder) + 16);

  assert(plain != NULL);
  sprintf(plain, "%s/plain", folder);

  FILE *file = fopen(plain, "w");

  assert(file != NULL);
  fclose(file);
  strcat(plain, "/cache");
  setenv("KRB_LSP_CACHE_DIR", plain, 1);

  Input input = {0};

  sendInitialize(&input, SHOP_URI);
  sendOpen(&input, PROGRAM_URI, 1, OPTION_PROGRAM);
  sendDefinition(&input, PROGRAM_URI, 1, 15);
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);

  assert(cJSON_IsNull(definitionResult(&output)));
  free(plain);
  removeFolder(folder);
  free(folder);
  freeOutput(&output);
  unsetenv("KRB_LSP_CACHE_DIR");
}

/* A rename by an editor that takes `documentChanges` */
static void sendRename(Input *input, const char *uri, int line, int character,
                       const char *newName) {
  cJSON *message = newMessage("textDocument/rename");
  cJSON *params = cJSON_AddObjectToObject(message, "params");
  cJSON *document = cJSON_AddObjectToObject(params, "textDocument");
  cJSON *position = cJSON_AddObjectToObject(params, "position");

  cJSON_AddNumberToObject(message, "id", 2);
  cJSON_AddStringToObject(document, "uri", uri);
  cJSON_AddNumberToObject(position, "line", line);
  cJSON_AddNumberToObject(position, "character", character);
  cJSON_AddStringToObject(params, "newName", newName);
  send(input, message);
}

static void sendInitializeTakingDocumentChanges(Input *input) {
  cJSON *message = newMessage("initialize");
  cJSON *params = cJSON_AddObjectToObject(message, "params");
  cJSON *capabilities = cJSON_AddObjectToObject(params, "capabilities");
  cJSON *workspace = cJSON_AddObjectToObject(capabilities, "workspace");
  cJSON *workspaceEdit = cJSON_AddObjectToObject(workspace, "workspaceEdit");

  cJSON_AddNumberToObject(message, "id", 1);
  cJSON_AddBoolToObject(workspaceEdit, "documentChanges", true);
  send(input, message);
}

/* The `textDocument` of the change to `uri` in the rename's answer */
static const cJSON *changedDocument(const Output *output, const char *uri) {
  const cJSON *result = definitionResult(output);
  const cJSON *change = NULL;

  cJSON_ArrayForEach(
      change, cJSON_GetObjectItemCaseSensitive(result, "documentChanges")) {
    const cJSON *document =
        cJSON_GetObjectItemCaseSensitive(change, "textDocument");

    if (strcmp(cJSON_GetObjectItemCaseSensitive(document, "uri")->valuestring,
               uri) == 0)
      return document;
  }

  return NULL;
}

static void test_a_rename_gives_no_version_for_a_file_that_is_not_open(void) {
  Input input = {0};

  sendInitializeTakingDocumentChanges(&input);
  sendOpen(&input, PROGRAM_URI, 4, PROGRAM);
  sendRename(&input, PROGRAM_URI, 1, 20, "takings");
  sendEnd(&input);

  Output output = runSession(&input, &SHOP);
  const cJSON *program = changedDocument(&output, PROGRAM_URI);
  const cJSON *till = changedDocument(&output, TILL_URI);

  assert(program != NULL && till != NULL);
  assert(cJSON_GetObjectItemCaseSensitive(program, "version")->valueint == 4);
  assert(cJSON_IsNull(cJSON_GetObjectItemCaseSensitive(till, "version")));
  freeOutput(&output);
}

int main(void) {
  test_definition_of_a_module_function_is_in_the_module_file();
  test_definition_in_a_module_uses_the_text_the_editor_holds();
  test_the_uri_of_a_module_file_encodes_its_path();
  test_definition_of_a_stdlib_enum_is_in_the_cache_file();
  test_definition_of_a_stdlib_enum_is_nothing_without_a_cache();
  test_a_program_is_checked_with_the_modules_of_the_workspace();
  test_a_program_is_checked_against_the_unsaved_text_of_a_module();
  test_a_program_is_checked_again_when_its_module_is_edited();
  test_a_program_is_checked_again_when_its_edited_module_closes();
  test_a_program_is_checked_when_the_editor_opened_its_folder();
  test_a_program_is_checked_when_the_editor_opened_no_folder();
  test_a_program_is_checked_when_the_editor_opened_a_folder_around_its_project();
  test_a_program_is_checked_with_the_project_nearest_to_it();
  test_a_rename_gives_no_version_for_a_file_that_is_not_open();

  puts("All lsp tests passed");
  return 0;
}
