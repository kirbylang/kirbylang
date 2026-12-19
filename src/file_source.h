#ifndef kirby_file_source_h
#define kirby_file_source_h

#include <stdbool.h>

/**
 * Where files come from: the text of source files and of the project file.
 * `krb` reads the disk (diskFileSource). A language server answers from the
 * editor's open documents first. Tests answer from a list in memory.
 *
 * Call it through fileSourceRead() and fileSourceExists(), which pass `data`
 * for you. Code that needs files takes a `const FileSource *` and never reads
 * the disk itself.
 */
typedef struct {
  // The text of the file, which the caller frees, or NULL if it can't be read
  char *(*read)(void *data, const char *path);
  // True if something exists at the path, even if it can't be read
  bool (*exists)(void *data, const char *path);
  // Passed to both functions. Not used by diskFileSource.
  void *data;
} FileSource;

// Regular files on the disk, found from the current directory
extern const FileSource diskFileSource;

// The text of the file at `path`, which the caller frees, or NULL
char *fileSourceRead(const FileSource *fileSource, const char *path);

// True if something exists at `path`, even if it can't be read
bool fileSourceExists(const FileSource *fileSource, const char *path);

#endif
