#define _POSIX_C_SOURCE 200809L

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <unistd.h>

#include "../lib/cjson/cJSON.h"
#include "common.h"
#include "hover_docs.h"
#include "lsp.h"
#include "lsp_code_action.h"
#include "lsp_collect_errors.h"
#include "lsp_completion.h"
#include "lsp_definition.h"
#include "lsp_documents.h"
#include "lsp_file_uri.h"
#include "lsp_hover.h"
#include "lsp_outline.h"
#include "lsp_references.h"
#include "lsp_rename.h"
#include "lsp_signature.h"
#include "lsp_stdlib_cache.h"
#include "lsp_text_range.h"
#include "project.h"
#include "strbuf.h"

/* Error codes defined by JSON-RPC and the Language Server Protocol */
#define PARSE_ERROR -32700
#define INVALID_REQUEST -32600
#define METHOD_NOT_FOUND -32601
#define INVALID_PARAMS -32602
#define SERVER_NOT_INITIALIZED -32002
#define REQUEST_FAILED -32803

/* The insertTextFormat of a text that says where the cursor goes */
#define SNIPPET_FORMAT 2

#define MAX_HEADER_LINE 1024
#define MAX_CONTENT_LENGTH (64 * 1024 * 1024)

typedef struct {
  FILE *out;
  bool initialized;
  bool shuttingDown;
  LspDocuments documents;
  /* The workspace folder as a path, or NULL when the client has none */
  char *root;
  /* The client can show an outline entry under another */
  bool showsNestedSymbols;
  /* The client can ask what a rename would change the name of */
  bool preparesRename;
  /* The client takes edits that say which version of a file they are for */
  bool takesDocumentChanges;
  /* The client takes code actions, and not only commands */
  bool takesCodeActions;
  /* The client has the command `kirby.renameAt` */
  bool renamesAfterExtract;
  /* The client can ask the user whether a suggestion replaces the whole word or
   * only the part before the cursor */
  bool takesInsertReplace;
  /* The client can place the cursor in the text of a suggestion */
  bool takesSnippets;
  /* The user wants a suggested function with its parentheses */
  bool addsParentheses;
  /* The client knows what to show for a suggestion of these kinds */
  bool knowsStructKind;
  bool knowsEnumMemberKind;
  bool knowsTypeParameterKind;
  /* The client finds a parameter by its place in the text of a signature */
  bool takesLabelOffsets;
} Server;

typedef enum {
  READ_MESSAGE,
  READ_END, /* the input closed between two messages */
  READ_FAILED
} ReadStatus;

static void *checkAllocation(void *pointer) {
  if (pointer == NULL) {
    fprintf(stderr, "krb lsp: not enough memory\n");
    exit(EXIT_CODE_OS_ERR);
  }

  return pointer;
}

static ReadStatus readError(const char *message) {
  fprintf(stderr, "krb lsp: %s\n", message);
  return READ_FAILED;
}

/* Reads a header line without its line ending */
static ReadStatus readHeaderLine(FILE *in, char *line, bool atMessageStart) {
  size_t length = 0;
  int c;

  while ((c = getc(in)) != '\n') {
    if (c == EOF) {
      if (atMessageStart && length == 0)
        return READ_END;

      return readError("the input ended inside a message");
    }

    if (length == MAX_HEADER_LINE - 1)
      return readError("a message header line is too long");

    line[length++] = (char)c;
  }

  if (length > 0 && line[length - 1] == '\r')
    length--;

  line[length] = '\0';
  return READ_MESSAGE;
}

static bool parseContentLength(const char *text, size_t *length) {
  while (*text == ' ' || *text == '\t')
    text++;

  size_t value = 0;
  const char *digit = text;

  for (; *digit >= '0' && *digit <= '9'; digit++) {
    value = value * 10 + (size_t)(*digit - '0');

    if (value > MAX_CONTENT_LENGTH)
      return false;
  }

  if (digit == text || *digit != '\0')
    return false;

  *length = value;
  return true;
}

/* Reads one message. On READ_MESSAGE the caller frees `*body`, which holds
 * `*length` bytes and a terminating zero. */
static ReadStatus readMessage(FILE *in, char **body, size_t *length) {
  static const char name[] = "Content-Length:";
  char line[MAX_HEADER_LINE];
  bool atMessageStart = true;
  bool hasLength = false;

  for (;;) {
    ReadStatus status = readHeaderLine(in, line, atMessageStart);

    if (status != READ_MESSAGE)
      return status;

    atMessageStart = false;

    if (line[0] == '\0')
      break;

    /* Other headers, such as Content-Type, are not needed */
    if (strncasecmp(line, name, strlen(name)) == 0) {
      if (!parseContentLength(line + strlen(name), length))
        return readError("a message header has an invalid Content-Length");

      hasLength = true;
    }
  }

  if (!hasLength)
    return readError("a message header has no Content-Length");

  *body = checkAllocation(malloc(*length + 1));

  if (fread(*body, 1, *length, in) != *length) {
    free(*body);
    return readError("the input ended inside a message");
  }

  (*body)[*length] = '\0';
  return READ_MESSAGE;
}

/* Frees `message` after sending it */
static void sendMessage(Server *server, cJSON *message) {
  char *text = checkAllocation(cJSON_PrintUnformatted(message));

  fprintf(server->out, "Content-Length: %zu\r\n\r\n%s", strlen(text), text);
  fflush(server->out);

  cJSON_free(text);
  cJSON_Delete(message);
}

/* A response to the request `id`, or to an unknown request if `id` is NULL */
static cJSON *newResponse(const cJSON *id) {
  cJSON *response = checkAllocation(cJSON_CreateObject());
  cJSON *idCopy = id != NULL ? cJSON_Duplicate(id, true) : cJSON_CreateNull();

  checkAllocation(cJSON_AddStringToObject(response, "jsonrpc", "2.0"));
  cJSON_AddItemToObject(response, "id", checkAllocation(idCopy));
  return response;
}

/* Takes ownership of `result` */
static void sendResult(Server *server, const cJSON *id, cJSON *result) {
  cJSON *response = newResponse(id);

  cJSON_AddItemToObject(response, "result", checkAllocation(result));
  sendMessage(server, response);
}

static void sendError(Server *server, const cJSON *id, int code,
                      const char *message) {
  cJSON *response = newResponse(id);
  cJSON *error = checkAllocation(cJSON_AddObjectToObject(response, "error"));

  checkAllocation(cJSON_AddNumberToObject(error, "code", code));
  checkAllocation(cJSON_AddStringToObject(error, "message", message));
  sendMessage(server, response);
}

static void sendNotification(Server *server, const char *method,
                             cJSON *params) {
  cJSON *message = checkAllocation(cJSON_CreateObject());

  checkAllocation(cJSON_AddStringToObject(message, "jsonrpc", "2.0"));
  checkAllocation(cJSON_AddStringToObject(message, "method", method));
  cJSON_AddItemToObject(message, "params", checkAllocation(params));
  sendMessage(server, message);
}

