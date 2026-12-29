#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_references.h"
#include "lsp_rename.h"
#include "scanner.h"
#include "stdlib_source.h"
#include "types.h"

// A use as one check found it: where it is and what it refers to
typedef struct {
  // Position in the checked files of a rename
  int check;
  char *path;
  int offset;
  // Position in the check's declarations
  int def;
  bool field;
} Use;

typedef struct {
  Use *items;
  int count;
  int capacity;
} Uses;

// What the checks of a rename find
typedef struct {
  const char *root;
  // The first error, saying where it is, or NULL
  char *error;
  Uses uses;
  int declarations;
  int checks;
  // Members used on a value of unknown type, with where each one is
  char **unknown;
  int unknownCount;
} Findings;

// Files with the changes of a rename, over the files as they are
typedef struct {
  const FileSource *under;
  char **paths;
  char **texts;
  int count;
} Changed;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to rename.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

static char *format(const char *pattern, ...) {
  va_list arguments;
  va_start(arguments, pattern);
  int size = vsnprintf(NULL, 0, pattern, arguments);
  va_end(arguments);

  char *text = checkAllocated(malloc((size_t)size + 1));

  va_start(arguments, pattern);
  vsnprintf(text, (size_t)size + 1, pattern, arguments);
  va_end(arguments);
  return text;
}

// `path` as the user knows it: from the project folder when it is inside
static const char *shortPath(const char *root, const char *path) {
  size_t length = root == NULL ? 0 : strlen(root);

  if (length > 0 && strncmp(path, root, length) == 0 && path[length] == '/')
    return path + length + 1;

  return path;
}

static void onError(const char *path, const SourceError *error, void *context) {
  Findings *findings = context;

  if (findings->error != NULL)
    return;

  const char *file = error->path != NULL ? error->path : path;

  findings->error =
      error->startLine == NO_LINE
          ? format("%s: %s", shortPath(findings->root, file), error->message)
          : format("%s:%d: %s", shortPath(findings->root, file),
                   error->startLine + 1, error->message);
}

static void onFailed(const char *path, const char *message, void *context) {
  Findings *findings = context;

  if (findings->error == NULL)
    findings->error =
        format("%s: %s", shortPath(findings->root, path), message);
}

// The full path of a file of a check, or NULL for the standard library
static char *fileOf(const Findings *findings, const char *path, int fileId,
                    int checkedId, const SourceFileSet *files) {
  const SourceFile *file = fileSetGet(files, fileId);

  if (file == NULL || strcmp(file->name, STDLIB_SOURCE_NAME) == 0)
    return NULL;

  if (fileId == checkedId)
    return filePathTidied(path);

  char *joined = projectPath(findings->root, file->name);
  char *tidied = filePathTidied(joined);

  free(joined);
  return tidied;
}

static void onRead(void *context, const char *path, const TypeInfo *info,
                   int fileId, const SourceFileSet *files) {
  Findings *findings = context;
  Uses *uses = &findings->uses;

  for (int i = 0; i < info->useCount; i++) {
    const InfoUse *use = &info->uses[i];
    char *file = fileOf(findings, path, use->span.fileId, fileId, files);

    if (file == NULL)
      continue;

    if (uses->count == uses->capacity) {
      uses->capacity = uses->capacity == 0 ? 64 : uses->capacity * 2;
      uses->items = checkAllocated(
          realloc(uses->items, sizeof(Use) * (size_t)uses->capacity));
    }

    uses->items[uses->count++] =
        (Use){findings->checks, file, use->span.startOffset, use->def,
              info->defs[use->def].kind == DEF_FIELD};
  }

  for (int i = 0; i < info->memberCount; i++) {
    const InfoMember *member = &info->members[i];
    char *file = fileOf(findings, path, member->span.fileId, fileId, files);

    if (file == NULL)
      continue;

    char *entry = format(
        "%.*s %s:%d", member->name.length, internedNameChars(member->name),
        shortPath(findings->root, file), member->span.startLine + 1);
    findings->unknown =
        fileListAdd(findings->unknown, &findings->unknownCount, entry);
    free(entry);
    free(file);
  }

  findings->declarations += info->defCount;
  findings->checks++;
}

