#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "compile_source.h"
#include "compiler.h"
#include "error_position.h"
#include "modules.h"
#include "parser.h"
#include "top_level.h"
#include "typecheck.h"

CompiledUnit *compileSource(const char *source, SourceFileSet *files,
                            SourceKind kind, const char *sourceName,
                            const char *prefix, bool typecheck) {
  return compileSourceWithInfo(source, files, kind, sourceName, prefix,
                               typecheck, NULL,
                               /*checkBroken=*/false);
}

CompiledUnit *compileSourceWithInfo(const char *source, SourceFileSet *files,
                                    SourceKind kind, const char *sourceName,
                                    const char *prefix, bool typecheck,
                                    TypeInfo *info, bool checkBroken) {
  Source only = {
      .text = source, .name = sourceName, .module = prefix, .kind = kind};
  CompiledUnits units;

  compileSources(&only, 1, files, typecheck, info, checkBroken, &units);

  CompiledUnit *unit = units.count > 0 ? units.items[0] : NULL;
  free(units.items);
  return unit;
}

// A source that is parsed
typedef struct {
  AstNode **ast;
  int count;
  Span end;
} ParsedSource;

static void *allocate(size_t count, size_t size) {
  void *memory = calloc(count + 1, size);

  if (memory == NULL) {
    fprintf(stderr, "Not enough memory to compile.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  return memory;
}

// Returns false if any source does not parse
static bool parseAll(const Source *sources, int count, SourceFileSet *files,
                     ParsedSource *parsed) {
  bool ok = true;

  for (int i = 0; i < count; i++) {
    const Source *source = &sources[i];
    ParsedSource *result = &parsed[i];
    bool hadError = false;
    int fileId = fileSetAdd(files, source->name);

    fileSetSetPrefix(files, fileId, source->module);
    result->ast = (source->kind == SOURCE_STDLIB ? parseStdlib : parse)(
        source->text, fileId, &result->count, &hadError, &result->end);
    ok = ok && !hadError;
  }

  return ok;
}

static NamesResult worse(NamesResult a, NamesResult b) { return a > b ? a : b; }

static Module *moduleOf(const Source *source) {
  if (source->isProjectFile)
    return moduleOfFile(source->module, source->name);

  return source->module != NULL ? moduleAt(source->module) : moduleUnnamed();
}

// Declares the names of every source before looking any up
static NamesResult applyNames(const Source *sources, int count,
                              const ParsedSource *parsed) {
  NamesResult result = NAMES_OK;

  // Every module first, so a name that clashes with one is found
  for (int i = 0; i < count; i++)
    moduleOf(&sources[i]);

  for (int i = 0; i < count; i++) {
    if (sources[i].kind != SOURCE_STDLIB)
      result = worse(result, modulesDeclare(moduleOf(&sources[i]),
                                            parsed[i].ast, parsed[i].count));
  }

  for (int i = 0; i < count; i++) {
    if (sources[i].kind != SOURCE_STDLIB)
      result = worse(result, modulesResolve(moduleOf(&sources[i]),
                                            parsed[i].ast, parsed[i].count,
                                            sources[i].kind == SOURCE_SNIPPET));
  }

  return result;
}

static int countWithBlocks(AstNode **ast, int count) {
  int total = 0;

  for (int i = 0; i < count; i++)
    total += ast[i]->kind == NODE_MODULE
                 ? countWithBlocks(ast[i]->as.module.items,
                                   ast[i]->as.module.itemCount)
                 : 1;

  return total;
}

static int addWithBlocks(AstNode **ast, int count, AstNode **out) {
  int added = 0;

  for (int i = 0; i < count; i++) {
    if (ast[i]->kind == NODE_MODULE)
      added += addWithBlocks(ast[i]->as.module.items,
                             ast[i]->as.module.itemCount, out + added);
    else
      out[added++] = ast[i];
  }

  return added;
}

// Puts what each `module` block declares in the place of the block. Every name
// says which module it is from by now
static void openBlocks(ParsedSource *parsed) {
  AstNode **all = allocate((size_t)countWithBlocks(parsed->ast, parsed->count),
                           sizeof(AstNode *));

  parsed->count = addWithBlocks(parsed->ast, parsed->count, all);
  free(parsed->ast);
  parsed->ast = all;
}

// Checks the declarations of all sources as if they were one file
static bool checkTypes(const Source *sources, int count,
                       const ParsedSource *parsed, TypeInfo *info) {
  int total = 0;

  for (int i = 0; i < count; i++)
    total += parsed[i].count;

  AstNode **all = allocate((size_t)total, sizeof(AstNode *));
  int next = 0;

  for (int i = 0; i < count; i++) {
    for (int j = 0; j < parsed[i].count; j++)
      all[next++] = parsed[i].ast[j];
  }

  bool ok = sources[0].kind == SOURCE_STDLIB
                ? typchkCheckStdlibWithInfo(all, total, info)
                : typchkCheckProgramWithInfo(all, total, info);
  free(all);
  return ok;
}

typedef enum {
  PART_ALL,
  PART_TYPES, // the structs and enums
  PART_REST,
} SourcePart;

static bool isInPart(const AstNode *node, SourcePart part) {
  if (node->kind == NODE_USE)
    return false;

  bool isType = node->kind == NODE_STRUCT || node->kind == NODE_ENUM;
  return part == PART_ALL || isType == (part == PART_TYPES);
}

// Adds a unit for one part of a source, unless the source has nothing in it.
// Returns false if it does not compile
static bool compilePart(const Source *source, const ParsedSource *parsed,
                        SourcePart part, CompiledUnits *units) {
  AstNode **nodes = allocate((size_t)parsed->count, sizeof(AstNode *));
  int count = 0;

  for (int i = 0; i < parsed->count; i++) {
    if (isInPart(parsed->ast[i], part))
      nodes[count++] = parsed->ast[i];
  }

  bool ok = true;

  if (count > 0 || part == PART_ALL) {
    CompiledUnit *unit = compile(nodes, count, parsed->end, source->name);
    ok = unit != NULL;

    if (ok)
      units->items[units->count++] = unit;
  }

  free(nodes);
  return ok;
}

static bool compileAll(const Source *sources, int count,
                       const ParsedSource *parsed, CompiledUnits *units) {
  bool ok = true;

  units->items = allocate((size_t)count * 2, sizeof(CompiledUnit *));

  for (int i = 0; i < count; i++)
    compilerAddReadOnlyGlobals(parsed[i].ast, parsed[i].count);

  if (count == 1) {
    ok = compilePart(&sources[0], &parsed[0], PART_ALL, units);
  } else {
    for (int i = 0; i < count; i++)
      ok = compilePart(&sources[i], &parsed[i], PART_TYPES, units) && ok;

    for (int i = 0; i < count; i++)
      ok = compilePart(&sources[i], &parsed[i], PART_REST, units) && ok;
  }

  if (!ok)
    compiledUnitsFree(units);

  return ok;
}

bool compileSources(const Source *sources, int count, SourceFileSet *files,
                    bool typecheck, TypeInfo *info, bool checkBroken,
                    CompiledUnits *units) {
  *units = (CompiledUnits){0};

  if (count == 0)
    return true;

  // For errors that belong to no file
  errorSetSourceName(sources[0].name);
  errorSetFiles(files);

  SessionNames namesBefore = typchkSessionNames();
  SessionModules modulesBefore = {0};

  if (sources[0].kind == SOURCE_SNIPPET)
    modulesBefore = modulesInSession();

  ParsedSource *parsed = allocate((size_t)count, sizeof(ParsedSource));
  bool ok = parseAll(sources, count, files, parsed);
  NamesResult names =
      ok || checkBroken ? applyNames(sources, count, parsed) : NAMES_OK;

  // A tree with holes can be checked, but never compiled
  bool check = (ok || checkBroken) && names != NAMES_INVALID;

  // An undefined name does not stop the later checks, so one run shows both
  // kinds of error
  ok = ok && names == NAMES_OK;

  for (int i = 0; i < count; i++)
    openBlocks(&parsed[i]);

  // Only files are held to declarations. The type checker still runs after a
  // top-level error, for the same reason
  for (int i = 0; check && i < count; i++) {
    if (sources[i].kind != SOURCE_SNIPPET &&
        !topLevelCheck(parsed[i].ast, parsed[i].count,
                       sources[i].kind == SOURCE_ENTRY_FILE))
      ok = false;
  }

  if (check && typecheck && !checkTypes(sources, count, parsed, info))
    ok = false;

  ok = ok && compileAll(sources, count, parsed, units);

  // The next snippet of the session can't use what a failed one declared
  if (!ok && sources[0].kind == SOURCE_SNIPPET) {
    typchkSessionForgetNamesAfter(namesBefore);
    modulesForgetAfter(modulesBefore);
  }

  astFreeAll();

  for (int i = 0; i < count; i++)
    free(parsed[i].ast);

  free(parsed);
  errorSetFiles(NULL);
  return ok;
}