static cJSON *positionJson(LspTextPosition position) {
  cJSON *json = checkAllocation(cJSON_CreateObject());

  checkAllocation(cJSON_AddNumberToObject(json, "line", position.line));
  checkAllocation(
      cJSON_AddNumberToObject(json, "character", position.character));
  return json;
}

static cJSON *diagnosticJson(const char *text, const LspCollectedError *error) {
  LspTextRange range =
      lspTextRangeFromBytes(text, error->startLine, error->startColumn,
                            error->endLine, error->endColumn);
  cJSON *diagnostic = checkAllocation(cJSON_CreateObject());
  cJSON *rangeJson =
      checkAllocation(cJSON_AddObjectToObject(diagnostic, "range"));

  cJSON_AddItemToObject(rangeJson, "start", positionJson(range.start));
  cJSON_AddItemToObject(rangeJson, "end", positionJson(range.end));
  checkAllocation(cJSON_AddNumberToObject(diagnostic, "severity", 1));
  checkAllocation(cJSON_AddStringToObject(diagnostic, "source", "kirby"));
  checkAllocation(
      cJSON_AddStringToObject(diagnostic, "message", error->message));
  return diagnostic;
}

/* Sends the errors found in `document`. A NULL `document` sends an empty list
 * for `uri`, which clears what the editor shows. */
static void publishDiagnostics(Server *server, const char *uri,
                               const LspDocument *document,
                               const LspCollectedErrors *errors) {
  cJSON *params = checkAllocation(cJSON_CreateObject());
  cJSON *list;

  checkAllocation(cJSON_AddStringToObject(params, "uri", uri));

  if (document != NULL)
    checkAllocation(
        cJSON_AddNumberToObject(params, "version", document->version));

  list = checkAllocation(cJSON_AddArrayToObject(params, "diagnostics"));

  for (int i = 0; document != NULL && i < errors->count; i++) {
    if (strcmp(errors->items[i].path, document->path) == 0)
      cJSON_AddItemToArray(list,
                           diagnosticJson(document->text, &errors->items[i]));
  }

  sendNotification(server, "textDocument/publishDiagnostics", params);
}

static void checkDocument(Server *server, const char *uri) {
  const LspDocument *document = lspDocumentsFindUri(&server->documents, uri);

  if (document == NULL)
    return;

  FileSource source = lspDocumentsFileSource(&server->documents);
  LspCollectedErrors errors = {0};

  char *root = projectFindRoot(&source, document->path);

  lspCollectErrors(&source, root != NULL ? root : server->root, document->path,
                   &errors);
  free(root);
  publishDiagnostics(server, uri, document, &errors);
  lspCollectedErrorsFree(&errors);
}

/* Checks the document at `uri` first, then every other open document. A
 * document is checked with the text of the others, such as the libraries of its
 * project, so a change to one can change the errors of another. */
static void checkOpenDocuments(Server *server, const char *uri) {
  checkDocument(server, uri);

  for (int i = 0; i < server->documents.count; i++) {
    const char *other = server->documents.items[i].uri;

    if (strcmp(other, uri) != 0)
      checkDocument(server, other);
  }
}

/* The names the protocol gives to the kinds of code action */
static const struct {
  LspActionKind kind;
  const char *name;
} ACTION_KINDS[] = {{LSP_ACTION_QUICK_FIX, "quickfix"},
                    {LSP_ACTION_EXTRACT, "refactor.extract"}};

#define ACTION_KIND_COUNT (sizeof(ACTION_KINDS) / sizeof(ACTION_KINDS[0]))

static void addString(cJSON *array, const char *text) {
  cJSON_AddItemToArray(array, checkAllocation(cJSON_CreateString(text)));
}

static cJSON *initializeResult(const Server *server) {
  cJSON *result = checkAllocation(cJSON_CreateObject());

  cJSON *capabilities =
      checkAllocation(cJSON_AddObjectToObject(result, "capabilities"));
  cJSON *sync = checkAllocation(
      cJSON_AddObjectToObject(capabilities, "textDocumentSync"));

  /* Open and close are reported, and every change carries the whole text */
  checkAllocation(cJSON_AddBoolToObject(sync, "openClose", true));
  checkAllocation(cJSON_AddNumberToObject(sync, "change", 1));
  checkAllocation(cJSON_AddBoolToObject(capabilities, "hoverProvider", true));
  checkAllocation(
      cJSON_AddBoolToObject(capabilities, "definitionProvider", true));
  checkAllocation(
      cJSON_AddBoolToObject(capabilities, "documentSymbolProvider", true));

  cJSON *completion = checkAllocation(
      cJSON_AddObjectToObject(capabilities, "completionProvider"));
  cJSON *triggers =
      checkAllocation(cJSON_AddArrayToObject(completion, "triggerCharacters"));

  checkAllocation(cJSON_AddBoolToObject(completion, "resolveProvider", true));

  /* Editors ask by themselves only for letters */
  addString(triggers, ".");
  addString(triggers, ":");
  addString(triggers, "@");

  cJSON *signatures = checkAllocation(
      cJSON_AddObjectToObject(capabilities, "signatureHelpProvider"));
  cJSON *opening =
      checkAllocation(cJSON_AddArrayToObject(signatures, "triggerCharacters"));
  cJSON *updating = checkAllocation(
      cJSON_AddArrayToObject(signatures, "retriggerCharacters"));

  addString(opening, "(");
  addString(opening, ",");
  /* A signature that is shown goes away after its call */
  addString(updating, ")");

  checkAllocation(
      cJSON_AddBoolToObject(capabilities, "referencesProvider", true));

  if (server->preparesRename) {
    cJSON *rename = checkAllocation(
        cJSON_AddObjectToObject(capabilities, "renameProvider"));
    checkAllocation(cJSON_AddBoolToObject(rename, "prepareProvider", true));
  } else {
    checkAllocation(
        cJSON_AddBoolToObject(capabilities, "renameProvider", true));
  }

  if (server->takesCodeActions) {
    cJSON *actions = checkAllocation(
        cJSON_AddObjectToObject(capabilities, "codeActionProvider"));
    cJSON *kinds =
        checkAllocation(cJSON_AddArrayToObject(actions, "codeActionKinds"));

    for (size_t i = 0; i < ACTION_KIND_COUNT; i++)
      addString(kinds, ACTION_KINDS[i].name);
  }

  cJSON *info = checkAllocation(cJSON_AddObjectToObject(result, "serverInfo"));
  checkAllocation(cJSON_AddStringToObject(info, "name", "krb"));
  return result;
}

/* The folder the client opened, from the first workspace folder or else the
 * root URI. NULL when there is none or it is not a file on this machine. */