static void freeFindings(Findings *findings) {
  for (int i = 0; i < findings->uses.count; i++)
    free(findings->uses.items[i].path);

  free(findings->uses.items);
  free(findings->error);
  fileListFree(findings->unknown, findings->unknownCount);
}

// Where `member` is used on a value of unknown type, or NULL
static const char *unknownUseOf(const Findings *findings, const char *member) {
  size_t length = strlen(member);

  for (int i = 0; i < findings->unknownCount; i++) {
    const char *entry = findings->unknown[i];

    if (strncmp(entry, member, length) == 0 && entry[length] == ' ')
      return entry + length + 1;
  }

  return NULL;
}

static LspCheckObserver observe(Findings *findings) {
  return (LspCheckObserver){onRead, onError, onFailed, findings};
}

static bool findPlaces(const LspRenameQuery *query, bool oneFile,
                       const LspCheckObserver *observer,
                       LspReferences *references) {
  LspReferenceQuery asked = {.fileSource = query->fileSource,
                             .root = query->root,
                             .path = query->path,
                             .text = query->text,
                             .position = query->position,
                             .includeDeclaration = true,
                             .preferValue = true,
                             .oneFile = oneFile,
                             .observer = observer};

  return lspReferences(&asked, references);
}

// The start of the last part of the name written from `start` to `end`, after
// any library prefix
static int lastPart(const char *text, int start, int end) {
  for (int i = end - 1; i > start; i--) {
    if (text[i] == ':' && text[i - 1] == ':')
      return i + 1;
  }

  return start;
}

static bool isWritten(const char *text, int start, int end, const char *word) {
  size_t length = strlen(word);

  return (size_t)(end - start) == length &&
         memcmp(text + start, word, length) == 0;
}

static char *nameIn(const char *text, int start, int end) {
  int from = lastPart(text, start, end);
  char *name = checkAllocated(malloc((size_t)(end - from) + 1));

  memcpy(name, text + from, (size_t)(end - from));
  name[end - from] = '\0';
  return name;
}

// Why the name can't be renamed, or NULL
static char *refusalOfName(const LspReferences *references, const char *name) {
  if (strcmp(name, "Self") == 0 || references->facts.self)
    return format("'%s' can't be renamed.", name);

  if (references->facts.outside)
    return format("'%s' can't be renamed: it is built in, or the standard "
                  "library names it.",
                  name);

  if (references->facts.main)
    return format("'main' can't be renamed: a program starts there.");

  return NULL;
}

static bool isIdentifier(const char *name) {
  Scanner scanner;
  initScanner(&scanner, name);
  Token token = scanToken(&scanner);

  return token.type == TOKEN_IDENTIFIER && token.start == name &&
         (size_t)token.length == strlen(name) && strcmp(name, "Self") != 0 &&
         strcmp(name, "_") != 0;
}

bool lspPrepareRename(const LspRenameQuery *query, LspTextRange *range,
                      char **refusal) {
  Findings findings = {.root = query->root};
  LspCheckObserver observer = observe(&findings);
  LspReferences references = {0};
  bool found = findPlaces(query, /*oneFile=*/true, &observer, &references);
  bool can = false;

  *refusal = NULL;

  if (found) {
    int start = references.askedStart;
    int end = references.askedEnd;
    char *name = nameIn(query->text, start, end);
    char *why = refusalOfName(&references, name);

    can = why == NULL;

    if (can) {
      char *asked = filePathTidied(query->path);
      int from = lastPart(query->text, start, end);

      for (int i = 0; i < references.count; i++) {
        const LspReference *place = &references.items[i];

        if (place->start == start && strcmp(place->path, asked) == 0) {
          *range = place->range;
          range->start.character += from - start;
          break;
        }
      }

      free(asked);
    }

    free(why);
    free(name);
    lspReferencesFree(&references);
  } else if (findings.error != NULL) {
    *refusal =
        format("Can't rename while there is an error: %s", findings.error);
  }

  freeFindings(&findings);
  return can;
}

