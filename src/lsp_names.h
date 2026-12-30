#ifndef kirby_lsp_names_h
#define kirby_lsp_names_h

#include <stdbool.h>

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

/**
 * The declaration of parameter `index` of the function at position `function`
 * of `info->defs`, counting without `self`, or NULL.
 */
const InfoDef *lspParamOf(const TypeInfo *info, int function, int index);

#endif