static char *workspaceRoot(const cJSON *params) {
  const cJSON *uri = NULL;
  const cJSON *folders =
      cJSON_GetObjectItemCaseSensitive(params, "workspaceFolders");

  if (cJSON_IsArray(folders))
    uri =
        cJSON_GetObjectItemCaseSensitive(cJSON_GetArrayItem(folders, 0), "uri");

  if (!cJSON_IsString(uri))
    uri = cJSON_GetObjectItemCaseSensitive(params, "rootUri");

  if (!cJSON_IsString(uri))
    return NULL;

  char *path = lspFileUriToPath(uri->valuestring);

  if (path == NULL)
    return NULL;

  /* "/" is the only path that ends in a slash and is not trimmed */
  size_t length = strlen(path);

  while (length > 1 && path[length - 1] == '/')
    path[--length] = '\0';

  return path;
}

static bool showsNestedSymbols(const cJSON *params) {
  const cJSON *capabilities =
      cJSON_GetObjectItemCaseSensitive(params, "capabilities");
  const cJSON *textDocument =
      cJSON_GetObjectItemCaseSensitive(capabilities, "textDocument");
  const cJSON *documentSymbol =
      cJSON_GetObjectItemCaseSensitive(textDocument, "documentSymbol");

  return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(
      documentSymbol, "hierarchicalDocumentSymbolSupport"));
}

static bool preparesRename(const cJSON *params) {
  const cJSON *capabilities =
      cJSON_GetObjectItemCaseSensitive(params, "capabilities");
  const cJSON *textDocument =
      cJSON_GetObjectItemCaseSensitive(capabilities, "textDocument");
  const cJSON *rename =
      cJSON_GetObjectItemCaseSensitive(textDocument, "rename");

  return cJSON_IsTrue(
      cJSON_GetObjectItemCaseSensitive(rename, "prepareSupport"));
}

static bool takesDocumentChanges(const cJSON *params) {
  const cJSON *capabilities =
      cJSON_GetObjectItemCaseSensitive(params, "capabilities");
  const cJSON *workspace =
      cJSON_GetObjectItemCaseSensitive(capabilities, "workspace");
  const cJSON *workspaceEdit =
      cJSON_GetObjectItemCaseSensitive(workspace, "workspaceEdit");

  return cJSON_IsTrue(
      cJSON_GetObjectItemCaseSensitive(workspaceEdit, "documentChanges"));
}

static bool takesCodeActions(const cJSON *params) {
  const cJSON *capabilities =
      cJSON_GetObjectItemCaseSensitive(params, "capabilities");
  const cJSON *textDocument =
      cJSON_GetObjectItemCaseSensitive(capabilities, "textDocument");
  const cJSON *codeAction =
      cJSON_GetObjectItemCaseSensitive(textDocument, "codeAction");

  return cJSON_IsObject(
      cJSON_GetObjectItemCaseSensitive(codeAction, "codeActionLiteralSupport"));
}

/* Whether the client supports the feature `name` of a suggestion */
static bool supportsInCompletionItem(const cJSON *params, const char *name) {
  const cJSON *capabilities =
      cJSON_GetObjectItemCaseSensitive(params, "capabilities");
  const cJSON *textDocument =
      cJSON_GetObjectItemCaseSensitive(capabilities, "textDocument");
  const cJSON *completion =
      cJSON_GetObjectItemCaseSensitive(textDocument, "completion");
  const cJSON *item =
      cJSON_GetObjectItemCaseSensitive(completion, "completionItem");

  return cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(item, name));
}

/* The setting the client sends as `completion.addParentheses` */
static bool addsParentheses(const cJSON *params) {
  const cJSON *options =
      cJSON_GetObjectItemCaseSensitive(params, "initializationOptions");
  const cJSON *completion =
      cJSON_GetObjectItemCaseSensitive(options, "completion");

  return cJSON_IsTrue(
      cJSON_GetObjectItemCaseSensitive(completion, "addParentheses"));
}

/* The setting the client sends as `codeAction.renameAfterExtract` */
static bool renamesAfterExtract(const cJSON *params) {
  const cJSON *options =
      cJSON_GetObjectItemCaseSensitive(params, "initializationOptions");
  const cJSON *codeAction =
      cJSON_GetObjectItemCaseSensitive(options, "codeAction");

  return cJSON_IsTrue(
      cJSON_GetObjectItemCaseSensitive(codeAction, "renameAfterExtract"));
}

static bool takesLabelOffsets(const cJSON *params) {
  const cJSON *capabilities =
      cJSON_GetObjectItemCaseSensitive(params, "capabilities");
  const cJSON *textDocument =
      cJSON_GetObjectItemCaseSensitive(capabilities, "textDocument");
  const cJSON *signatureHelp =
      cJSON_GetObjectItemCaseSensitive(textDocument, "signatureHelp");
  const cJSON *information =
      cJSON_GetObjectItemCaseSensitive(signatureHelp, "signatureInformation");
  const cJSON *parameter =
      cJSON_GetObjectItemCaseSensitive(information, "parameterInformation");

  return cJSON_IsTrue(
      cJSON_GetObjectItemCaseSensitive(parameter, "labelOffsetSupport"));
}

/* The kinds an old client knows go up to Reference, so it lists newer ones */
static bool knowsCompletionKind(const cJSON *params, LspCompletionKind kind) {
  const cJSON *capabilities =
      cJSON_GetObjectItemCaseSensitive(params, "capabilities");
  const cJSON *textDocument =
      cJSON_GetObjectItemCaseSensitive(capabilities, "textDocument");
  const cJSON *completion =
      cJSON_GetObjectItemCaseSensitive(textDocument, "completion");
  const cJSON *kinds =
      cJSON_GetObjectItemCaseSensitive(completion, "completionItemKind");
  const cJSON *known = NULL;

  cJSON_ArrayForEach(known,
                     cJSON_GetObjectItemCaseSensitive(kinds, "valueSet")) {
    if (cJSON_IsNumber(known) && (int)known->valuedouble == (int)kind)
      return true;
  }

  return false;
}

static const char *stringField(const cJSON *object, const char *name);

static cJSON *rangeJson(LspTextRange range) {
  cJSON *json = checkAllocation(cJSON_CreateObject());

  cJSON_AddItemToObject(json, "start", positionJson(range.start));
  cJSON_AddItemToObject(json, "end", positionJson(range.end));
  return json;
}

/* False when `json` is not a position */
static bool positionFrom(const cJSON *json, LspTextPosition *position) {
  const cJSON *line = cJSON_GetObjectItemCaseSensitive(json, "line");
  const cJSON *character = cJSON_GetObjectItemCaseSensitive(json, "character");

  if (!cJSON_IsNumber(line) || !cJSON_IsNumber(character))
    return false;

  *position =
      (LspTextPosition){(int)line->valuedouble, (int)character->valuedouble};
  return true;
}

/* The open document and position a textDocument request asks about. False when
 * the request is malformed or the document is not open. */
