#ifndef kirby_lsp_fill_in_h
#define kirby_lsp_fill_in_h

#include "lsp_edit.h"
#include "lsp_selection.h"
#include "type_info.h"

/**
 * Fills in the changes that add an arm for each case that is missing from the
 * innermost match around the selection that has any. Each one stops the
 * program when it runs. False when there is no such match. `prefix` is the
 * prefix of the file, or NULL.
 *
 * A match with no arms does not parse, which hides other errors of the code
 * around it. `standIn` then gets changes that only make it parse, to find them.
 */
bool lspFillInArms(const char *text, const LspSelection *selection,
                   const TypeInfo *info, int fileId, const char *prefix,
                   LspByteEdits *edits, LspByteEdits *standIn);

#endif
