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
  // Passed to every function. Not used by diskFileSource.
  void *data;
  // The names of what is directly in the folder, in no order, as an array for
  // fileListFree(). NULL when the source can't list
  char **(*list)(void *data, const char *folder, int *count);
} FileSource;

// Regular files on the disk, found from the current directory
extern const FileSource diskFileSource;

// The text of the file at `path`, which the caller frees, or NULL
char *fileSourceRead(const FileSource *fileSource, const char *path);

// True if something exists at `path`, even if it can't be read
bool fileSourceExists(const FileSource *fileSource, const char *path);

// The names in `folder`, and their number in `count`. A folder that can't be
// read gives none. Free with fileListFree()
char **fileSourceList(const FileSource *fileSource, const char *folder,
                      int *count);

// Adds a copy of `name` to a list made by fileSourceList(), unless it is there
char **fileListAdd(char **names, int *count, const char *name);

void fileListFree(char **names, int count);

/**
 * `path` without "." folders, doubled slashes or ".." steps that can be taken
 * out, which the caller frees. The disk is not looked at, so it works for a
 * file that is not saved yet.
 */
char *filePathTidied(const char *path);

#endif
