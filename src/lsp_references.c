#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "lsp_check_info.h"
#include "lsp_module_name.h"
#include "lsp_references.h"
#include "project.h"
#include "project_files.h"
#include "stdlib_source.h"
#include "types.h"

// A declaration, told apart in a way that holds from one check to the next
typedef struct {
  // NULL for the standard library and for a built-in
  char *path;
  // Where the name starts, or -1 for a built-in
  int offset;
  // The name of a built-in, or NULL
  char *builtin;
} Target;

typedef struct {
  char *path;
  int start;
  int end;
  LspTextRange range;
  LspShorthand shorthand;
} Place;

typedef struct {
  const FileSource *fileSource;
  const char *root;
  // The file the current check is of
  const char *path;
  // The text and offset of the request, or a NULL text in the later checks
  const char *text;
  int offset;
  bool includeDeclaration;
  bool preferValue;
  const LspCheckObserver *observer;

  LspNameFacts facts;
  int askedStart;
  int askedEnd;
  char **checked;
  int checkedCount;

  Target *targets;
  int targetCount;
  int targetCapacity;
  Place *places;
  int placeCount;
  int placeCapacity;
  // Something found can be used by another file of the project
  bool shared;
  bool found;
  // The files whose names other files can use: the ones in src, and the
  // libraries
  char **shares;
  int shareCount;
  // The first file in src, which brings in all the others, or NULL
  char *module;
} Search;

// The files of one check, with the path and text of each once it is needed
typedef struct {
  const Search *search;
  const SourceFileSet *files;
  int checkedId;
  char **paths;
  char **texts;
} Checked;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to find references.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

static char *copyString(const char *text) {
  char *copy = checkAllocated(malloc(strlen(text) + 1));

  return strcpy(copy, text);
}

// Makes room for one more entry of `size` bytes
static void *grow(void *items, int count, int *capacity, size_t size) {
  if (count < *capacity)
    return items;

  *capacity = *capacity == 0 ? 16 : *capacity * 2;
  return checkAllocated(realloc(items, size * (size_t)*capacity));
}

// `path` inside the project, tidied
static char *fullPath(const char *root, const char *path) {
  char *joined = projectPath(root, path);
  char *tidied = filePathTidied(joined);

  free(joined);
  return tidied;
}

static bool isStdlib(const Checked *checked, int fileId) {
  const SourceFile *file = fileSetGet(checked->files, fileId);

  return file == NULL || strcmp(file->name, STDLIB_SOURCE_NAME) == 0;
}

// The name the file of `fileId` is read by. The caller frees it
static char *readPath(const Checked *checked, int fileId) {
  if (fileId == checked->checkedId)
    return copyString(checked->search->path);

  return projectPath(checked->search->root,
                     fileSetGet(checked->files, fileId)->name);
}

static const char *pathOf(Checked *checked, int fileId) {
  if (checked->paths[fileId] == NULL) {
    char *read = readPath(checked, fileId);
    checked->paths[fileId] = filePathTidied(read);
    free(read);
  }

  return checked->paths[fileId];
}

// NULL if the file can't be read
static const char *textOf(Checked *checked, int fileId) {
  if (checked->texts[fileId] == NULL) {
    char *read = readPath(checked, fileId);
    checked->texts[fileId] = fileSourceRead(checked->search->fileSource, read);
    free(read);
  }

  return checked->texts[fileId];
}

static bool isNameByte(char byte) {
  return isalnum((unsigned char)byte) || byte == '_';
}

static bool holds(Span span, int fileId, int offset) {
  return span.fileId == fileId && span.startOffset <= offset &&
         offset < span.endOffset;
}

static bool sameSpan(Span a, Span b) {
  return a.fileId == b.fileId && a.startOffset == b.startOffset &&
         a.endOffset == b.endOffset;
}

// The span of the name at `offset`: a declared name, or else a use of one
static bool nameAt(const TypeInfo *info, int fileId, int offset, Span *name) {
  for (int i = 0; i < info->defCount; i++) {
    if (info->defs[i].hasPlace &&
        holds(info->defs[i].nameSpan, fileId, offset)) {
      *name = info->defs[i].nameSpan;
      return true;
    }
  }

  for (int i = 0; i < info->useCount; i++) {
    if (holds(info->uses[i].span, fileId, offset)) {
      *name = info->uses[i].span;
      return true;
    }
  }

  return false;
}

