typedef struct {
  char *path;
  char *prefix; // NULL when the file's names are global
} ProjectLib;

typedef struct {
  char *bin;
  char *examples;
  ProjectLib *libs; // NULL when "libs" isn't set
  int libCount;
  bool libsInvalid; // "libs" is set, but an entry isn't a path or a pair
  char *badPrefix;  // a prefix in "libs" that isn't a name
} KirbyProject;
