#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "lsp_check_info.h"
#include "lsp_definition.h"
#include "lsp_module_name.h"
#include "project.h"
#include "stdlib_source.h"

typedef struct {
  const FileSource *fileSource;
  const char *root;
  const char *path;
  const char *text;
  int offset;
  LspDefinitions *definitions;
  bool found;
} Lookup;

static char *copyString(const char *text) {
  char *copy = malloc(strlen(text) + 1);

  if (copy == NULL) {
    fputs("Not enough memory to find a declaration.\n", stderr);
    exit(71);
  }

  return strcpy(copy, text);
}

/* Describes where `name` is, or returns false if the file cannot be found. A
 * file other than the checked one is read to count the range in its text. */
static bool locate(const Lookup *lookup, const SourceFileSet *files,
                   int checkedId, Span name, LspDefinition *definition) {
  const SourceFile *file = fileSetGet(files, name.fileId);

  if (file == NULL)
    return false;

  const char *text = lookup->text;
  char *owned = NULL;

  if (name.fileId == checkedId) {
    definition->path = copyString(lookup->path);
  } else if (strcmp(file->name, STDLIB_SOURCE_NAME) == 0) {
    definition->path = NULL;
    text = KIRBY_STDLIB;
  } else {
    definition->path = projectPath(lookup->root, file->name);
    owned = fileSourceRead(lookup->fileSource, definition->path);

    if (owned == NULL) {
      free(definition->path);
      return false;
    }

    text = owned;
  }

  definition->range = lspTextRangeFromBytes(
      text, name.startLine, name.startColumn, name.endLine, name.endColumn);
  free(owned);
  return true;
}

// Where a module is: the start of its file, or the name of its block. False for
// a folder without a file
static bool placeOfModule(const Module *module, const SourceFileSet *files,
                          Span *place) {
  const Span *block = moduleBlockName(module);
  const char *path = moduleFile(module);

  if (block != NULL) {
    *place = *block;
    return true;
  }

  for (int i = 0; path != NULL && i < files->count; i++) {
    if (strcmp(fileSetGet(files, i)->name, path) == 0) {
      *place = (Span){.fileId = i};
      return true;
    }
  }

  return false;
}

static void find(const TypeInfo *info, int fileId, const SourceFileSet *files,
                 void *context) {
  Lookup *lookup = context;
  const char *path = fileSetGet(files, fileId)->module;
  LspByteRange word;
  const Module *module =
      lspModuleNamedAt(moduleHolding(path, fileId, lookup->offset),
                       lookup->text, lookup->offset, &word);

  if (module != NULL) {
    Span place;

    lookup->found =
        placeOfModule(module, files, &place) &&
        locate(lookup, files, fileId, place, &lookup->definitions->items[0]);
    lookup->definitions->count = lookup->found ? 1 : 0;
    return;
  }

  int uses[LSP_MAX_DEFINITIONS];
  int count = typeInfoFindUsesAt(info, fileId, lookup->offset, uses,
                                 LSP_MAX_DEFINITIONS);

  LspDefinitions *definitions = lookup->definitions;

  for (int i = 0; i < count; i++) {
    Span name = info->defs[info->uses[uses[i]].def].nameSpan;

    if (locate(lookup, files, fileId, name,
               &definitions->items[definitions->count]))
      definitions->count++;
  }

  lookup->found = definitions->count > 0;
}

void lspDefinitionsFree(LspDefinitions *definitions) {
  for (int i = 0; i < definitions->count; i++)
    free(definitions->items[i].path);

  *definitions = (LspDefinitions){0};
}

bool lspDefinition(const FileSource *fileSource, const char *root,
                   const char *path, const char *text, LspTextPosition position,
                   LspDefinitions *definitions) {
  LspDefinitions found = {0};
  Lookup lookup = {.fileSource = fileSource,
                   .root = root,
                   .path = path,
                   .text = text,
                   .offset = lspByteOffsetFromPosition(text, position),
                   .definitions = &found};

  lspCheckWithInfo(fileSource, root, path, find, &lookup);

  if (!lookup.found)
    return false;

  *definitions = found;
  return true;
}