// Marks in `wanted` what the name written at `name` refers to. A shorthand such
// as the `x` of `Point { x }` refers to two declarations.
static void markNamed(const TypeInfo *info, Span name, bool *wanted) {
  for (int i = 0; i < info->defCount; i++) {
    if (info->defs[i].hasPlace && sameSpan(info->defs[i].nameSpan, name))
      wanted[i] = true;
  }

  for (int i = 0; i < info->useCount; i++) {
    if (sameSpan(info->uses[i].span, name))
      wanted[info->uses[i].def] = true;
  }
}

// Adds the trait method each marked method implements, then every method that
// implements a marked one
static void markTraitMethods(const TypeInfo *info, bool *wanted) {
  for (int i = 0; i < info->defCount; i++) {
    if (wanted[i] && info->defs[i].implements > 0)
      wanted[info->defs[i].implements - 1] = true;
  }

  for (int i = 0; i < info->defCount; i++) {
    if (info->defs[i].implements > 0 && wanted[info->defs[i].implements - 1])
      wanted[i] = true;
  }
}

// The declaration as a target, which holds its own copies
static Target targetOf(Checked *checked, const InfoDef *def) {
  if (!def->hasPlace) {
    char *name = checkAllocated(malloc((size_t)def->name.length + 1));
    memcpy(name, internedNameChars(def->name), (size_t)def->name.length);
    name[def->name.length] = '\0';
    return (Target){.offset = -1, .builtin = name};
  }

  Target target = {.offset = def->nameSpan.startOffset};

  if (!isStdlib(checked, def->nameSpan.fileId))
    target.path = copyString(pathOf(checked, def->nameSpan.fileId));

  return target;
}

static void freeTarget(Target *target) {
  free(target->path);
  free(target->builtin);
}

static bool sameText(const char *a, const char *b) {
  return a == NULL || b == NULL ? a == b : strcmp(a, b) == 0;
}

static bool isTarget(Checked *checked, const InfoDef *def) {
  const Search *search = checked->search;
  Target target = targetOf(checked, def);
  bool found = false;

  for (int i = 0; !found && i < search->targetCount; i++) {
    const Target *other = &search->targets[i];
    found = other->offset == target.offset &&
            sameText(other->path, target.path) &&
            sameText(other->builtin, target.builtin);
  }

  freeTarget(&target);
  return found;
}

// True if another file of the project can name the declaration
static bool isShared(const Search *search, const InfoDef *def,
                     const Target *target) {
  if (def->kind == DEF_PARAMETER || def->kind == DEF_GENERIC_PARAM ||
      (def->kind == DEF_VARIABLE && def->parent.index >= 0))
    return false;

  if (target->path == NULL)
    return true;

  for (int i = 0; i < search->shareCount; i++) {
    if (strcmp(search->shares[i], target->path) == 0)
      return true;
  }

  return false;
}

static bool isNamed(const InfoDef *def, const char *name) {
  int length = (int)strlen(name);

  return def->name.length == length &&
         memcmp(internedNameChars(def->name), name, (size_t)length) == 0;
}

// Whether the name asked for is not the one the declaration has
static bool isAlias(const Search *search, const InfoDef *def) {
  const char *chars = internedNameChars(def->name);
  int length = 0;

  while (search->askedEnd - length > search->askedStart &&
         isNameByte(search->text[search->askedEnd - length - 1]))
    length++;

  int start = def->name.length - length;

  return start < 0 || (start > 0 && chars[start - 1] != ':') ||
         memcmp(chars + start, search->text + search->askedEnd - length,
                (size_t)length) != 0;
}

static void addFacts(Search *search, const InfoDef *def, const Target *target) {
  bool topLevel = def->parent.index < 0;

  search->facts.alias |= isAlias(search, def);
  search->facts.outside |= target->path == NULL;
  search->facts.self |= def->kind == DEF_PARAMETER && isNamed(def, "self");
  search->facts.function |= def->kind == DEF_FUNCTION && topLevel;
  search->facts.main |=
      def->kind == DEF_FUNCTION && topLevel && isNamed(def, "main");
  search->facts.member |= def->kind == DEF_FIELD || def->kind == DEF_METHOD;
}

