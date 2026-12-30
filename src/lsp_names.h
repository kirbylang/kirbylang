#ifndef kirby_lsp_names_h
#define kirby_lsp_names_h

#include <stdbool.h>

#include "lsp_selection.h"
#include "type_info.h"

// Whether `name` can name a declaration, which a keyword, `Self` and `_` can't
bool lspIsIdentifier(const char *name);

/**
 * What `def` is called in a file with the prefix `prefix`, which can be NULL. A
 * library's own names are written there without its prefix. The result is not
 * null terminated: `length` gets its length.
 */
const char *lspNameInFile(const char *prefix, const InfoDef *def, int *length);

// The type of the expression at `span` of the file `fileId`, or NULL
Type *lspTypeOfExpression(const TypeInfo *info, int fileId, Span span);

// The type that the name at `span` of the file `fileId` refers to, or NULL
Type *lspTypeNamedAt(const TypeInfo *info, int fileId, Span span);

/**
 * The declaration of parameter `index` of the function at position `function`
 * of `info->defs`, counting without `self`, or NULL.
 */
const InfoDef *lspParamOf(const TypeInfo *info, int function, int index);

/**
 * `name`, or `name2` and up when it is taken. A name is taken by a declaration
 * at the top level or between the bytes `start` and `end` of the file `fileId`,
 * even one further down: a function can't declare a name twice. `prefix` is as
 * for lspNameInFile(). The caller frees the result.
 */
char *lspFreeName(const TypeInfo *info, int fileId, const char *prefix,
                  int start, int end, const char *name);

// Whether the declaration at position `def` of `info->defs` is at the top level
bool lspIsTopLevel(const TypeInfo *info, int def);

/**
 * A name for a variable that holds the selected expression, which has the type
 * `type`: that of the parameter it is given to, of what it calls, of its type
 * or of the field it reads. `value` when none of these is a name. The caller
 * frees the result.
 */
char *lspNameFor(const char *text, const LspSelection *selection,
                 const TypeInfo *info, int fileId, const Type *type);

#endif