void lspRenameEditsFree(LspRenameEdits *edits) {
  for (int i = 0; i < edits->count; i++) {
    free(edits->items[i].path);
    free(edits->items[i].newText);
  }

  free(edits->items);
  *edits = (LspRenameEdits){0};
}

// A change as bytes of its file
typedef struct {
  const char *path;
  int start;
  int end;
  // How far into the new text the field's name and the value's name start
  int fieldAt;
  int valueAt;
  int grows;
} Change;

// Where the use at `offset` of `path` is after the changes
static int movedOffset(const Change *changes, int count, const Use *use) {
  int offset = use->offset;

  for (int i = 0; i < count; i++) {
    const Change *change = &changes[i];

    if (strcmp(change->path, use->path) != 0)
      continue;

    if (change->end <= use->offset)
      offset += change->grows;
    else if (change->start <= use->offset)
      offset += change->start - use->offset +
                (use->field ? change->fieldAt : change->valueAt);
  }

  return offset;
}

static int compareUses(const void *a, const void *b) {
  const Use *x = (const Use *)a;
  const Use *y = (const Use *)b;

  if (x->check != y->check)
    return x->check < y->check ? -1 : 1;

  int order = strcmp(x->path, y->path);

  if (order != 0)
    return order;

  if (x->offset != y->offset)
    return x->offset < y->offset ? -1 : 1;

  return (x->def > y->def) - (x->def < y->def);
}

// True if every use still refers to the declaration it did
static bool meansTheSame(Uses *before, Uses *after, const Change *changes,
                         int count) {
  if (before->count != after->count)
    return false;

  for (int i = 0; i < before->count; i++)
    before->items[i].offset = movedOffset(changes, count, &before->items[i]);

  if (before->count > 0) {
    qsort(before->items, (size_t)before->count, sizeof(Use), compareUses);
    qsort(after->items, (size_t)after->count, sizeof(Use), compareUses);
  }

  for (int i = 0; i < before->count; i++) {
    if (compareUses(&before->items[i], &after->items[i]) != 0)
      return false;
  }

  return true;
}

static int changedIndex(const Changed *changed, const char *path) {
  char *tidied = filePathTidied(path);
  int index = -1;

  for (int i = 0; index < 0 && i < changed->count; i++) {
    if (strcmp(changed->paths[i], tidied) == 0)
      index = i;
  }

  free(tidied);
  return index;
}

static char *readChanged(void *data, const char *path) {
  const Changed *changed = data;
  int index = changedIndex(changed, path);

  if (index < 0)
    return fileSourceRead(changed->under, path);

  return format("%s", changed->texts[index]);
}

static bool existsChanged(void *data, const char *path) {
  const Changed *changed = data;

  return fileSourceExists(changed->under, path);
}

// The text of a file with its changes, which are in order
static char *changedText(const char *text, const Change *changes,
                         const LspRenameEdit *edits, int count) {
  size_t length = strlen(text) + 1;

  for (int i = 0; i < count; i++)
    length += strlen(edits[i].newText);

  char *result = checkAllocated(malloc(length));
  size_t written = 0;
  int copied = 0;

  for (int i = 0; i < count; i++) {
    size_t before = (size_t)(changes[i].start - copied);
    memcpy(result + written, text + copied, before);
    written += before;

    size_t added = strlen(edits[i].newText);
    memcpy(result + written, edits[i].newText, added);
    written += added;
    copied = changes[i].end;
  }

  strcpy(result + written, text + copied);
  return result;
}