// True if the name written at `span` refers to a field, or with `field` false
// to something else, that isn't wanted
static bool hasOther(const TypeInfo *info, Span span, const bool *wanted,
                     bool field) {
  for (int i = 0; i < info->useCount; i++) {
    int def = info->uses[i].def;

    if (!wanted[def] && sameSpan(info->uses[i].span, span) &&
        (info->defs[def].kind == DEF_FIELD) == field)
      return true;
  }

  for (int i = 0; i < info->defCount; i++) {
    if (!wanted[i] && info->defs[i].hasPlace &&
        sameSpan(info->defs[i].nameSpan, span) &&
        (info->defs[i].kind == DEF_FIELD) == field)
      return true;
  }

  return false;
}

// Leaves the variable of `Point { x }` wanted, and not the field
static void unmarkField(const TypeInfo *info, bool *wanted) {
  bool value = false;

  for (int i = 0; i < info->defCount; i++)
    value |= wanted[i] && info->defs[i].kind != DEF_FIELD;

  for (int i = 0; value && i < info->defCount; i++)
    wanted[i] &= info->defs[i].kind != DEF_FIELD;
}

// Finds what is named at the position and remembers it as the targets
static bool markAsked(Search *search, Checked *checked, const TypeInfo *info,
                      bool *wanted) {
  int fileId = checked->checkedId;
  int offset = search->offset;
  const char *path = fileSetGet(checked->files, fileId)->prefix;
  LspByteRange word;
  Span name;

  // The name of a file or a folder, and not of what is in it
  if (lspModuleNamedAt(moduleHolding(path, fileId, offset), search->text,
                       offset, &word) != NULL)
    return false;

  if (!nameAt(info, fileId, offset, &name)) {
    // The cursor just after a name's last letter is on the name too
    if (offset == 0 || isNameByte(search->text[offset]) ||
        !isNameByte(search->text[offset - 1]) ||
        !nameAt(info, fileId, offset - 1, &name))
      return false;
  }

  search->askedStart = name.startOffset;
  search->askedEnd = name.endOffset;
  markNamed(info, name, wanted);

  if (search->preferValue)
    unmarkField(info, wanted);

  markTraitMethods(info, wanted);

  for (int i = 0; i < info->defCount; i++) {
    if (!wanted[i])
      continue;

    Target target = targetOf(checked, &info->defs[i]);
    search->shared |= isShared(search, &info->defs[i], &target);
    addFacts(search, &info->defs[i], &target);
    search->targets = grow(search->targets, search->targetCount,
                           &search->targetCapacity, sizeof(Target));
    search->targets[search->targetCount++] = target;
  }

  search->found = true;
  return true;
}

static void addPlace(Search *search, Checked *checked, const TypeInfo *info,
                     const bool *wanted, int def, Span span) {
  if (isStdlib(checked, span.fileId))
    return;

  const char *text = textOf(checked, span.fileId);

  if (text == NULL)
    return;

  LspTextRange range = {lspTextPositionInLine(text + span.startOffset,
                                              span.startLine, span.startColumn),
                        lspTextPositionInLine(text + span.endOffset,
                                              span.endLine, span.endColumn)};

  search->places = grow(search->places, search->placeCount,
                        &search->placeCapacity, sizeof(Place));
  LspShorthand shorthand = NOT_SHORTHAND;

  if (info->defs[def].kind == DEF_FIELD) {
    if (hasOther(info, span, wanted, false))
      shorthand = SHORTHAND_FIELD;
  } else if (hasOther(info, span, wanted, true)) {
    shorthand = SHORTHAND_VALUE;
  }

  search->places[search->placeCount++] =
      (Place){copyString(pathOf(checked, span.fileId)), span.startOffset,
              span.endOffset, range, shorthand};
}

static void readCheck(const TypeInfo *info, int fileId,
                      const SourceFileSet *files, void *context) {
  Search *search = context;

  if (search->observer != NULL)
    search->observer->read(search->observer->context, search->path, info,
                           fileId, files);

  Checked checked = {.search = search, .files = files, .checkedId = fileId};
  checked.paths =
      checkAllocated(calloc((size_t)files->count + 1, sizeof(char *)));
  checked.texts =
      checkAllocated(calloc((size_t)files->count + 1, sizeof(char *)));
  bool *wanted =
      checkAllocated(calloc((size_t)info->defCount + 1, sizeof(bool)));
  bool marked = true;

  if (search->text != NULL) {
    marked = markAsked(search, &checked, info, wanted);
  } else {
    for (int i = 0; i < info->defCount; i++)
      wanted[i] = isTarget(&checked, &info->defs[i]);

    markTraitMethods(info, wanted);
  }

  for (int i = 0; marked && search->includeDeclaration && i < info->defCount;
       i++) {
    if (wanted[i] && info->defs[i].hasPlace)
      addPlace(search, &checked, info, wanted, i, info->defs[i].nameSpan);
  }

  for (int i = 0; marked && i < info->useCount; i++) {
    if (wanted[info->uses[i].def])
      addPlace(search, &checked, info, wanted, info->uses[i].def,
               info->uses[i].span);
  }

  for (int i = 0; i < files->count; i++) {
    free(checked.paths[i]);
    free(checked.texts[i]);
  }

  free(checked.paths);
  free(checked.texts);
  free(wanted);
}