static bool requestedPosition(Server *server, const cJSON *params,
                              const LspDocument **document,
                              LspTextPosition *position) {
  const cJSON *identifier =
      cJSON_GetObjectItemCaseSensitive(params, "textDocument");
  const cJSON *where = cJSON_GetObjectItemCaseSensitive(params, "position");
  const char *uri = stringField(identifier, "uri");

  if (uri == NULL || !positionFrom(where, position))
    return false;

  *document = lspDocumentsFindUri(&server->documents, uri);
  return *document != NULL;
}

/* The answer to textDocument/hover: what is at the position, or null */
static cJSON *hoverResult(Server *server, const cJSON *params) {
  const LspDocument *open;
  LspTextPosition position;

  if (!requestedPosition(server, params, &open, &position))
    return cJSON_CreateNull();

  FileSource source = lspDocumentsFileSource(&server->documents);
  char *root = projectFindRoot(&source, open->path);
  LspHover hover = {0};
  bool found = lspHover(&source, root != NULL ? root : server->root, open->path,
                        open->text, position, &hover);

  free(root);

  if (!found)
    return cJSON_CreateNull();

  cJSON *result = checkAllocation(cJSON_CreateObject());
  cJSON *contents =
      checkAllocation(cJSON_AddObjectToObject(result, "contents"));

  checkAllocation(cJSON_AddStringToObject(contents, "kind", "markdown"));
  checkAllocation(cJSON_AddStringToObject(contents, "value", hover.markdown));
  cJSON_AddItemToObject(result, "range", rangeJson(hover.range));
  lspHoverFree(&hover);
  return result;
}

/* The number to send for a kind: a class for a struct or a type parameter, and
 * an enum for a variant, when the client does not know those */
static int completionKindNumber(const Server *server, LspCompletionKind kind) {
  if ((kind == LSP_COMPLETION_STRUCT && !server->knowsStructKind) ||
      (kind == LSP_COMPLETION_TYPE_PARAMETER &&
       !server->knowsTypeParameterKind))
    return 7;

  if (kind == LSP_COMPLETION_ENUM_MEMBER && !server->knowsEnumMemberKind)
    return LSP_COMPLETION_ENUM;

  return kind;
}

/* True when a request was sent because `:` was typed, and it is not the second
 * one of `::`. Nothing is suggested after the `:` of a type annotation. */
static bool isAfterLoneColon(const cJSON *params, const LspDocument *open,
                             LspTextPosition position) {
  const cJSON *context = cJSON_GetObjectItemCaseSensitive(params, "context");
  const char *trigger = stringField(context, "triggerCharacter");
  int offset = lspByteOffsetFromPosition(open->text, position);

  return trigger != NULL && strcmp(trigger, ":") == 0 &&
         !(offset >= 2 && memcmp(open->text + offset - 2, "::", 2) == 0);
}

static cJSON *completionItemJson(const Server *server,
                                 const LspCompletions *completions,
                                 const LspCompletion *item) {
  cJSON *json = checkAllocation(cJSON_CreateObject());

  checkAllocation(cJSON_AddStringToObject(json, "label", item->label));
  checkAllocation(cJSON_AddNumberToObject(
      json, "kind", completionKindNumber(server, item->kind)));

  if (item->detail != NULL)
    checkAllocation(cJSON_AddStringToObject(json, "detail", item->detail));

  /* Comes back in completionItem/resolve */
  if (item->isDescribed)
    checkAllocation(cJSON_AddStringToObject(json, "data", item->label));

  cJSON *edit = checkAllocation(cJSON_AddObjectToObject(json, "textEdit"));

  if (item->isFunction && !completions->isCalled && server->addsParentheses &&
      server->takesSnippets) {
    /* `$0` is where the cursor goes */
    StrBuf call;

    sb_init(&call);
    sb_appendf(&call, "%s%s", item->label,
               item->takesArguments ? "($0)" : "()$0");
    checkAllocation(cJSON_AddStringToObject(edit, "newText", call.data));
    checkAllocation(
        cJSON_AddNumberToObject(json, "insertTextFormat", SNIPPET_FORMAT));
    sb_free(&call);
  } else {
    checkAllocation(cJSON_AddStringToObject(edit, "newText", item->label));
  }

  if (server->takesInsertReplace) {
    cJSON_AddItemToObject(edit, "insert", rangeJson(completions->typed));
    cJSON_AddItemToObject(edit, "replace", rangeJson(completions->word));
  } else {
    cJSON_AddItemToObject(edit, "range", rangeJson(completions->typed));
  }

  return json;
}

/* The answer to textDocument/completion: every name that can be written at the
 * position, or null when the document is not open. The editor filters the list
 * while the user types. */
static cJSON *completionResult(Server *server, const cJSON *params) {
  const LspDocument *open;
  LspTextPosition position;

  if (!requestedPosition(server, params, &open, &position))
    return cJSON_CreateNull();

  LspCompletions completions = {0};

  if (!isAfterLoneColon(params, open, position)) {
    FileSource source = lspDocumentsFileSource(&server->documents);
    char *root = projectFindRoot(&source, open->path);

    completions = lspComplete(&source, root != NULL ? root : server->root,
                              open->path, open->text, position);
    free(root);
  }

  cJSON *result = checkAllocation(cJSON_CreateObject());

  checkAllocation(cJSON_AddBoolToObject(result, "isIncomplete", false));

  cJSON *items = checkAllocation(cJSON_AddArrayToObject(result, "items"));

  for (int i = 0; i < completions.count; i++)
    cJSON_AddItemToArray(
        items, completionItemJson(server, &completions, &completions.items[i]));

  lspCompletionsFree(&completions);
  return result;
}

/* The answer to completionItem/resolve: the suggestion with its description.
 * The editor asks when it shows one, so the list does not hold them all. */
static cJSON *resolvedCompletion(const cJSON *params) {
  const char *name = stringField(params, "data");
  const char *text = name != NULL ? hoverDocFor(name, (int)strlen(name)) : NULL;
  cJSON *item = params != NULL
                    ? checkAllocation(cJSON_Duplicate(params, /*recurse=*/true))
                    : cJSON_CreateNull();

  if (text == NULL)
    return item;

  cJSON_DeleteItemFromObjectCaseSensitive(item, "documentation");

  cJSON *documentation =
      checkAllocation(cJSON_AddObjectToObject(item, "documentation"));

  checkAllocation(cJSON_AddStringToObject(documentation, "kind", "markdown"));
  checkAllocation(cJSON_AddStringToObject(documentation, "value", text));
  return item;
}

static cJSON *signatureParamJson(const Server *server,
                                 const LspSignature *signature, int index) {
  const LspSignatureParam *param = &signature->params[index];
  cJSON *json = checkAllocation(cJSON_CreateObject());

  if (server->takesLabelOffsets) {
    int offsets[] = {param->start, param->end};

    cJSON_AddItemToObject(json, "label",
                          checkAllocation(cJSON_CreateIntArray(offsets, 2)));
    return json;
  }

  StrBuf text;

  sb_init(&text);
  sb_append_bytes(&text, signature->label + param->start,
                  (size_t)(param->end - param->start));
  sb_append_bytes(&text, "", 1);
  checkAllocation(cJSON_AddStringToObject(json, "label", text.data));
  sb_free(&text);
  return json;
}

