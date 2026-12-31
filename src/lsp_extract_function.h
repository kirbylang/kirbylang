#ifndef kirby_lsp_extract_function_h
#define kirby_lsp_extract_function_h

#include "lsp_edit.h"
#include "lsp_selection.h"
#include "modules.h"
#include "type_info.h"

/**
 * Fills in the changes that move the selected statements to a new function,
 * written after the declaration they are in, and call it. In an `impl` it is a
 * private method, which for a trait's goes in a new `impl` of the type.
 * `module` and `nameAt` are as for lspExtractVariable(). False when they can't
 * run in another function, as with a `return` on only some of their paths.
 */
bool lspExtractFunction(const char *text, const LspSelection *selection,
                        const TypeInfo *info, int fileId, const Module *module,
                        LspByteEdits *edits, int *nameAt);

#endif