// Adds every file in src to the ones that share their names
static void readModules(Search *search) {
  ProjectFiles files;

  projectFilesIn(search->fileSource, search->root, "src", &files);

  for (int i = 0; i < files.count; i++) {
    char *location = fullPath(search->root, files.items[i].path);

    search->shares = fileListAdd(search->shares, &search->shareCount, location);

    if (search->module == NULL)
      search->module = copyString(location);

    free(location);
  }

  projectFilesFree(&files);
}

// Adds the full paths of the project's libraries
static void readLibraries(Search *search, const KirbyProject *project) {
  ProjectError ignored = {0};

  if (project->libs == NULL) {
    char *location = fullPath(search->root, PROJECT_DEFAULT_LIB);

    if (fileSourceExists(search->fileSource, location))
      search->shares =
          fileListAdd(search->shares, &search->shareCount, location);

    free(location);
    return;
  }

  if (!projectCheckLibs(project, &ignored))
    return;

  for (int i = 0; i < project->libCount; i++) {
    char *location = fullPath(search->root, project->libs[i].path);
    search->shares = fileListAdd(search->shares, &search->shareCount, location);
    free(location);
  }
}

static void reportError(const SourceError *error, void *data) {
  const Search *search = data;

  search->observer->error(search->path, error, search->observer->context);
}

// A check made only for an observer
typedef struct {
  const char *path;
  const LspCheckObserver *observer;
} Observed;

static void observeRead(const TypeInfo *info, int fileId,
                        const SourceFileSet *files, void *context) {
  const Observed *observed = context;

  observed->observer->read(observed->observer->context, observed->path, info,
                           fileId, files);
}

static void observeError(const SourceError *error, void *data) {
  const Observed *observed = data;

  observed->observer->error(observed->path, error, observed->observer->context);
}

void lspObserveCheck(const FileSource *fileSource, const char *root,
                     const char *path, const LspCheckObserver *observer) {
  Observed observed = {path, observer};
  ProjectError problem = {0};

  lspCheckWithInfoAndErrors(fileSource, root, path, observeRead, &observed,
                            observeError, &observed, &problem);

  if (problem.message[0] != '\0')
    observer->failed(path, problem.message, observer->context);
}

// Checks the file at `path` and collects what it has of the targets
static void checkFile(Search *search, const char *path) {
  const LspCheckObserver *observer = search->observer;
  ProjectError problem = {0};

  search->path = path;
  search->checked = fileListAdd(search->checked, &search->checkedCount, path);
  lspCheckWithInfoAndErrors(search->fileSource, search->root, path, readCheck,
                            search, observer != NULL ? reportError : NULL,
                            search, &problem);

  if (observer != NULL && problem.message[0] != '\0')
    observer->failed(path, problem.message, observer->context);
}

// Checks one more file of the project, if there is one at `path`
static void checkAlso(Search *search, const char *asked, const char *path) {
  if (strcmp(path, asked) == 0 || !fileSourceExists(search->fileSource, path))
    return;

  for (int i = 0; i < search->checkedCount; i++) {
    if (strcmp(search->checked[i], path) == 0)
      return;
  }

  checkFile(search, path);
}

// Checks the files in `folder` that use the project
static void checkUsersIn(Search *search, const char *folder,
                         const char *asked) {
  ProjectFiles files;

  projectFilesIn(search->fileSource, search->root, folder, &files);

  for (int i = 0; i < files.count; i++) {
    char *path = fullPath(search->root, files.items[i].path);
    char *source = fileSourceRead(search->fileSource, path);

    if (source != NULL && sourceUsesProject(source))
      checkAlso(search, asked, path);

    free(source);
    free(path);
  }

  projectFilesFree(&files);
}

