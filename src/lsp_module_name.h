#ifndef kirby_lsp_module_name_h
#define kirby_lsp_module_name_h

#include "lsp_selection.h"
#include "modules.h"

/**
 * The module that the word at the byte `offset` of `text` names, such as the
 * `money` of `money::format` or of `use shop::money;`, or NULL. `from` is the
 * module the offset is in. `name` gets where the word is.
 */
const Module *lspModuleNamedAt(const Module *from, const char *text, int offset,
                               LspByteRange *name);

#endif