/* The answer to textDocument/signatureHelp: the signature of the call around
 * the position, or null */
static cJSON *signatureResult(Server *server, const cJSON *params) {
  const LspDocument *open;
  LspTextPosition position;

  if (!requestedPosition(server, params, &open, &position))
    return cJSON_CreateNull();

  const cJSON *context = cJSON_GetObjectItemCaseSensitive(params, "context");
  bool wasTyped =
      stringField(context, "triggerCharacter") != NULL &&
      !cJSON_IsTrue(cJSON_GetObjectItemCaseSensitive(context, "isRetrigger"));
  FileSource source = lspDocumentsFileSource(&server->documents);
  char *root = projectFindRoot(&source, open->path);
  LspSignatureQuery query = {.fileSource = &source,
                             .root = root != NULL ? root : server->root,
                             .path = open->path,
                             .text = open->text,
                             .position = position,
                             .insideStrings = !wasTyped};
  LspSignature signature;
  bool found = lspSignature(&query, &signature);

  free(root);

  if (!found)
    return cJSON_CreateNull();

  cJSON *result = checkAllocation(cJSON_CreateObject());
  cJSON *signatures =
      checkAllocation(cJSON_AddArrayToObject(result, "signatures"));
  cJSON *json = checkAllocation(cJSON_CreateObject());

  cJSON_AddItemToArray(signatures, json);
  checkAllocation(cJSON_AddStringToObject(json, "label", signature.label));

  cJSON *list = checkAllocation(cJSON_AddArrayToObject(json, "parameters"));

  for (int i = 0; i < signature.paramCount; i++)
    cJSON_AddItemToArray(list, signatureParamJson(server, &signature, i));

  checkAllocation(cJSON_AddNumberToObject(result, "activeSignature", 0));
  checkAllocation(
      cJSON_AddNumberToObject(result, "activeParameter", signature.active));
  lspSignatureFree(&signature);
  return result;
}

/* The URI of the file a declaration is in, which the caller frees, or NULL if
 * there is none. The document asked about keeps the URI the editor used for
 * it. The standard library is written to the cache folder, and `cacheFile` is
 * that file, made once for the answer. */
static char *definitionUri(const LspDocument *open,
                           const LspDefinition *definition, char **cacheFile) {
  const char *path = definition->path;

  if (path == NULL) {
    if (*cacheFile == NULL)
      *cacheFile = lspStdlibCacheFile();

    path = *cacheFile;
  }

  if (path == NULL)
    return NULL;

  if (strcmp(path, open->path) == 0) {
    char *copy = checkAllocation(malloc(strlen(open->uri) + 1));

    return strcpy(copy, open->uri);
  }

  return lspFileUriFromPath(path);
}

/* The answer to textDocument/definition: where the name at the position is
 * declared, or null. It is one location, or a list of them when the name refers
 * to more than one declaration. A declaration can be in the document asked
 * about, in a library of the project, or in the standard library. */
static cJSON *definitionResult(Server *server, const cJSON *params) {
  const LspDocument *open;
  LspTextPosition position;

  if (!requestedPosition(server, params, &open, &position))
    return cJSON_CreateNull();

  FileSource source = lspDocumentsFileSource(&server->documents);
  char *root = projectFindRoot(&source, open->path);
  LspDefinitions definitions = {0};
  bool found = lspDefinition(&source, root != NULL ? root : server->root,
                             open->path, open->text, position, &definitions);

  free(root);

  if (!found)
    return cJSON_CreateNull();

  cJSON *locations = checkAllocation(cJSON_CreateArray());
  char *cacheFile = NULL;

  for (int i = 0; i < definitions.count; i++) {
    char *uri = definitionUri(open, &definitions.items[i], &cacheFile);

    if (uri == NULL)
      continue;

    cJSON *location = checkAllocation(cJSON_CreateObject());

    checkAllocation(cJSON_AddStringToObject(location, "uri", uri));
    cJSON_AddItemToObject(location, "range",
                          rangeJson(definitions.items[i].range));
    cJSON_AddItemToArray(locations, location);
    free(uri);
  }

  free(cacheFile);
  lspDefinitionsFree(&definitions);

  int count = cJSON_GetArraySize(locations);

  if (count == 0) {
    cJSON_Delete(locations);
    return cJSON_CreateNull();
  }

  if (count > 1)
    return locations;

  cJSON *only = cJSON_DetachItemFromArray(locations, 0);

  cJSON_Delete(locations);
  return only;
}

/* The URI of a file that references were found in, which the caller frees. A
 * file open in the editor keeps the URI the editor used for it. */
/* The open document at `path`, or NULL. `open` is the one a request is about,
 * which is preferred when two URIs name its path */
static const LspDocument *
openDocumentAt(Server *server, const LspDocument *open, const char *path) {
  char *asked = filePathTidied(open->path);
  const LspDocument *document =
      strcmp(path, asked) == 0 ? open
                               : lspDocumentsFindPath(&server->documents, path);

  free(asked);
  return document;
}

static char *referenceUri(Server *server, const LspDocument *open,
                          const char *path) {
  const LspDocument *document = openDocumentAt(server, open, path);

  if (document == NULL)
    return lspFileUriFromPath(path);

  char *copy = checkAllocation(malloc(strlen(document->uri) + 1));

  return strcpy(copy, document->uri);
}

/* The answer to textDocument/references: every place that refers to what is
 * named at the position, or null when nothing is named there */
static cJSON *referencesResult(Server *server, const cJSON *params) {
  const LspDocument *open;
  LspTextPosition position;

  if (!requestedPosition(server, params, &open, &position))
    return cJSON_CreateNull();

  const cJSON *context = cJSON_GetObjectItemCaseSensitive(params, "context");
  bool includeDeclaration = cJSON_IsTrue(
      cJSON_GetObjectItemCaseSensitive(context, "includeDeclaration"));
  FileSource source = lspDocumentsFileSource(&server->documents);
  char *root = projectFindRoot(&source, open->path);
  LspReferenceQuery query = {.fileSource = &source,
                             .root = root != NULL ? root : server->root,
                             .path = open->path,
                             .text = open->text,
                             .position = position,
                             .includeDeclaration = includeDeclaration};
  LspReferences references = {0};
  bool found = lspReferences(&query, &references);

  free(root);

  if (!found)
    return cJSON_CreateNull();

  cJSON *locations = checkAllocation(cJSON_CreateArray());

  for (int i = 0; i < references.count; i++) {
    char *uri = referenceUri(server, open, references.items[i].path);

    if (uri == NULL)
      continue;

    cJSON *location = checkAllocation(cJSON_CreateObject());

    checkAllocation(cJSON_AddStringToObject(location, "uri", uri));
    cJSON_AddItemToObject(location, "range",
                          rangeJson(references.items[i].range));
    cJSON_AddItemToArray(locations, location);
    free(uri);
  }

  lspReferencesFree(&references);
  return locations;
}

