#ifndef kirby_lsp_fill_in_h
#define kirby_lsp_fill_in_h

#include "lsp_edit.h"
#include "lsp_selection.h"
#include "modules.h"
#include "type_info.h"

/**
 * Fills in the changes that add an arm for each case that is missing from the
 * innermost match around the selection that has any. Each one stops the
 * program when it runs. False when there is no such match. `module` is the
 * module that the match is in.
 *
 * A match with no arms does not parse, which hides other errors of the code
 * around it. `standIn` then gets changes that only make it parse, to find them.
 */
bool lspFillInArms(const char *text, const LspSelection *selection,
                   const TypeInfo *info, int fileId, const Module *module,
                   LspByteEdits *edits, LspByteEdits *standIn);

/**
 * Fills in the changes that add the missing fields of the struct literal around
 * the selection, in the order they are declared. A field gets the variable with
 * its name when `usesVariables` is set and there is one of its type, which sets
 * `hasVariable`. Otherwise its value stops the program when it runs. False when
 * no field is missing, or one can't be used there.
 */
bool lspFillInFields(const char *text, const LspSelection *selection,
                     const TypeInfo *info, int fileId, const Module *module,
                     bool usesVariables, LspByteEdits *edits,
                     bool *hasVariable);

#endif
