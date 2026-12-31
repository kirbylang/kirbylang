#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_check_info.h"
#include "lsp_code_action.h"
#include "lsp_extract_function.h"
#include "lsp_extract_variable.h"
#include "lsp_fill_in.h"
#include "lsp_overlay.h"
#include "lsp_selection.h"

#define MAX_PLANS 5

// A change that is not checked yet
typedef struct {
  const char *title;
  LspActionKind kind;
  LspByteEdits edits;
  // When it has any, the errors are compared with those after these changes,
  // and not with those of the file as it is
  LspByteEdits standIn;
  // Only used when the plan before it is not accepted
  bool isSecondChoice;
  // The offset of the new name in the changed text, or -1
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
  const char *text = request->query->text;
  const LspSelection *selection = request->selection;
  const Module *module = moduleHolding(fileSetGet(files, fileId)->prefix,
                                       fileId, selection->range.start);
  Plan variable = {.title = "Extract variable", .kind = LSP_ACTION_EXTRACT};
  Plan function = {.title = selection->statements.areInMethod
                                ? "Extract method"
                                : "Extract function",
                   .kind = LSP_ACTION_EXTRACT};
  Plan arms = {.title = "Fill in missing arms",
               .kind = LSP_ACTION_QUICK_FIX,
               .nameAt = -1};
  bool extracts = (request->query->kinds & LSP_ACTION_EXTRACT) != 0;
  bool fixes = (request->query->kinds & LSP_ACTION_QUICK_FIX) != 0;

  if (extracts && selection->isExpression &&
      lspExtractVariable(text, selection, info, fileId, module, &variable.edits,
                         &variable.nameAt))
    request->plans[request->planCount++] = variable;

  if (extracts && selection->isStatements &&
      lspExtractFunction(text, selection, info, fileId, module, &function.edits,
                         &function.nameAt))
    request->plans[request->planCount++] = function;

  if (fixes && lspFillInArms(text, selection, info, fileId, module, &arms.edits,
                             &arms.standIn))
    request->plans[request->planCount++] = arms;

  if (!fixes || !selection->isInLiteral)
    return;

  // A variable can have no value yet, or not the type that a type parameter
  // gets. The second plan does without.
  bool hasVariable = true;

  for (int i = 0; i < 2 && hasVariable; i++) {
    Plan fields = {.title = "Fill in missing fields",
                   .kind = LSP_ACTION_QUICK_FIX,
                   .isSecondChoice = i > 0,
                   .nameAt = -1};

    hasVariable = false;

    if (lspFillInFields(text, selection, info, fileId, module,
                        /*usesVariables=*/i == 0, &fields.edits, &hasVariable))
      request->plans[request->planCount++] = fields;
  }
}

// The messages of the errors that the file has with the text `text`
static Messages messagesOf(const LspActionQuery *query, const char *text) {
  LspOverlay overlay = {query->fileSource, query->path, text};
  FileSource edited = lspOverlaySource(&overlay);
  Messages messages = {0};
  ProjectError problem = {0};

  lspCheckWithInfoAndErrors(&edited, query->root, query->path, NULL, NULL,
                            addMessage, &messages, &problem);

  return messages;
}

// Whether the changes of `made`, which give the text `text`, add no error.
// `before` has the messages of the file as it is.
static bool isAccepted(const LspActionQuery *query, const Plan *made,
                       const char *text, Messages *before) {
  Messages after = messagesOf(query, text);
  bool accepted;

  if (made->standIn.count > 0) {
    char *standIn = lspEditedText(query->text, &made->standIn);
    Messages expected = messagesOf(query, standIn);

    accepted = !hasNewMessage(&expected, &after);
    freeMessages(&expected);
    free(standIn);
  } else {
    accepted = !hasNewMessage(before, &after);
  }

  freeMessages(&after);
  return accepted;
}

LspActions lspCodeActions(const LspActionQuery *query) {
  LspActions actions = {0};
  LspSelection selection = lspSelectionIn(query->text, query->range);

  bool canExtract = (query->kinds & LSP_ACTION_EXTRACT) != 0 &&
                    (selection.isExpression || selection.isStatements);
  bool canFix = (query->kinds & LSP_ACTION_QUICK_FIX) != 0 &&
                (selection.matches.count > 0 || selection.isInLiteral);

  if (!canExtract && !canFix) {
    lspSelectionFree(&selection);
    return actions;
  }

  Request request = {.query = query, .selection = &selection};
  Messages before = {0};
  ProjectError problem = {0};

  lspCheckWithInfoAndErrors(query->fileSource, query->root, query->path, plan,
                            &request, addMessage, &before, &problem);

  actions.items = checkAllocated(malloc(sizeof(LspAction) * MAX_PLANS));

  bool wasAccepted = false;

  for (int i = 0; i < request.planCount; i++) {
    Plan *made = &request.plans[i];

    char *text = lspEditedText(query->text, &made->edits);

    wasAccepted = (!made->isSecondChoice || !wasAccepted) &&
                  isAccepted(query, made, text, &before);

    if (wasAccepted) {
      LspAction *action = &actions.items[actions.count++];

      *action = (LspAction){.title = made->title,
                            .kind = made->kind,
                            .edits = lspFileEditsFromBytes(
                                query->path, query->text, &made->edits),
                            .hasName = made->nameAt >= 0};

      if (action->hasName)
        action->name = lspTextPositionFromOffset(text, made->nameAt);
    }

    free(text);
    lspByteEditsFree(&made->edits);
    lspByteEditsFree(&made->standIn);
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
