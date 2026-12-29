#include "compile_source.h"
#include "compiler.h"
#include "error_position.h"
#include "namespaces.h"
#include "parser.h"
#include "resolved_impl_targets.h"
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
  errorSetSourceName(sourceName);
  int fileId = fileSetAdd(files, sourceName);
  fileSetSetPrefix(files, fileId, prefix);

  // Entries recorded here are keyed by AstNode* identity, valid only for
  // the AST this one call parses and (if it gets that far) compiles --
  // see resolved_impl_targets.h.
  resolvedImplTargetsReset();

  int count = 0;
  bool hadError = false;
  Span end = {0};
  AstNode **ast = kind == SOURCE_STDLIB
                      ? parseStdlib(source, fileId, &count, &hadError, &end)
                      : parse(source, fileId, &count, &hadError, &end);

  NamesResult names = NAMES_OK;
  if ((!hadError || checkBroken) && kind != SOURCE_STDLIB) {
    names = namespacesApply(ast, count, prefix);
  }

  if (names == NAMES_INVALID) {
    hadError = true;
  }

  // A tree with holes can be checked, but never compiled
  bool check = !hadError || (checkBroken && names != NAMES_INVALID);

  // Only files are held to declarations. The type checker still runs after
  // a top-level error, so one run shows both kinds.
  bool topLevelOk = true;
  if (check && kind != SOURCE_SNIPPET) {
    topLevelOk = topLevelCheck(ast, count, kind == SOURCE_ENTRY_FILE);
  }

  if (check && typecheck) {
    bool checked = kind == SOURCE_STDLIB
                       ? typchkCheckStdlibWithInfo(ast, count, info)
                       : typchkCheckProgramWithInfo(ast, count, info);
    if (!checked) {
      hadError = true;
    }
  }

  // An undefined name does not stop the type check, so one run shows both
  // kinds of error.
  if (!topLevelOk || names == NAMES_UNDEFINED) {
    hadError = true;
  }

  CompiledUnit *unit = hadError ? NULL : compile(ast, count, end, sourceName);

  astFreeAll();
  free(ast);

  return unit;
}
