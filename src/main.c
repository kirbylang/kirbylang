#include "../lib/toml-c/toml-c.h"
#include "error_position.h"
#include <getopt.h>
#include <readline/history.h>
#include <readline/readline.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "common.h"
#include "compiler.h"
#include "debug.h"
#include "lexer.h"
#include "lsp.h"
#include "namespaces.h"
#include "packaged_program.h"
#include "parser.h"
#include "project.h"
#include "resolved_impl_targets.h"
#include "stdlib_source.h"
#include "strbuf.h"
#include "token_stream.h"
#include "top_level.h"
#include "typecheck.h"
#include "unit_bytes.h"
#include "version.h"
#include "vm.h"

#define STDLIB_SOURCE_NAME "stdlib/stdlib.krb"

/* What a piece of source is. An entry file is the program `krb run` starts, a
 * library file is loaded for what it declares, the standard library is the
 * library file that declares the builtin traits, and a snippet is code from
 * the REPL or `krb exec`. */
typedef enum {
  SOURCE_ENTRY_FILE,
  SOURCE_LIBRARY_FILE,
  SOURCE_STDLIB,
  SOURCE_SNIPPET
} SourceKind;

static void repl(void);
static char *readFile(const char *path);
static CompiledUnit *compileSource(const char *source, SourceKind kind,
                                   const char *sourceName, const char *prefix,
                                   bool typecheck);
static void runFile(const char *path);
static void loadFile(const char *source);
static char *readFileNoExit(const char *path);
static void runCode(const char *source, bool disassembleCode);
static void compileFile(const char *path, SourceKind kind);
static void compileCode(const char *source, SourceKind kind,
                        const char *sourceName);

char *doc = ""
            "bin = \"bin/main.krb\"\n";

const char *help_message =
    "Usage: krb [-h] [-v] <command> [args]\n"
    "\n"
    "Commands:\n"
    "\n"
    "  init                   Initialize a new Kirby project in the current "
    "directory\n"
    "  run [-p] [path] [args...]\n"
    "                         Run a file. Without a path, runs the \"bin\" "
    "file\n"
    "                         from kirby.project.toml. Extra args are passed\n"
    "                         to the script. -p (--project) loads the\n"
    "                         project's libs for any file\n"
    "  example <name> [args...]\n"
    "                         Run <name>.krb from the project's examples\n"
    "                         directory (\"examples\" in kirby.project.toml,\n"
    "                         defaults to \"examples\")\n"
    "  config                 Print config in 'kirby.project.toml'\n"
    "  config [key]           Print config by key\n"
    "                         Supported: bin, examples, libs\n"
    "  repl                   Start the interactive REPL\n"
    "  exec <source>          Run source code given as a string\n"
    "  compile [-p] <path>    Compile a file without running it\n"
    "  build [-p] <path> -o <output> [--runtime <path>]\n"
    "                         Build a file into an executable that runs it.\n"
    "                         The runtime is krb-runtime next to krb, unless\n"
    "                         --runtime says otherwise\n"
    "  lex <path>             Print the tokens of a file\n"
    "  parse <path>           Print the AST of a file\n"
    "  docs                   Open the documentation in a browser\n"
    "  lsp [--stdio]          Run the language server for editors\n"
    "\n"
    "Examples:\n"
    "\n"
    "krb --help                        # -h is the short option\n"
    "krb --version                     # -v is the short option\n"
    "krb init                          # initialize a new Kirby project\n"
    "krb run path/to/file.krb          # runs the file\n"
    "krb run -p tests/one.krb          # runs the file with the project's "
    "libs\n"
    "krb run                           # runs the project's \"bin\" file\n"
    "krb run -- arg1 arg2              # passes args to the project's \"bin\"\n"
    "krb example hello                 # runs examples/hello.krb\n"
    "krb docs                          # Open the Kirby docs\n"
    "krb config                        # print kirby.project.toml\n"
    "krb config bin                    # print 'bin' kirby.project.toml\n"
    "krb config examples               # print 'examples' kirby.project.toml\n"
    "krb config libs                   # print 'libs' kirby.project.toml\n"
    "krb repl\n"
    "krb compile path/to/file.krb\n"
    "krb build path/to/file.krb -o app # builds ./app, which runs the file\n"
    "krb parse path/to/file.krb\n"
    "krb exec '@println(\"Hello World\");'\n"
    "";

const char *short_options = "hv";
static struct option long_options[] = {{"help", no_argument, 0, 'h'},
                                       {"version", no_argument, 0, 'v'},
                                       {0, 0, 0, 0}};

typedef int (*CommandFn)(int argc, char *argv[]);

typedef struct {
  const char *name;
  CommandFn fn;
} Command;

