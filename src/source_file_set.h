#ifndef kirby_file_set_h
#define kirby_file_set_h

/**
 * One kirby source file passed to compileSource. Used to keep track of unique
 * file ids
 */
typedef struct {
  char *name;
  // The path of the module that it is, such as `shop::cart`, or NULL
  char *module;
} SourceFile;

/**
 * The source files of one run. A file's id is its position in the set, and a
 * span's `fileId` is that id. Ids are unique for the whole run, so the stdlib
 * and the program never share one, and a name added twice gets two ids.
 *
 * The caller creates the set and passes it to every compileSource call of the
 * run.
 */
typedef struct {
  SourceFile *files;
  int count;
  int capacity;
} SourceFileSet;

void fileSetInit(SourceFileSet *set);

// Adds a file with a copy of `name` and returns its id
int fileSetAdd(SourceFileSet *set, const char *name);

// Records a copy of the path of the module that the file `id` is, or NULL.
void fileSetSetModule(SourceFileSet *set, int id, const char *module);

// The file for `id`, or NULL if there is none. Valid until the next add.
const SourceFile *fileSetGet(const SourceFileSet *set, int id);

void fileSetFree(SourceFileSet *set);

#endif
