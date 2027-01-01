#ifndef kirby_lsp_names_h
#define kirby_lsp_names_h

#include <stdbool.h>

#include "lsp_selection.h"
#include "modules.h"
#include "type_info.h"

// Whether `name` can name a declaration, which a keyword, `Self` and `_` can't
bool lspIsIdentifier(const char *name);

// The name as a string, which the caller frees
char *lspCopyName(InternedName name);

// Whether a declaration of the kind is used where a value is
bool lspIsValue(DefKind kind);

// Whether a declaration of the kind is used where a type or a trait is
bool lspIsType(DefKind kind);

// The declaration that the names pass made `decl`, or NULL. `decl` can be NULL.
const InfoDef *lspDefOf(const TypeInfo *info, const Decl *decl);

/**
 * The declaration that `name` means at the byte `offset` of the file `fileId`,
 * or NULL. `module` is the module the offset is in. `name` can be a path such
 * as `money::format`. Only a kind that `fits` is looked at.
 */
const InfoDef *lspFindName(const TypeInfo *info, int fileId,
                           const Module *module, int offset, const char *name,
                           bool (*fits)(DefKind kind));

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
 * `name`, or `name2` and up when it is taken. A name is taken by what
 * it means in `module`, or by a declaration between the bytes `start` and `end`
 * of the file `fileId`, even one further down: a function can't declare a name
 * twice. The caller frees the result.
 */
char *lspFreeName(const TypeInfo *info, int fileId, const Module *module,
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