static int usageError(void) {
  fprintf(stderr, "kirby %s\n\n", KIRBY_VERSION);
  fprintf(stderr, "%s", help_message);
  return 64;
}

/* Reads one entry of "libs": a path, or a [prefix, path] pair. */
static bool readLib(const toml_array_t *array, int i, KirbyProject *project) {
  ProjectLib lib = {0};
  toml_array_t *pair = toml_array_array(array, i);

  if (pair == NULL) {
    toml_value_t path = toml_array_string(array, i);

    if (!path.ok)
      return false;

    lib.path = path.u.s;
  } else {
    if (toml_array_len(pair) != 2)
      return false;

    toml_value_t prefix = toml_array_string(pair, 0);
    toml_value_t path = toml_array_string(pair, 1);
    lib.prefix = prefix.ok ? prefix.u.s : NULL;
    lib.path = path.ok ? path.u.s : NULL;
  }

  // Added even when incomplete, so freeProject() frees its strings
  project->libs[project->libCount++] = lib;
  return lib.path != NULL && (pair == NULL || lib.prefix != NULL);
}

/* Reads the "libs" list of a project. */
static void readLibs(const toml_table_t *table, KirbyProject *project) {
  toml_array_t *array = toml_table_array(table, "libs");

  if (array == NULL) {
    project->libsInvalid = toml_table_unparsed(table, "libs") != NULL ||
                           toml_table_table(table, "libs") != NULL;
    return;
  }

  int length = toml_array_len(array);
  // One extra, so an empty list isn't NULL
  project->libs = malloc(sizeof(ProjectLib) * (size_t)(length + 1));

  if (project->libs == NULL) {
    fprintf(stderr, "Not enough memory to read \"libs\".\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; i < length; i++) {
    if (!readLib(array, i, project)) {
      project->libsInvalid = true;
      return;
    }

    char *prefix = project->libs[i].prefix;

    if (prefix != NULL && !namespacesIsValidPrefix(prefix)) {
      project->badPrefix = prefix;
      return;
    }
  }
}

/* Reports what is wrong with "libs", if anything. */
static bool checkLibs(const KirbyProject *project) {
  if (project->libsInvalid) {
    fprintf(stderr, "\"libs\" in kirby.project.toml must be a list of paths or "
                    "[prefix, path] pairs, such as libs = [\"src/lib.krb\", "
                    "[\"logger\", \"src/logger.krb\"]].\n");
    return false;
  }

  if (project->badPrefix != NULL) {
    fprintf(stderr,
            "\"%s\" in \"libs\" isn't a valid prefix. A prefix is a name, or "
            "names joined by \"::\", such as \"app::logger\".\n",
            project->badPrefix);
    return false;
  }

  return true;
}

/* Reads kirby.project.toml from the current directory, if present, and exits if
 * it isn't valid TOML. The caller frees the result with freeProject(). */
static KirbyProject loadProject(void) {
  KirbyProject krb_project = {0};

  char errbuf[200];

  char *tomlsource = readFileNoExit("kirby.project.toml");

  if (tomlsource != NULL) {
    toml_table_t *project = toml_parse(tomlsource, errbuf, sizeof(errbuf));

    free(tomlsource);

    if (project == NULL) {
      // The parser says "internal error" for a missing ',' or ']', and adds the
      // path of its own source
      const char *reason = strncmp(errbuf, "internal error", 14) == 0
                               ? "syntax error, such as a missing ',' or ']'"
                               : errbuf;

      fprintf(stderr, "Could not read kirby.project.toml: %s\n", reason);
      exit(EXIT_CODE_COMPILER_ERR);
    }

    toml_value_t bin_value = toml_table_string(project, "bin");

    if (bin_value.ok) {
      krb_project.bin = bin_value.u.s;
    }

    toml_value_t examples_value = toml_table_string(project, "examples");

    if (examples_value.ok) {
      krb_project.examples = examples_value.u.s;
    }

    readLibs(project, &krb_project);

    toml_free(project);
  }

  return krb_project;
}

static void freeProject(KirbyProject *project) {
  free(project->bin);
  free(project->examples);

  for (int i = 0; i < project->libCount; i++) {
    free(project->libs[i].path);
    free(project->libs[i].prefix);
  }

  free(project->libs);
  *project = (KirbyProject){0};
}

/* The arguments a script sees: the program first, then its own arguments from
 * argv[first] on. The command that started it, such as "krb run", is left out.
 * The caller frees the list. */
static char **scriptArgv(char *program, int argc, char *argv[], int first,
                         int *scriptArgc) {
  int own = argc > first ? argc - first : 0;
  char **list = malloc(sizeof(char *) * (size_t)(own + 2));

  if (list == NULL) {
    fprintf(stderr, "Not enough memory to run \"%s\".\n", program);
    exit(EXIT_CODE_OS_ERR);
  }

  list[0] = program;

  for (int i = 0; i < own; i++) {
    list[i + 1] = argv[first + i];
  }

  list[own + 1] = NULL;
  *scriptArgc = own + 1;
  return list;
}

/* Starts the VM and type checker, then loads the standard library. */
static void sessionBegin(int argc, char *argv[]) {
  initVM(argc, argv);
  typchkSessionBegin();
  loadFile(KIRBY_STDLIB);
}

static void sessionEnd(void) {
  compilerSessionEnd();
  typchkSessionEnd();
  namespacesEnd();
  freeVM();
}

/* True if both paths name the same existing file or folder. */
static bool isSameFile(const char *a, const char *b) {
  struct stat first;
  struct stat second;

  return stat(a, &first) == 0 && stat(b, &second) == 0 &&
         first.st_dev == second.st_dev && first.st_ino == second.st_ino;
}

/* True if path is a .krb file directly inside folder. */
static bool isKirbyFileIn(const char *path, const char *folder) {
  size_t length = strlen(path);

  if (length < 4 || strcmp(path + length - 4, ".krb") != 0)
    return false;

  // The folder part of path, or "." when it has none
  const char *slash = strrchr(path, '/');
  const char *start = slash == NULL ? "." : path;
  size_t parentLength = slash == NULL ? 1 : (size_t)(slash - path) + 1;
  char *parent = malloc(parentLength + 1);

  if (parent == NULL) {
    fprintf(stderr, "Not enough memory to run \"%s\".\n", path);
    exit(EXIT_CODE_OS_ERR);
  }

  memcpy(parent, start, parentLength);
  parent[parentLength] = '\0';

  bool inFolder = isSameFile(parent, folder);
  free(parent);
  return inFolder;
}

/* True if path is the project's "bin" file or one of its examples. */
static bool isProjectProgram(const KirbyProject *project, const char *path) {
  const char *bin = project->bin != NULL ? project->bin : "bin/main.krb";
  const char *examples =
      project->examples != NULL ? project->examples : "examples";

  return isSameFile(path, bin) || isKirbyFileIn(path, examples);
}

/* The compiled libraries of a project, in the order they load. */
typedef struct {
  CompiledUnit **units;
  int count;
  KirbyProject project; // the registered prefixes point into it
} ProjectLibs;

/* Compiles one library file. Exits when it has errors. */
static CompiledUnit *compileLib(const char *path, const char *prefix) {
  char *source = readFile(path);
  CompiledUnit *unit = compileSource(source, SOURCE_LIBRARY_FILE, path, prefix,
                                     /*typecheck=*/true);
  free(source);

  if (unit == NULL) {
    fprintf(stderr, "Could not load \"%s\".\n", path);
    exit(EXIT_CODE_COMPILER_ERR);
  }

  return unit;
}

/* Records what a library declares. Exits when it can't be parsed. */
static void expectLib(const char *path, const char *prefix) {
  char *source = readFile(path);
  int count = 0;
  bool hadError = false;
  Span end = {0};
  errorSetSourceName(path);
  AstNode **ast = parse(source, &count, &hadError, &end);

  if (hadError) {
    fprintf(stderr, "Could not load \"%s\".\n", path);
    exit(EXIT_CODE_COMPILER_ERR);
  }

  namespacesExpect(ast, count, prefix);
  astFreeAll();
  free(ast);
  free(source);
}

/* True for the option that loads the project's libraries for any file. */
static bool isProjectOption(const char *arg) {
  return strcmp(arg, "-p") == 0 || strcmp(arg, "--project") == 0;
}

/* Compiles the libraries for the program at path, after the standard library,
 * and registers their prefixes for the program. They are the files in "libs",
 * or src/lib.krb if there is one when "libs" isn't set. Exits on any problem.
 * Only the project's "bin" file and its examples get them, unless forced is
 * true, which also makes a missing kirby.project.toml an error.
 * The caller frees the list, and calls namespacesEnd() after the program. */
static ProjectLibs compileProjectLibs(const char *path, bool forced) {
  ProjectLibs libs = {0};

  if (access("kirby.project.toml", F_OK) != 0) {
    if (forced) {
      fprintf(stderr, "Could not open \"kirby.project.toml\". -p loads the "
                      "libs of a project, so run krb from the folder that "
                      "holds it.\n");
      exit(EXIT_CODE_OS_ERR);
    }

    return libs;
  }

  KirbyProject project = loadProject();

  if (!forced && !isProjectProgram(&project, path)) {
    freeProject(&project);
    return libs;
  }

  if (!checkLibs(&project))
    exit(EXIT_CODE_COMPILER_ERR);

  ProjectLib defaultLib = {.path = "src/lib.krb"};
  ProjectLib *entries = project.libs;
  int count = project.libCount;

  if (entries == NULL && access(defaultLib.path, F_OK) == 0) {
    entries = &defaultLib;
    count = 1;
  }

  // All of them first, so any file can name any prefix
  for (int i = 0; i < count; i++) {
    if (entries[i].prefix != NULL)
      namespacesAdd(entries[i].prefix);
  }

  for (int i = 0; i < count; i++) {
    struct stat info;

    if (stat(entries[i].path, &info) != 0 || !S_ISREG(info.st_mode)) {
      fprintf(stderr, "Could not open \"%s\", listed in \"libs\".\n",
              entries[i].path);
      exit(EXIT_CODE_OS_ERR);
    }

    // A lone library without a prefix has no later file to check against
    if (entries[i].prefix != NULL || count > 1)
      expectLib(entries[i].path, entries[i].prefix);
  }

  libs.units = malloc(sizeof(CompiledUnit *) * (size_t)(count + 1));

  if (libs.units == NULL) {
    fprintf(stderr, "Not enough memory to load the project's libraries.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  for (int i = 0; i < count; i++) {
    libs.units[libs.count++] = compileLib(entries[i].path, entries[i].prefix);
  }

  libs.project = project;
  return libs;
}

/* Frees what compileProjectLibs() keeps while the program is compiled. */
static void endProjectLibs(ProjectLibs *libs) {
  namespacesEnd();

  freeProject(&libs->project);
  free(libs->units);
  *libs = (ProjectLibs){0};
}

/* Runs the file at path with the standard library loaded, and the project's
 * libraries if the file is one of the project's programs, or if withLibs is
 * true. The script's own arguments are argv[scriptStart] on. */
static void runProgram(int argc, char *argv[], const char *path,
                       int scriptStart, bool withLibs) {
  int scriptArgc;
  char **args = scriptArgv((char *)path, argc, argv, scriptStart, &scriptArgc);

  sessionBegin(scriptArgc, args);

  ProjectLibs libs = compileProjectLibs(path, withLibs);

  for (int i = 0; i < libs.count; i++) {
    if (interpret(libs.units[i], true) == INTERPRET_RUNTIME_ERROR)
      exit(EXIT_CODE_RUNTIME_ERR);
  }

  runFile(path);
  endProjectLibs(&libs);
  sessionEnd();
  free(args);
}

/* krb init */
static int cmdInit(int argc, char *argv[]) {
  (void)argc;
  (void)argv;

  FILE *fp = fopen("kirby.project.toml", "wx");

  if (fp == NULL) {
    fprintf(stderr, "Error: Project already initialized\n");
  } else {
    fprintf(fp, "# bin = \"bin/main.krb\"\n");
    fprintf(fp, "# examples = \"examples\"\n");
    fprintf(fp, "# libs = [\"src/lib.krb\"]\n");
    fclose(fp);

    fprintf(stderr, "Initialized new Kirby project!\n");
  }

  return 0;
}

/* krb run [-p] [path] [args...]
 * With no path, or "--" in place of the path, the project's "bin" file runs.
 * -p loads the project's libraries whichever file runs. It is only read before
 * the path, so the script keeps every argument after it. */
static int cmdRun(int argc, char *argv[]) {
  KirbyProject project = {0};
  char *file = NULL;
  int pathIndex = 2;
  bool withLibs = false;

  if (pathIndex < argc && isProjectOption(argv[pathIndex])) {
    withLibs = true;
    pathIndex++;
  }

  if (pathIndex < argc && strcmp(argv[pathIndex], "--") != 0) {
    file = argv[pathIndex];
  } else {
    project = loadProject();
    file = project.bin;
  }

  if (file == NULL) {
    fprintf(stderr, "No file was passed\n");
    exit(1);
  }

  runProgram(argc, argv, file, pathIndex + 1, withLibs);
  freeProject(&project);
  return 0;
}

/* krb docs */
static int cmdDocs(int argc, char *argv[]) {
  (void)argc;
  (void)argv;
  char *url = "https://kirbylang.github.io/kirbylang/";

  char cmd[512];

#if defined(_WIN32) || defined(_WIN64)
  // Windows: use start command
  snprintf(cmd, sizeof(cmd), "start \"\" \"%s\"", url);
#elif defined(__APPLE__)
  // macOS
  snprintf(cmd, sizeof(cmd), "open \"%s\"", url);
#else
  // Linux
  snprintf(cmd, sizeof(cmd), "xdg-open \"%s\" >/dev/null 2>&1 &", url);
#endif

  if (system(cmd) != 0)
    fprintf(stderr, "Could not open a browser. The docs are at %s\n", url);

  return 0;
}

/* krb example <name> [args...]
 * Runs <examples>/<name>.krb. <examples> is the "examples" field of
 * kirby.project.toml, or "examples" when not set. */
static int cmdExample(int argc, char *argv[]) {
  if (argc < 3)
    return usageError();

  KirbyProject project = loadProject();
  const char *dir = project.examples != NULL ? project.examples : "examples";
  const char *name = argv[2];

  size_t length = strlen(dir) + strlen("/") + strlen(name) + strlen(".krb") + 1;
  char *file = malloc(length);

  if (file == NULL) {
    fprintf(stderr, "Not enough memory to run example \"%s\".\n", name);
    exit(EXIT_CODE_OS_ERR);
  }

  snprintf(file, length, "%s/%s.krb", dir, name);

  runProgram(argc, argv, file, 3, /*withLibs=*/false);
  free(file);
  freeProject(&project);
  return 0;
}

/* krb repl
 * Takes no arguments, so the REPL sees only itself. */
static int cmdRepl(int argc, char *argv[]) {
  int scriptArgc;
  char **args = scriptArgv("repl", argc, argv, argc, &scriptArgc);

  sessionBegin(scriptArgc, args);
  repl();
  sessionEnd();
  free(args);
  return 0;
}

/* krb exec <source> [args...] */
static int cmdExec(int argc, char *argv[]) {
  if (argc < 3)
    return usageError();

  int scriptArgc;
  char **args = scriptArgv("exec", argc, argv, 3, &scriptArgc);

  sessionBegin(scriptArgc, args);
  runCode(argv[2], /*disassembleCode=*/true);
  sessionEnd();
  free(args);
  return 0;
}

/* krb compile [-p] <path> */
static int cmdCompile(int argc, char *argv[]) {
  int pathIndex = 2;
  bool withLibs = false;

  if (pathIndex < argc && isProjectOption(argv[pathIndex])) {
    withLibs = true;
    pathIndex++;
  }

  if (pathIndex >= argc)
    return usageError();

  const char *path = argv[pathIndex];

  typchkSessionBegin();
  compileCode(KIRBY_STDLIB, SOURCE_STDLIB, STDLIB_SOURCE_NAME);

  ProjectLibs libs = compileProjectLibs(path, withLibs);

  for (int i = 0; i < libs.count; i++) {
    freeCompiledUnit(libs.units[i]);
    free(libs.units[i]);
  }

  compileFile(path, SOURCE_LIBRARY_FILE);
  endProjectLibs(&libs);
  compilerSessionEnd();
  typchkSessionEnd();
  fprintf(stderr, "Compiled!\n");
  return 0;
}

/* The runtime that `krb build` uses when --runtime is not given: krb-runtime in
 * the folder krb runs from. */
static char *defaultRuntimePath(void) {
  char *self = packagedSelfPath();

  if (self == NULL) {
    fprintf(stderr, "Could not find where krb is. Use --runtime <path> to say "
                    "where krb-runtime is.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  const char *name = "krb-runtime";
  char *slash = strrchr(self, '/');
  size_t folderLength = slash == NULL ? 0 : (size_t)(slash - self) + 1;
  char *path = malloc(folderLength + strlen(name) + 1);

  if (path == NULL) {
    fprintf(stderr, "Not enough memory to build.\n");
    exit(EXIT_CODE_OS_ERR);
  }

  memcpy(path, self, folderLength);
  strcpy(path + folderLength, name);
  free(self);
  return path;
}

/* krb build [-p] <path> -o <output> [--runtime <path>]
 * Compiles the file, the standard library and any project libraries, and
 * attaches them to a copy of the runtime. Running <output> then does what `krb
 * run [-p] <path>` does. */
static int cmdBuild(int argc, char *argv[]) {
  const char *path = NULL;
  const char *output = NULL;
  const char *runtime = NULL;
  bool withLibs = false;

  for (int i = 2; i < argc; i++) {
    if (strcmp(argv[i], "-o") == 0 && i + 1 < argc) {
      output = argv[++i];
    } else if (strcmp(argv[i], "--runtime") == 0 && i + 1 < argc) {
      runtime = argv[++i];
    } else if (isProjectOption(argv[i])) {
      withLibs = true;
    } else if (path == NULL && argv[i][0] != '-') {
      path = argv[i];
    } else {
      return usageError();
    }
  }

  if (path == NULL || output == NULL)
    return usageError();

  char *source = readFile(path);

  typchkSessionBegin();

  CompiledUnit *stdlib =
      compileSource(KIRBY_STDLIB, SOURCE_STDLIB, STDLIB_SOURCE_NAME, NULL,
                    /*typecheck=*/true);

  if (stdlib == NULL)
    exit(EXIT_CODE_COMPILER_ERR);

  ProjectLibs libs = compileProjectLibs(path, withLibs);
  CompiledUnit *program =
      compileSource(source, SOURCE_ENTRY_FILE, path, NULL, /*typecheck=*/true);
  free(source);

  if (program == NULL)
    exit(EXIT_CODE_COMPILER_ERR);

  StrBuf payload;
  sb_init(&payload);
  packagedAddUnit(&payload, stdlib);

  for (int i = 0; i < libs.count; i++) {
    packagedAddUnit(&payload, libs.units[i]);
    freeCompiledUnit(libs.units[i]);
    free(libs.units[i]);
  }

  endProjectLibs(&libs);
  packagedAddUnit(&payload, program);

  freeCompiledUnit(stdlib);
  free(stdlib);
  freeCompiledUnit(program);
  free(program);

  compilerSessionEnd();
  typchkSessionEnd();

  char *runtimePath = runtime != NULL ? NULL : defaultRuntimePath();
  char error[512];
  bool written = packagedWrite(runtimePath != NULL ? runtimePath : runtime,
                               output, &payload, error, sizeof error);

  sb_free(&payload);
  free(runtimePath);

  if (!written) {
    fprintf(stderr, "Could not build \"%s\": %s.\n", path, error);
    exit(EXIT_CODE_OS_ERR);
  }

  fprintf(stderr, "Built %s\n", output);
  return 0;
}

/* krb lex <path> */
static int cmdLex(int argc, char *argv[]) {
  if (argc < 3)
    return usageError();

  char *source = readFile(argv[2]);
  TokenStream tokens = lex(source);

  for (int i = 0; i < tokens.count; i++) {
    Token token = tsAdvance(&tokens);

    printf("%s\n", tokenTypeToString(token.type));
  }

  tsFree(&tokens);
  free(source);
  return 0;
}

/* krb parse <path> */
static int cmdParse(int argc, char *argv[]) {
  if (argc < 3)
    return usageError();

  int outCount = 0;
  bool hadError = false;
  Span end = {0};

  char *source = readFile(argv[2]);
  errorSetSourceName(argv[2]);
  AstNode **ast = parse(source, &outCount, &hadError, &end);

  for (int i = 0; i < outCount; i++) {
    StrBuf ast_node_sb;
    sb_init(&ast_node_sb);

    print_ast(&ast_node_sb, ast[i]);
    printf("%s\n", ast_node_sb.data);

    sb_free(&ast_node_sb);
  }

  astFreeAll();
  free(ast);
  free(source);
  return 0;
}

/* krb config */
static int cmdConfig(int argc, char *argv[]) {
  FILE *fp = fopen("kirby.project.toml", "r");
  int exitCode = 0;

  if (fp == NULL) {
    fprintf(stderr,
            "Error: kirby.project.toml not found. Try running `krb init`.\n");
  } else {
    switch (argc) {
    case 3: {
      char *arg = argv[2];
      KirbyProject krb_project = loadProject();

      if (strcmp(arg, "bin") == 0) {
        if (krb_project.bin == NULL) {
          fprintf(stderr,
                  "The project bin is undefined in the config. "
                  "Update 'kirby.project.toml' with 'bin=\"bin/main.krb\"'.\n");
        } else {
          printf("%s\n", krb_project.bin);
        }
      }

      if (strcmp(arg, "examples") == 0) {
        if (krb_project.examples == NULL) {
          fprintf(
              stderr,
              "The examples directory is missing from the config. "
              "Update 'kirby.project.toml' with 'examples=\"examples\"'.\n");
        } else {
          printf("%s\n", krb_project.examples);
        }
      }

      if (strcmp(arg, "libs") == 0) {
        if (!checkLibs(&krb_project)) {
          exitCode = EXIT_CODE_COMPILER_ERR;
        } else if (krb_project.libs == NULL) {
          fprintf(stderr, "The libs list is missing from the config. Update "
                          "'kirby.project.toml' with "
                          "'libs=[\"src/lib.krb\"]'.\n");
        } else {
          for (int i = 0; i < krb_project.libCount; i++) {
            const ProjectLib *lib = &krb_project.libs[i];

            if (lib->prefix != NULL)
              printf("%s ", lib->prefix);

            printf("%s\n", lib->path);
          }
        }
      }

      freeProject(&krb_project);
      break;
    }

    default: {
      // Print the `kirby.config.toml` file

      char buf[4096];
      size_t n;

      while ((n = fread(buf, 1, sizeof buf, fp)) > 0) {
        fwrite(buf, 1, n, stdout);
      }
      break;
    }
    }

    fclose(fp);
  }

  return exitCode;
}

/* krb lsp
 * Editors may pass --stdio, which is the only way the server talks. */
static int cmdLsp(int argc, char *argv[]) {
  if (argc > 3 || (argc == 3 && strcmp(argv[2], "--stdio") != 0))
    return usageError();

  return lspServe();
}

static const Command commands[] = {
    {"init", cmdInit},     {"run", cmdRun},   {"example", cmdExample},
    {"repl", cmdRepl},     {"exec", cmdExec}, {"compile", cmdCompile},
    {"build", cmdBuild},   {"lex", cmdLex},   {"parse", cmdParse},
    {"config", cmdConfig}, {"docs", cmdDocs}, {"lsp", cmdLsp}};

static const Command *findCommand(const char *name) {
  size_t count = sizeof(commands) / sizeof(commands[0]);

  for (size_t i = 0; i < count; i++) {
    if (strcmp(commands[i].name, name) == 0)
      return &commands[i];
  }

  return NULL;
}

int main(int argc, char *argv[]) {
  /* A first argument without a leading '-' is a command name. Commands are
   * matched before getopt runs so that getopt never reorders or consumes
   * the script's own arguments. */
  if (argc >= 2 && argv[1][0] != '-') {
    const Command *command = findCommand(argv[1]);

    if (command == NULL) {
      fprintf(stderr, "Unknown command \"%s\".\n\n", argv[1]);
      return usageError();
    }

    return command->fn(argc, argv);
  }

  int opt;
  int long_index = 0;

  while ((opt = getopt_long(argc, argv, short_options, long_options,
                            &long_index)) != -1) {
    switch (opt) {
    case 'h':
      fprintf(stderr, "kirby %s\n\n", KIRBY_VERSION);
      fprintf(stderr, "%s\n", help_message);
      return 0;
    case 'v':
      printf("%s\n", KIRBY_VERSION);
      return 0;
    }
  }

  return usageError();
}

// A line from the terminal, with editing and history. When input comes from a
// pipe or file there is nothing to edit, so the prompt and the line are written
// as they are, which keeps the output the same wherever it is run.
static char *readRepl(bool interactive) {
  if (interactive)
    return readline("> ");

  char *line = NULL;
  size_t capacity = 0;
  ssize_t length = getline(&line, &capacity, stdin);

  if (length < 0) {
    printf("> ");
    free(line);
    return NULL;
  }

  if (length > 0 && line[length - 1] == '\n')
    line[--length] = '\0';

  printf("> %s\n", line);
  return line;
}

static void repl(void) {
  bool interactive = isatty(STDIN_FILENO) && isatty(STDOUT_FILENO);

  fprintf(stderr, "============================================================"
                  "====================\n");
  fprintf(stderr, "kirby %74s\n", KIRBY_VERSION);
  fprintf(stderr, "============================================================"
                  "====================\n\n");
  fprintf(stderr,
          "Enter some code or type 'help' for help or 'exit' to quit.\n\n");
  for (;;) {
    char *line = readRepl(interactive);

    if (line == NULL) {
      printf("\n");
      break;
    }

    if (interactive && *line)
      add_history(line);

    if (strcmp(line, "exit") == 0)
      exit(0);

    if (strcmp(line, "help") == 0) {
      printf("\nhttps://kirbylang.github.io/kirbylang/\n\n");
      continue;
    }

    CompiledUnit *unit = compileSource(line, SOURCE_SNIPPET, "<repl>", NULL,
                                       /*typecheck=*/true);

    if (unit == NULL) {
      fprintf(stderr, "Compiler Error!\n");
      free(line);
      continue;
    }

    InterpretResult result = interpret(unit, true);

    if (result == INTERPRET_RUNTIME_ERROR) {
      fprintf(stderr, "Runtime Error!\n");
    }

    free(line);
  }
}

static char *readFile(const char *path) {
  if (path == NULL) {
    fprintf(stderr, "%s", help_message);
    exit(64);
  }

  FILE *file = fopen(path, "rb");

  if (file == NULL) {
    fprintf(stderr, "Could not open file \"%s\".\n", path);
    exit(EXIT_CODE_OS_ERR);
  }

  fseek(file, 0L, SEEK_END);
  size_t fileSize = ftell(file);
  rewind(file);

  char *buffer = (char *)malloc(fileSize + 1);

  if (buffer == NULL) {
    fprintf(stderr, "Not enough memory to read \"%s\".\n", path);
    exit(EXIT_CODE_OS_ERR);
  }
  size_t bytesRead = fread(buffer, sizeof(char), fileSize, file);
  buffer[bytesRead] = '\0';

  fclose(file);
  return buffer;
}

static char *readFileNoExit(const char *path) {
  if (path == NULL) {
    fprintf(stderr, "%s", help_message);
    exit(64);
  }

  FILE *file = fopen(path, "rb");

  if (file == NULL) {
    return NULL;
  }

  fseek(file, 0L, SEEK_END);
  size_t fileSize = ftell(file);
  rewind(file);

  char *buffer = (char *)malloc(fileSize + 1);

  if (buffer == NULL) {
    fprintf(stderr, "Not enough memory to read \"%s\".\n", path);
    exit(EXIT_CODE_OS_ERR);
  }
  size_t bytesRead = fread(buffer, sizeof(char), fileSize, file);
  buffer[bytesRead] = '\0';

  fclose(file);
  return buffer;
}

static CompiledUnit *compileSource(const char *source, SourceKind kind,
                                   const char *sourceName, const char *prefix,
                                   bool typecheck) {
  errorSetSourceName(sourceName);

  // Entries recorded here are keyed by AstNode* identity, valid only for
  // the AST this one call parses and (if it gets that far) compiles --
  // see resolved_impl_targets.h.
  resolvedImplTargetsReset();

  int count = 0;
  bool hadError = false;
  Span end = {0};
  AstNode **ast = kind == SOURCE_STDLIB
                      ? parseStdlib(source, &count, &hadError, &end)
                      : parse(source, &count, &hadError, &end);

  NamesResult names = NAMES_OK;
  if (!hadError && kind != SOURCE_STDLIB) {
    names = namespacesApply(ast, count, prefix);
  }

  if (names == NAMES_INVALID) {
    hadError = true;
  }

  // Only files are held to declarations. The type checker still runs after
  // a top-level error, so one run shows both kinds.
  bool topLevelOk = true;
  if (!hadError && kind != SOURCE_SNIPPET) {
    topLevelOk = topLevelCheck(ast, count, kind == SOURCE_ENTRY_FILE);
  }

  if (!hadError && typecheck) {
    bool checked = kind == SOURCE_STDLIB ? typchkCheckStdlib(ast, count)
                                         : typchkCheckProgram(ast, count);
    if (!checked) {
      hadError = true;
    }
  }

  // An undefined name does not stop the type check, so one run shows both
  // kinds of error.
  if (!topLevelOk || names == NAMES_UNDEFINED) {
    hadError = true;
  }

  CompiledUnit *unit = hadError ? NULL : compile(ast, count, end, sourceName);

  astFreeAll();
  free(ast);

  return unit;
}

static void compileFile(const char *path, SourceKind kind) {
  char *source = readFile(path);
  compileCode(source, kind, path);
  free(source);
}

static void compileCode(const char *source, SourceKind kind,
                        const char *sourceName) {
  CompiledUnit *unit =
      compileSource(source, kind, sourceName, NULL, /*typecheck=*/true);

  if (unit == NULL) {
    exit(EXIT_CODE_COMPILER_ERR);
  }

  freeCompiledUnit(unit);
  free(unit);
}

static void runFile(const char *path) {
  char *source = readFile(path);
  CompiledUnit *unit =
      compileSource(source, SOURCE_ENTRY_FILE, path, NULL, /*typecheck=*/true);
  free(source);

  if (unit == NULL) {
    exit(EXIT_CODE_COMPILER_ERR);
  }

  InterpretResult result = interpret(unit, true);

  if (result == INTERPRET_OK)
    result = interpretMain();

  if (result == INTERPRET_RUNTIME_ERROR)
    exit(EXIT_CODE_RUNTIME_ERR);
}

/* Compiles and runs the standard library without printing its bytecode. */
static void loadFile(const char *source) {
  CompiledUnit *unit =
      compileSource(source, SOURCE_STDLIB, STDLIB_SOURCE_NAME, NULL,
                    /*typecheck=*/true);

  if (unit == NULL) {
    exit(EXIT_CODE_COMPILER_ERR);
  }

  InterpretResult result = interpret(unit, false);

  if (result == INTERPRET_RUNTIME_ERROR)
    exit(EXIT_CODE_RUNTIME_ERR);
}

static void runCode(const char *source, bool disassembleCode) {
  CompiledUnit *unit = compileSource(source, SOURCE_SNIPPET, "<code>", NULL,
                                     /*typecheck=*/true);

  if (unit == NULL) {
    exit(EXIT_CODE_COMPILER_ERR);
  }

  InterpretResult result = interpret(unit, disassembleCode);

  if (result == INTERPRET_RUNTIME_ERROR)
    exit(EXIT_CODE_RUNTIME_ERR);
}