/* Answers textDocument/prepareRename or textDocument/rename with why it can't
 * be done, and frees `refusal` */
static void sendRefusal(Server *server, const cJSON *id, char *refusal) {
  sendError(server, id, REQUEST_FAILED, refusal);
  free(refusal);
}

/* The answer to textDocument/prepareRename: where the name that a rename would
 * change is written, or null when there is none */
static void prepareRename(Server *server, const cJSON *id,
                          const cJSON *params) {
  const LspDocument *open;
  LspTextPosition position;

  if (!requestedPosition(server, params, &open, &position)) {
    sendResult(server, id, cJSON_CreateNull());
    return;
  }

  FileSource source = lspDocumentsFileSource(&server->documents);
  char *root = projectFindRoot(&source, open->path);
  LspRenameQuery query = {&source, root != NULL ? root : server->root,
                          open->path, open->text, position};
  LspTextRange range = {0};
  char *refusal = NULL;
  bool can = lspPrepareRename(&query, &range, &refusal);

  free(root);

  if (refusal != NULL)
    sendRefusal(server, id, refusal);
  else
    sendResult(server, id, can ? rangeJson(range) : cJSON_CreateNull());
}

/* Where the changes to the file at `uri` go in a WorkspaceEdit's
 * `documentChanges`. A file that is not open has a null version */
static cJSON *addDocumentEdit(cJSON *documentChanges, const char *uri,
                              const LspDocument *document) {
  cJSON *edit = checkAllocation(cJSON_CreateObject());
  cJSON_AddItemToArray(documentChanges, edit);

  cJSON *textDocument =
      checkAllocation(cJSON_AddObjectToObject(edit, "textDocument"));
  checkAllocation(cJSON_AddStringToObject(textDocument, "uri", uri));

  if (document != NULL)
    checkAllocation(
        cJSON_AddNumberToObject(textDocument, "version", document->version));
  else
    checkAllocation(cJSON_AddNullToObject(textDocument, "version"));

  return checkAllocation(cJSON_AddArrayToObject(edit, "edits"));
}

/* The changes as a WorkspaceEdit */
static cJSON *workspaceEditJson(Server *server, const LspDocument *open,
                                const LspFileEdits *edits) {
  cJSON *result = checkAllocation(cJSON_CreateObject());
  bool versioned = server->takesDocumentChanges;
  cJSON *files = checkAllocation(
      versioned ? cJSON_AddArrayToObject(result, "documentChanges")
                : cJSON_AddObjectToObject(result, "changes"));
  cJSON *list = NULL;

  for (int i = 0; i < edits->count; i++) {
    const LspFileEdit *edit = &edits->items[i];

    if (i == 0 || strcmp(edit->path, edits->items[i - 1].path) != 0) {
      char *uri = referenceUri(server, open, edit->path);

      if (uri == NULL)
        list = NULL;
      else if (versioned)
        list = addDocumentEdit(files, uri,
                               openDocumentAt(server, open, edit->path));
      else
        list = checkAllocation(cJSON_AddArrayToObject(files, uri));

      free(uri);
    }

    if (list == NULL)
      continue;

    cJSON *change = checkAllocation(cJSON_CreateObject());

    cJSON_AddItemToObject(change, "range", rangeJson(edit->range));
    checkAllocation(cJSON_AddStringToObject(change, "newText", edit->newText));
    cJSON_AddItemToArray(list, change);
  }

  return result;
}

/* The answer to textDocument/rename: the changes to every file, or null when
 * nothing is named at the position */
static void renameRequest(Server *server, const cJSON *id,
                          const cJSON *params) {
  const LspDocument *open;
  LspTextPosition position;
  const char *newName = stringField(params, "newName");

  if (newName == NULL) {
    sendError(server, id, INVALID_PARAMS, "newName is missing");
    return;
  }

  if (!requestedPosition(server, params, &open, &position)) {
    sendResult(server, id, cJSON_CreateNull());
    return;
  }

  FileSource source = lspDocumentsFileSource(&server->documents);
  char *root = projectFindRoot(&source, open->path);
  LspRenameQuery query = {&source, root != NULL ? root : server->root,
                          open->path, open->text, position};
  LspFileEdits edits = {0};
  char *refusal = NULL;
  bool renamed = lspRename(&query, newName, &edits, &refusal);

  free(root);

  if (refusal != NULL) {
    sendRefusal(server, id, refusal);
    return;
  }

  sendResult(server, id,
             renamed ? workspaceEditJson(server, open, &edits)
                     : cJSON_CreateNull());
  lspFileEditsFree(&edits);
}

/* The kinds of action a request asks for, as LspActionKind bits. An asked kind
 * includes the ones under it, as `refactor` does `refactor.extract`, and an
 * empty one includes all. */
static int requestedActionKinds(const cJSON *params) {
  const cJSON *context = cJSON_GetObjectItemCaseSensitive(params, "context");
  const cJSON *only = cJSON_GetObjectItemCaseSensitive(context, "only");
  int kinds = 0;

  for (size_t i = 0; i < ACTION_KIND_COUNT; i++) {
    const char *name = ACTION_KINDS[i].name;
    const cJSON *asked = NULL;

    if (!cJSON_IsArray(only))
      kinds |= ACTION_KINDS[i].kind;

    cJSON_ArrayForEach(asked, only) {
      size_t length =
          cJSON_IsString(asked) ? strlen(asked->valuestring) : SIZE_MAX;

      if (length == 0 || (length <= strlen(name) &&
                          strncmp(name, asked->valuestring, length) == 0 &&
                          (name[length] == '.' || name[length] == '\0')))
        kinds |= ACTION_KINDS[i].kind;
    }
  }

  return kinds;
}

static const char *actionKindName(LspActionKind kind) {
  for (size_t i = 0; i < ACTION_KIND_COUNT; i++) {
    if (ACTION_KINDS[i].kind == kind)
      return ACTION_KINDS[i].name;
  }

  return "";
}

/* The command that asks the client to rename what is at `position` of the
 * document at `uri`. The client runs it after the edit of its action. */
static cJSON *renameCommandJson(const char *uri, LspTextPosition position) {
  cJSON *command = checkAllocation(cJSON_CreateObject());

  checkAllocation(cJSON_AddStringToObject(command, "title", "Rename"));
  checkAllocation(
      cJSON_AddStringToObject(command, "command", "kirby.renameAt"));

  cJSON *arguments =
      checkAllocation(cJSON_AddArrayToObject(command, "arguments"));

  addString(arguments, uri);
  cJSON_AddItemToArray(arguments, positionJson(position));
  return command;
}

/* The answer to textDocument/codeAction: the changes that can be made to the
 * selected code, each with its edit. Null when the document is not open or the
 * client does not take them. */