// Checks the files of the project that can use the names of others
static void checkUsers(Search *search, const KirbyProject *project,
                       const char *asked) {
  char *bin = fullPath(
      search->root, project->bin != NULL ? project->bin : PROJECT_DEFAULT_BIN);
  checkAlso(search, asked, bin);
  free(bin);

  char *folder = fullPath(search->root, project->examples != NULL
                                            ? project->examples
                                            : PROJECT_DEFAULT_EXAMPLES);
  int count = 0;
  char **names = fileSourceList(search->fileSource, folder, &count);

  for (int i = 0; i < count; i++) {
    size_t length = strlen(names[i]);

    if (length < 4 || strcmp(names[i] + length - 4, ".krb") != 0)
      continue;

    char *example = projectPath(folder, names[i]);
    checkAlso(search, asked, example);
    free(example);
  }

  fileListFree(names, count);
  free(folder);

  checkUsersIn(search, "bin", asked);
  checkUsersIn(search,
               project->examples != NULL ? project->examples
                                         : PROJECT_DEFAULT_EXAMPLES,
               asked);
  checkUsersIn(search, "tests", asked);

  if (project->name != NULL && search->module != NULL)
    checkAlso(search, asked, search->module);
  // The last library loads all the others
  else if (search->shareCount > 0)
    checkAlso(search, asked, search->shares[search->shareCount - 1]);
}

static int comparePlaces(const void *a, const void *b) {
  const Place *x = (const Place *)a;
  const Place *y = (const Place *)b;
  int order = strcmp(x->path, y->path);

  if (order != 0)
    return order;

  if (x->start != y->start)
    return x->start < y->start ? -1 : 1;

  return (x->end > y->end) - (x->end < y->end);
}

// Moves the places into `references`, sorted and without repeats
static void takePlaces(Search *search, LspReferences *references) {
  if (search->placeCount > 0)
    qsort(search->places, (size_t)search->placeCount, sizeof(Place),
          comparePlaces);

  references->items = checkAllocated(
      malloc(sizeof(LspReference) * (size_t)(search->placeCount + 1)));
  references->count = 0;

  for (int i = 0; i < search->placeCount; i++) {
    const Place *place = &search->places[i];

    // The path of a repeat is the one already moved
    if (i > 0 && comparePlaces(place, &search->places[i - 1]) == 0)
      continue;

    references->items[references->count++] =
        (LspReference){copyString(place->path), place->range, place->start,
                       place->end, place->shorthand};
  }
}

static void freeSearch(Search *search) {
  for (int i = 0; i < search->targetCount; i++)
    freeTarget(&search->targets[i]);

  for (int i = 0; i < search->placeCount; i++)
    free(search->places[i].path);

  fileListFree(search->checked, search->checkedCount);
  free(search->targets);
  free(search->places);
  fileListFree(search->shares, search->shareCount);
  free(search->module);
}

void lspReferencesFree(LspReferences *references) {
  for (int i = 0; i < references->count; i++)
    free(references->items[i].path);

  free(references->items);
  fileListFree(references->checked, references->checkedCount);
  *references = (LspReferences){0};
}

bool lspReferences(const LspReferenceQuery *query, LspReferences *references) {
  const FileSource *fileSource = query->fileSource;
  const char *root = query->root;
  Search search = {.fileSource = fileSource,
                   .root = root,
                   .text = query->text,
                   .offset =
                       lspByteOffsetFromPosition(query->text, query->position),
                   .includeDeclaration = query->includeDeclaration,
                   .preferValue = query->preferValue,
                   .observer = query->observer};
  KirbyProject project = {0};
  ProjectError ignored = {0};
  char *projectFile = projectPath(root, "kirby.project.toml");
  bool hasProject = fileSourceExists(fileSource, projectFile) &&
                    projectLoad(fileSource, root, &project, &ignored);

  free(projectFile);

  if (hasProject && project.name != NULL)
    readModules(&search);

  if (hasProject)
    readLibraries(&search, &project);

  checkFile(&search, query->path);

  if (search.found && search.shared && hasProject && !query->oneFile) {
    char *asked = filePathTidied(query->path);
    search.text = NULL;
    checkUsers(&search, &project, asked);
    free(asked);
  }

  if (search.found) {
    LspReferences found = {.facts = search.facts,
                           .askedStart = search.askedStart,
                           .askedEnd = search.askedEnd,
                           .checked = search.checked,
                           .checkedCount = search.checkedCount};
    search.checked = NULL;
    search.checkedCount = 0;
    takePlaces(&search, &found);
    *references = found;
  }

  if (hasProject)
    projectFree(&project);

  freeSearch(&search);
  return search.found;
}
