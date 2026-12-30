#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_check_info.h"
#include "lsp_code_action.h"
#include "lsp_extract_function.h"
#include "lsp_extract_variable.h"
#include "lsp_overlay.h"
#include "lsp_selection.h"

#define MAX_PLANS 2

// A change that is not checked yet
typedef struct {
  const char *title;
  LspActionKind kind;
  LspByteEdits edits;
  // The offset of the new name in the changed text
  int nameAt;
} Plan;

typedef struct {
  char **items;
  int count;
  int capacity;
} Messages;

typedef struct {
  const LspActionQuery *query;
  const LspSelection *selection;
  Plan plans[MAX_PLANS];
  int planCount;
} Request;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to find code actions.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

static void addMessage(const SourceError *error, void *data) {
  Messages *messages = data;

  if (messages->count == messages->capacity) {
    messages->capacity = messages->capacity == 0 ? 8 : messages->capacity * 2;
    messages->items = checkAllocated(
        realloc(messages->items, sizeof(char *) * (size_t)messages->capacity));
  }

  char *copy = checkAllocated(malloc(strlen(error->message) + 1));

  messages->items[messages->count++] = strcpy(copy, error->message);
}

static void freeMessages(Messages *messages) {
  for (int i = 0; i < messages->count; i++)
    free(messages->items[i]);

  free(messages->items);
}

static int compareMessages(const void *a, const void *b) {
  return strcmp(*(char *const *)a, *(char *const *)b);
}

// Whether `after` has a message that `before` does not, or has one more often.
// An edit moves lines, so where an error is says nothing.
static bool hasNewMessage(Messages *before, Messages *after) {
  if (after->count > before->count)
    return true;

  if (after->count > 0) {
    qsort(before->items, (size_t)before->count, sizeof(char *),
          compareMessages);
    qsort(after->items, (size_t)after->count, sizeof(char *), compareMessages);
  }

  int next = 0;

  for (int i = 0; i < after->count; i++) {
    while (next < before->count &&
           strcmp(before->items[next], after->items[i]) < 0)
      next++;

    if (next == before->count ||
        strcmp(before->items[next], after->items[i]) != 0)
      return true;

    next++;
  }

  return false;
}

// Makes the changes. The types are only valid while the check's session is
// open.
static void plan(const TypeInfo *info, int fileId, const SourceFileSet *files,
                 void *context) {
  Request *request = context;
  const char *prefix = fileSetGet(files, fileId)->prefix;
  const char *text = request->query->text;
  const LspSelection *selection = request->selection;
  Plan variable = {.title = "Extract variable", .kind = LSP_ACTION_EXTRACT};
  Plan function = {.title = selection->statements.areInMethod
                                ? "Extract method"
                                : "Extract function",
                   .kind = LSP_ACTION_EXTRACT};

  if (selection->isExpression &&
      lspExtractVariable(text, selection, info, fileId, prefix, &variable.edits,
                         &variable.nameAt))
    request->plans[request->planCount++] = variable;

  if (selection->isStatements &&
      lspExtractFunction(text, selection, info, fileId, prefix, &function.edits,
                         &function.nameAt))
    request->plans[request->planCount++] = function;
}

// Whether the file has no new errors with the text `text`
static bool isAccepted(const LspActionQuery *query, const char *text,
                       Messages *before) {
  LspOverlay overlay = {query->fileSource, query->path, text};
  FileSource edited = lspOverlaySource(&overlay);
  Messages after = {0};
  ProjectError problem = {0};

  lspCheckWithInfoAndErrors(&edited, query->root, query->path, NULL, NULL,
                            addMessage, &after, &problem);

  bool accepted = !hasNewMessage(before, &after);

  freeMessages(&after);
  return accepted;
}

LspActions lspCodeActions(const LspActionQuery *query) {
  LspActions actions = {0};
  LspSelection selection =
      lspSelectionIn(query->fileSource, query->root, query->text, query->range);

  if ((query->kinds & LSP_ACTION_EXTRACT) == 0 ||
      (!selection.isExpression && !selection.isStatements)) {
    lspSelectionFree(&selection);
    return actions;
  }

  Request request = {.query = query, .selection = &selection};
  Messages before = {0};
  ProjectError problem = {0};

  lspCheckWithInfoAndErrors(query->fileSource, query->root, query->path, plan,
                            &request, addMessage, &before, &problem);

  actions.items = checkAllocated(malloc(sizeof(LspAction) * MAX_PLANS));

  for (int i = 0; i < request.planCount; i++) {
    Plan *made = &request.plans[i];

    char *text = lspEditedText(query->text, &made->edits);

    if (isAccepted(query, text, &before))
      actions.items[actions.count++] = (LspAction){
          made->title, made->kind,
          lspFileEditsFromBytes(query->path, query->text, &made->edits),
          lspTextPositionFromOffset(text, made->nameAt)};

    free(text);
    lspByteEditsFree(&made->edits);
  }

  freeMessages(&before);
  lspSelectionFree(&selection);
  return actions;
}

void lspActionsFree(LspActions *actions) {
  for (int i = 0; i < actions->count; i++)
    lspFileEditsFree(&actions->items[i].edits);

  free(actions->items);
  *actions = (LspActions){0};
}
