#ifndef kirby_type_info_print_h
#define kirby_type_info_print_h

#include "source_file_set.h"
#include "strbuf.h"
#include "type_info.h"

/**
 * Writes one line for each expression of the file `fileId` that has a type, as
 * `line:column-line:column 'text' expr : type`. Lines and columns start at 0.
 * The text is the source in the range with each newline turned into a space,
 * and the middle left out as `...` when it is over 15 bytes. Lines are sorted
 * by where they start, then by where they end. `source` is the text of the
 * file.
 *
 * A use of a declaration in another file ends with `stdlib:` or the other
 * file's path, then the range there. `files` holds the paths.
 */
void typeInfoPrint(StrBuf *out, const TypeInfo *info, int fileId,
                   const char *source, const SourceFileSet *files);

#endif