static cJSON *codeActionsResult(Server *server, const cJSON *params) {
  const cJSON *identifier =
      cJSON_GetObjectItemCaseSensitive(params, "textDocument");
  const cJSON *selected = cJSON_GetObjectItemCaseSensitive(params, "range");
  const char *uri = stringField(identifier, "uri");
  const LspDocument *open =
      uri == NULL ? NULL : lspDocumentsFindUri(&server->documents, uri);
  LspTextRange range;

  if (!server->takesCodeActions || open == NULL ||
      !positionFrom(cJSON_GetObjectItemCaseSensitive(selected, "start"),
                    &range.start) ||
      !positionFrom(cJSON_GetObjectItemCaseSensitive(selected, "end"),
                    &range.end))
    return cJSON_CreateNull();

  FileSource source = lspDocumentsFileSource(&server->documents);
  char *root = projectFindRoot(&source, open->path);
  LspActionQuery query = {.fileSource = &source,
                          .root = root != NULL ? root : server->root,
                          .path = open->path,
                          .text = open->text,
                          .range = range,
                          .kinds = requestedActionKinds(params)};
  LspActions actions = lspCodeActions(&query);
  cJSON *list = checkAllocation(cJSON_CreateArray());

  free(root);

  for (int i = 0; i < actions.count; i++) {
    const LspAction *action = &actions.items[i];
    cJSON *json = checkAllocation(cJSON_CreateObject());

    checkAllocation(cJSON_AddStringToObject(json, "title", action->title));
    checkAllocation(
        cJSON_AddStringToObject(json, "kind", actionKindName(action->kind)));
    cJSON_AddItemToObject(json, "edit",
                          workspaceEditJson(server, open, &action->edits));

    if (server->renamesAfterExtract && action->kind == LSP_ACTION_EXTRACT)
      cJSON_AddItemToObject(json, "command",
                            renameCommandJson(open->uri, action->name));

    cJSON_AddItemToArray(list, json);
  }

  lspActionsFree(&actions);
  return list;
}

/* An entry as a DocumentSymbol, without the entries listed under it */
static cJSON *nestedSymbolJson(const LspOutlineEntry *entry) {
  cJSON *json = checkAllocation(cJSON_CreateObject());

  checkAllocation(cJSON_AddStringToObject(json, "name", entry->name));
  checkAllocation(cJSON_AddNumberToObject(json, "kind", entry->kind));
  cJSON_AddItemToObject(json, "range", rangeJson(entry->range));
  cJSON_AddItemToObject(json, "selectionRange", rangeJson(entry->nameRange));
  return json;
}

/* An entry as a SymbolInformation, which names the entry it is under */
static cJSON *flatSymbolJson(const LspOutline *outline, int index,
                             const char *uri) {
  const LspOutlineEntry *entry = &outline->items[index];
  cJSON *json = checkAllocation(cJSON_CreateObject());

  checkAllocation(cJSON_AddStringToObject(json, "name", entry->name));
  checkAllocation(cJSON_AddNumberToObject(json, "kind", entry->kind));

  cJSON *location = checkAllocation(cJSON_AddObjectToObject(json, "location"));

  checkAllocation(cJSON_AddStringToObject(location, "uri", uri));
  cJSON_AddItemToObject(location, "range", rangeJson(entry->range));

  if (entry->parent >= 0)
    checkAllocation(cJSON_AddStringToObject(
        json, "containerName", outline->items[entry->parent].name));

  return json;
}

static cJSON *nestedSymbolsJson(const LspOutline *outline) {
  cJSON *symbols = checkAllocation(cJSON_CreateArray());
  cJSON **added =
      checkAllocation(calloc((size_t)outline->count + 1, sizeof(cJSON *)));

  for (int i = 0; i < outline->count; i++) {
    int parent = outline->items[i].parent;
    cJSON *siblings = symbols;

    added[i] = nestedSymbolJson(&outline->items[i]);

    if (parent >= 0) {
      siblings = cJSON_GetObjectItemCaseSensitive(added[parent], "children");

      if (siblings == NULL)
        siblings =
            checkAllocation(cJSON_AddArrayToObject(added[parent], "children"));
    }

    cJSON_AddItemToArray(siblings, added[i]);
  }

  free(added);
  return symbols;
}

/* The answer to textDocument/documentSymbol: what the document declares, or
 * null when it is not open. A client that can't show one entry under another
 * gets them all in one list. */
static cJSON *outlineResult(Server *server, const cJSON *params) {
  const cJSON *identifier =
      cJSON_GetObjectItemCaseSensitive(params, "textDocument");
  const char *uri = stringField(identifier, "uri");
  const LspDocument *open =
      uri == NULL ? NULL : lspDocumentsFindUri(&server->documents, uri);

  if (open == NULL)
    return cJSON_CreateNull();

  FileSource source = lspDocumentsFileSource(&server->documents);
  char *root = projectFindRoot(&source, open->path);
  LspOutline outline =
      lspOutline(&source, root != NULL ? root : server->root, open->text);
  cJSON *result;

  free(root);

  if (server->showsNestedSymbols) {
    result = nestedSymbolsJson(&outline);
  } else {
    result = checkAllocation(cJSON_CreateArray());

    for (int i = 0; i < outline.count; i++)
      cJSON_AddItemToArray(result, flatSymbolJson(&outline, i, open->uri));
  }

  lspOutlineFree(&outline);
  return result;
}

static void handleRequest(Server *server, const cJSON *id, const char *method,
                          const cJSON *params) {
  if (server->shuttingDown) {
    sendError(server, id, INVALID_REQUEST, "The server is shutting down");
  } else if (strcmp(method, "initialize") == 0) {
    if (server->initialized) {
      sendError(server, id, INVALID_REQUEST,
                "The server is already initialized");
    } else {
      server->initialized = true;
      server->root = workspaceRoot(params);
      server->showsNestedSymbols = showsNestedSymbols(params);
      server->preparesRename = preparesRename(params);
      server->takesDocumentChanges = takesDocumentChanges(params);
      server->takesCodeActions = takesCodeActions(params);
      server->renamesAfterExtract = renamesAfterExtract(params);
      server->takesInsertReplace =
          supportsInCompletionItem(params, "insertReplaceSupport");
      server->takesSnippets =
          supportsInCompletionItem(params, "snippetSupport");
      server->addsParentheses = addsParentheses(params);
      server->takesLabelOffsets = takesLabelOffsets(params);
      server->knowsStructKind =
          knowsCompletionKind(params, LSP_COMPLETION_STRUCT);
      server->knowsEnumMemberKind =
          knowsCompletionKind(params, LSP_COMPLETION_ENUM_MEMBER);
      server->knowsTypeParameterKind =
          knowsCompletionKind(params, LSP_COMPLETION_TYPE_PARAMETER);
      sendResult(server, id, initializeResult(server));
    }
  } else if (!server->initialized) {
    sendError(server, id, SERVER_NOT_INITIALIZED,
              "The server has not been initialized");
  } else if (strcmp(method, "shutdown") == 0) {
    server->shuttingDown = true;
    sendResult(server, id, cJSON_CreateNull());
  } else if (strcmp(method, "textDocument/completion") == 0) {
    sendResult(server, id, completionResult(server, params));
  } else if (strcmp(method, "completionItem/resolve") == 0) {
    sendResult(server, id, resolvedCompletion(params));
  } else if (strcmp(method, "textDocument/signatureHelp") == 0) {
    sendResult(server, id, signatureResult(server, params));
  } else if (strcmp(method, "textDocument/hover") == 0) {
    sendResult(server, id, hoverResult(server, params));
  } else if (strcmp(method, "textDocument/definition") == 0) {
    sendResult(server, id, definitionResult(server, params));
  } else if (strcmp(method, "textDocument/references") == 0) {
    sendResult(server, id, referencesResult(server, params));
  } else if (strcmp(method, "textDocument/prepareRename") == 0) {
    prepareRename(server, id, params);
  } else if (strcmp(method, "textDocument/rename") == 0) {
    renameRequest(server, id, params);
  } else if (strcmp(method, "textDocument/codeAction") == 0) {
    sendResult(server, id, codeActionsResult(server, params));
  } else if (strcmp(method, "textDocument/documentSymbol") == 0) {
    sendResult(server, id, outlineResult(server, params));
  } else {
    sendError(server, id, METHOD_NOT_FOUND, "Method not found");
  }
}

