#ifndef kirby_lsp_extract_variable_h
#define kirby_lsp_extract_variable_h

#include "lsp_edit.h"
#include "lsp_selection.h"
#include "type_info.h"

/**
 * Fills in the changes that give the selected expression a name, with a `let`
 * in front of its statement. `prefix` is the prefix of the file, or NULL. False
 * when the expression has no value or its type is not known. `nameAt` gets the
 * offset of the new name in the changed text.
 */
bool lspExtractVariable(const char *text, const LspSelection *selection,
                        const TypeInfo *info, int fileId, const char *prefix,
                        LspByteEdits *edits, int *nameAt);

#endif