static int skipBlanks(const char *text, int at) {
  while (text[at] == ' ' || text[at] == '\t')
    at++;

  return at;
}

// True if a field of a struct literal or pattern can end at `at`
static bool endsField(const char *text, int at) {
  while (text[at] != '\0' && strchr(" \t\r\n", text[at]) != NULL)
    at++;

  return text[at] == ',' || text[at] == '}';
}

static bool isFieldUse(const Uses *uses, const char *path, int offset) {
  for (int i = 0; i < uses->count; i++) {
    const Use *use = &uses->items[i];

    if (use->field && use->offset == offset && strcmp(use->path, path) == 0)
      return true;
  }

  return false;
}

// Where `word` ends, when the field named at `field` is given just that name,
// as in `field: word`. Otherwise -1
static int valueEnd(const char *text, const Uses *uses, const char *path,
                    int field, int fieldEnd, const char *word) {
  int colon = skipBlanks(text, fieldEnd);

  if (!isFieldUse(uses, path, field) || text[colon] != ':')
    return -1;

  int value = skipBlanks(text, colon + 1);
  int end = value + (int)strlen(word);

  if (strncmp(text + value, word, strlen(word)) != 0 || !endsField(text, end))
    return -1;

  return end;
}

// Where the field name starts, when the name from `value` to `end` is all the
// field `word` is given, as in `word: value`. Otherwise -1
static int fieldStart(const char *text, const Uses *uses, const char *path,
                      int value, int end, const char *word) {
  int at = value;

  while (at > 0 && (text[at - 1] == ' ' || text[at - 1] == '\t'))
    at--;

  if (at == 0 || text[at - 1] != ':' || !endsField(text, end))
    return -1;

  at--;

  while (at > 0 && (text[at - 1] == ' ' || text[at - 1] == '\t'))
    at--;

  int start = at - (int)strlen(word);

  if (start < 0 || strncmp(text + start, word, strlen(word)) != 0 ||
      !isFieldUse(uses, path, start))
    return -1;

  return start;
}

// Fills in the changes for every place, and the changed text of every file.
// False if a file can't be read
static bool planChanges(const FileSource *fileSource,
                        const LspReferences *references, const Uses *uses,
                        const char *oldName, const char *newName,
                        LspRenameEdits *edits, Change *changes,
                        Changed *changed) {
  int oldLength = (int)strlen(oldName);
  int newLength = (int)strlen(newName);
  int first = 0;
  char *text = NULL;

  for (int i = 0; i < references->count; i++) {
    const LspReference *place = &references->items[i];

    if (text == NULL) {
      text = fileSourceRead(fileSource, place->path);

      if (text == NULL)
        return false;

      first = edits->count;
    }

    // `Self` keeps meaning the type it is written in
    if (!isWritten(text, place->start, place->end, "Self")) {
      int from = lastPart(text, place->start, place->end);
      Change change = {.path = place->path, .start = from, .end = place->end};
      LspTextRange range = place->range;
      char *written;

      range.start.character += from - place->start;

      if (place->shorthand == SHORTHAND_FIELD) {
        written = format("%s: %s", newName, oldName);
        change.valueAt = newLength + 2;
      } else if (place->shorthand == SHORTHAND_VALUE) {
        written = format("%s: %s", oldName, newName);
        change.valueAt = oldLength + 2;
      } else {
        written = format("%s", newName);

        // `name: name` is written as the shorthand
        int end = valueEnd(text, uses, place->path, from, place->end, newName);
        int field = from == place->start ? fieldStart(text, uses, place->path,
                                                      from, place->end, newName)
                                         : -1;

        if (end >= 0) {
          range.end.character += end - place->end;
          change.end = end;
        } else if (field >= 0) {
          range.start.character -= from - field;
          change.start = field;
        }
      }

      change.grows = (int)strlen(written) - (change.end - change.start);
      changes[edits->count] = change;
      edits->items[edits->count++] =
          (LspRenameEdit){format("%s", place->path), range, written};
    }

    bool lastOfFile = i + 1 == references->count ||
                      strcmp(references->items[i + 1].path, place->path) != 0;

    if (lastOfFile) {
      changed->paths[changed->count] = format("%s", place->path);
      changed->texts[changed->count++] = changedText(
          text, changes + first, edits->items + first, edits->count - first);
      free(text);
      text = NULL;
    }
  }

  return true;
}

