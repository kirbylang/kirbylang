#ifndef kirby_lsp_type_text_h
#define kirby_lsp_type_text_h

#include "strbuf.h"
#include "type_info.h"

// Adds how a declaration reads: its kind, then its name and type, such as
// `field price: i64` or `struct Tea`
void lspAppendDeclaration(StrBuf *out, const TypeInfo *info,
                          const InfoDef *def);

// Shows each type in `text` that was never worked out as `_`
void lspHideUnknownTypes(StrBuf *text);

#endif