static const char *stringField(const cJSON *object, const char *name) {
  const cJSON *field = cJSON_GetObjectItemCaseSensitive(object, name);
  return cJSON_IsString(field) ? field->valuestring : NULL;
}

/* The text of the last change, which is the whole text because the server asks
 * for full sync. NULL if the change is missing, malformed or is a range. */
static const char *changedText(const cJSON *params) {
  const cJSON *changes =
      cJSON_GetObjectItemCaseSensitive(params, "contentChanges");
  int count = cJSON_IsArray(changes) ? cJSON_GetArraySize(changes) : 0;

  if (count == 0)
    return NULL;

  const cJSON *change = cJSON_GetArrayItem(changes, count - 1);

  if (cJSON_GetObjectItemCaseSensitive(change, "range") != NULL)
    return NULL;

  return stringField(change, "text");
}

/* Notifications are never answered, so a malformed one is ignored */
static void handleNotification(Server *server, const char *method,
                               const cJSON *params) {
  if (!server->initialized || server->shuttingDown)
    return;

  const cJSON *document =
      cJSON_GetObjectItemCaseSensitive(params, "textDocument");
  const char *uri = stringField(document, "uri");

  if (uri == NULL)
    return;

  const cJSON *version = cJSON_GetObjectItemCaseSensitive(document, "version");
  int versionNumber = cJSON_IsNumber(version) ? (int)version->valuedouble : 0;

  if (strcmp(method, "textDocument/didOpen") == 0) {
    const char *text = stringField(document, "text");

    if (text != NULL) {
      lspDocumentsOpen(&server->documents, uri, versionNumber, text);
      checkOpenDocuments(server, uri);
    }
  } else if (strcmp(method, "textDocument/didChange") == 0) {
    const char *text = changedText(params);

    if (text != NULL &&
        lspDocumentsChange(&server->documents, uri, versionNumber, text))
      checkOpenDocuments(server, uri);
  } else if (strcmp(method, "textDocument/didClose") == 0) {
    if (lspDocumentsClose(&server->documents, uri)) {
      LspCollectedErrors none = {0};
      publishDiagnostics(server, uri, NULL, &none);
      checkOpenDocuments(server, uri);
    }
  }
}

/* Returns false when the client asks the server to exit */
static bool handleMessage(Server *server, const cJSON *message) {
  if (!cJSON_IsObject(message)) {
    sendError(server, NULL, INVALID_REQUEST, "Invalid request");
    return true;
  }

  const cJSON *version = cJSON_GetObjectItemCaseSensitive(message, "jsonrpc");
  const cJSON *id = cJSON_GetObjectItemCaseSensitive(message, "id");
  const cJSON *method = cJSON_GetObjectItemCaseSensitive(message, "method");

  bool validId = id == NULL || cJSON_IsNumber(id) || cJSON_IsString(id);
  bool isResponse =
      method == NULL &&
      (cJSON_GetObjectItemCaseSensitive(message, "result") != NULL ||
       cJSON_GetObjectItemCaseSensitive(message, "error") != NULL);

  /* The server sends no requests, so it expects no responses */
  if (isResponse)
    return true;

  if (!validId || !cJSON_IsString(method) || !cJSON_IsString(version) ||
      strcmp(version->valuestring, "2.0") != 0) {
    sendError(server, validId ? id : NULL, INVALID_REQUEST, "Invalid request");
    return true;
  }

  /* A message without an id is a notification, which is never answered */
  const cJSON *params = cJSON_GetObjectItemCaseSensitive(message, "params");

  if (id == NULL) {
    handleNotification(server, method->valuestring, params);
    return strcmp(method->valuestring, "exit") != 0;
  }

  handleRequest(server, id, method->valuestring, params);
  return true;
}

/* Returns false when the client asks the server to exit */
static bool handleBody(Server *server, const char *body, size_t length) {
  const char *end = NULL;
  cJSON *message = cJSON_ParseWithLengthOpts(body, length + 1, &end, true);

  /* A zero byte inside the body would end the parse early */
  if (message == NULL || end != body + length) {
    cJSON_Delete(message);
    sendError(server, NULL, PARSE_ERROR, "Parse error");
    return true;
  }

  bool keepGoing = handleMessage(server, message);
  cJSON_Delete(message);
  return keepGoing;
}

/* The protocol gets its own handle to stdout, and anything else printed to
 * stdout goes to stderr so it cannot break a message. */
static FILE *takeStdout(void) {
  int descriptor = dup(STDOUT_FILENO);

  if (descriptor == -1 || dup2(STDERR_FILENO, STDOUT_FILENO) == -1)
    return NULL;

  return fdopen(descriptor, "w");
}

int lspServeOn(FILE *in, FILE *out, const FileSource *fileSource) {
  Server server = {.out = out};
  lspDocumentsInit(&server.documents, fileSource);

  bool keepGoing = true;
  ReadStatus status = READ_MESSAGE;

  while (keepGoing && status == READ_MESSAGE) {
    char *body = NULL;
    size_t length = 0;
    status = readMessage(in, &body, &length);

    if (status == READ_MESSAGE) {
      keepGoing = handleBody(&server, body, length);
      free(body);
    }
  }

  lspDocumentsFree(&server.documents);
  free(server.root);
  return status != READ_FAILED && server.shuttingDown ? 0 : 1;
}

int lspServe(void) {
  FILE *out = takeStdout();

  if (out == NULL) {
    perror("krb lsp: could not set up output");
    return EXIT_CODE_OS_ERR;
  }

  int exitCode = lspServeOn(stdin, out, &diskFileSource);

  fclose(out);
  return exitCode;
}