// Why the changed files can't be accepted, or NULL
static char *verify(const LspRenameQuery *query, const char *newName,
                    const LspReferences *references, Findings *before,
                    Changed *changed, const Change *changes, int changeCount) {
  FileSource source = {
      .read = readChanged, .exists = existsChanged, .data = changed};
  Findings after = {.root = query->root};
  LspCheckObserver observer = observe(&after);

  for (int i = 0; i < references->checkedCount; i++)
    lspObserveCheck(&source, query->root, references->checked[i], &observer);

  char *refusal = NULL;

  if (after.error != NULL)
    refusal =
        format("Renaming to '%s' would not compile: %s", newName, after.error);
  else if (after.declarations != before->declarations ||
           !meansTheSame(&before->uses, &after.uses, changes, changeCount))
    refusal =
        format("Renaming to '%s' would change what a name refers to.", newName);

  freeFindings(&after);
  return refusal;
}

// Why the rename can't be tried, or NULL
static char *refusalOfRename(const Findings *findings,
                             const LspReferences *references,
                             const char *oldName, const char *newName) {
  char *refusal = refusalOfName(references, oldName);

  if (refusal != NULL)
    return refusal;

  if (!isIdentifier(newName))
    return format("'%s' is not a name.", newName);

  if (references->facts.function && strcmp(newName, "main") == 0)
    return format("A function can't be renamed to 'main'.");

  if (findings->error != NULL)
    return format("Can't rename while there is an error: %s", findings->error);

  const char *unknown =
      references->facts.member ? unknownUseOf(findings, oldName) : NULL;

  if (unknown != NULL)
    return format("Can't rename '%s': it is used on a value of unknown type "
                  "at %s.",
                  oldName, unknown);

  return NULL;
}

bool lspRename(const LspRenameQuery *query, const char *newName,
               LspRenameEdits *edits, char **refusal) {
  Findings findings = {.root = query->root};
  LspCheckObserver observer = observe(&findings);
  LspReferences references = {0};

  *refusal = NULL;

  if (!findPlaces(query, /*oneFile=*/false, &observer, &references)) {
    if (findings.error != NULL)
      *refusal =
          format("Can't rename while there is an error: %s", findings.error);

    freeFindings(&findings);
    return false;
  }

  char *oldName =
      nameIn(query->text, references.askedStart, references.askedEnd);
  *refusal = refusalOfRename(&findings, &references, oldName, newName);

  if (*refusal == NULL) {
    size_t room = (size_t)references.count + 1;
    LspRenameEdits planned = {
        checkAllocated(malloc(sizeof(LspRenameEdit) * room)), 0};
    Change *changes = checkAllocated(malloc(sizeof(Change) * room));
    Changed changed = {.under = query->fileSource,
                       .paths = checkAllocated(malloc(sizeof(char *) * room)),
                       .texts = checkAllocated(malloc(sizeof(char *) * room))};

    if (!planChanges(query->fileSource, &references, &findings.uses, oldName,
                     newName, &planned, changes, &changed))
      *refusal = format("Can't rename: a file could not be read.");
    else
      *refusal = verify(query, newName, &references, &findings, &changed,
                        changes, planned.count);

    if (*refusal == NULL)
      *edits = planned;
    else
      lspRenameEditsFree(&planned);

    fileListFree(changed.paths, changed.count);
    fileListFree(changed.texts, changed.count);
    free(changes);
  }

  free(oldName);
  lspReferencesFree(&references);
  freeFindings(&findings);
  return *refusal == NULL;
}
