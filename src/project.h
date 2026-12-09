typedef struct {
  char *bin;
  char *examples;
  char **libs; // NULL when "libs" isn't set
  int libCount;
  bool libsInvalid; // "libs" is set, but isn't a list of strings
} KirbyProject;
