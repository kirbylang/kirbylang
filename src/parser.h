#ifndef kirby_parser_h
#define kirby_parser_h

#include <stdbool.h>

#include "ast.h"
#include "span.h"

/**
 * Parses `source` into a flat array of AST nodes.
 *
 * The caller must call astFreeAll() to free AST arena memory after use.
 *
 * @param source The source code to parse
 * @param fileId The id every span in the result carries
 * @param outCount The number of top-level declarations parsed.
 * @param hadError If any parse error was reported.
 * @param outEnd The span of the EOF token
 */
AstNode **parse(const char *source, int fileId, int *outCount, bool *hadError,
                Span *outEnd);

/**
 * Like parse(), for the standard library's source. Its types can also use
 * the array length placeholders `N` and `M`, as `[T; N]`.
 */
AstNode **parseStdlib(const char *source, int fileId, int *outCount,
                      bool *hadError, Span *outEnd);

/**
 * Parses `source` as a single type, such as `fun ([T]) => i64`.
 *
 * Returns NULL if the text isn't exactly one type. Its spans have file id 0,
 * since the text isn't a file. The caller must call
 * astFreeAll() to free AST arena memory after use.
 */
AstNode *parseTypeText(const char *source, bool *hadError);

#endif
