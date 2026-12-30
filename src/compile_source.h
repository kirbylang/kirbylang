#ifndef kirby_compile_source_h
#define kirby_compile_source_h

#include <stdbool.h>

#include "compiled_unit.h"
#include "source_file_set.h"
#include "type_info.h"

#define STDLIB_SOURCE_NAME "stdlib/stdlib.krb"

/* What a piece of source is. An entry file is the program `krb run` starts, a
 * library file is loaded for what it declares, the standard library is the
 * library file that declares the builtin traits, and a snippet is code from
 * the REPL or `krb exec`. */
typedef enum {
  SOURCE_ENTRY_FILE,
  SOURCE_LIBRARY_FILE,
  SOURCE_STDLIB,
  SOURCE_SNIPPET
} SourceKind;

/**
 * Parses, checks and compiles `source`. Errors go to stderr, or to the source
 * error sink. Returns NULL if there were any. The type checker session must
 * have begun. `sourceName` names the source in errors. The source is added to
 * `files`, which the caller keeps for every source of the run.
 */
CompiledUnit *compileSource(const char *source, SourceFileSet *files,
                            SourceKind kind, const char *sourceName,
                            const char *prefix, bool typecheck);

/**
 * Like compileSource(). The checker also records what it finds about the
 * program in `info`, which the caller owns. NULL records nothing. The
 * standard library is never recorded.
 *
 * With `checkBroken`, source that does not parse is still type checked, so
 * that there is info to read. The result is NULL either way.
 */
CompiledUnit *compileSourceWithInfo(const char *source, SourceFileSet *files,
                                    SourceKind kind, const char *sourceName,
                                    const char *prefix, bool typecheck,
                                    TypeInfo *info, bool checkBroken);

// One of several sources that are checked together
typedef struct {
  const char *text;
  const char *name;   // names the source in errors
  const char *module; // the module's path, or NULL when its names are global
  bool isProjectFile; // in the project's src, and not one of its "libs"
  SourceKind kind;
} Source;

/**
 * Like compileSourceWithInfo(), for sources that can use each other's names in
 * any order. All are parsed first, then their names are looked up, then their
 * types are checked. Returns true and fills `units`, which the caller frees
 * with compiledUnitsFree(). Returns false and leaves `units` empty if any
 * source has an error. One source gives one unit. With more, the units that
 * make the types of every source run first, so an `impl` or a value can use a
 * type of a later source.
 */
bool compileSources(const Source *sources, int count, SourceFileSet *files,
                    bool typecheck, TypeInfo *info, bool checkBroken,
                    CompiledUnits *units);

#endif
