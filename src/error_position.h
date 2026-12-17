#ifndef kirby_error_position_h
#define kirby_error_position_h

#include "strbuf.h"

/**
 * Appends `[path:line:column]`, as errors show it. `line` and `column` start at
 * 0 and are shown starting at 1. NO_LINE and NO_COLUMN are left out, and so is
 * the column of an unknown line. A NULL `path` shows as `<unknown>`.
 */
void appendErrorPosition(StrBuf *out, const char *path, int line, int column);

// Writes the same to stderr
void printErrorPosition(const char *path, int line, int column);

// Names the source that compile errors are about. The name is copied.
void errorSetSourceName(const char *name);

// The name last set, or NULL
const char *errorSourceName(void);

#endif
