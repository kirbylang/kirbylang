#define _POSIX_C_SOURCE 200809L

#include "error_position.h"
#include <getopt.h>
#include <readline/history.h>
#include <readline/readline.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <unistd.h>

#include "check_program.h"
#include "common.h"
#include "compile_source.h"
#include "compiler.h"
#include "debug.h"
#include "lexer.h"
#include "lsp.h"
#include "packaged_program.h"
#include "parser.h"
#include "project.h"
#include "project_files.h"
#include "project_libs.h"
#include "stdlib_source.h"
#include "strbuf.h"
#include "token_stream.h"
#include "top_level.h"
#include "type_info_print.h"
#include "typecheck.h"
#include "unit_bytes.h"
#include "version.h"
#include "vm.h"

static void repl(SourceFileSet *files);
static char *readFile(const char *path);
static void runFile(SourceFileSet *files, const char *path);
static void loadFile(SourceFileSet *files, const char *source);
static void runCode(SourceFileSet *files, const char *source,
                    bool disassembleCode);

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
    "                         Supported: name, bin, examples, libs\n"
    "  repl                   Start the interactive REPL\n"
    "  exec <source>          Run source code given as a string\n"
    "  compile [-p] <path>    Compile a file without running it\n"
    "  check                  Check every file of the project without running\n"
    "                         it\n"
    "  build [-p] <path> -o <output> [--runtime <path>]\n"
    "                         Build a file into an executable that runs it.\n"
    "                         The runtime is krb-runtime next to krb, unless\n"
    "                         --runtime says otherwise\n"
    "  lex <path>             Print the tokens of a file\n"
    "  parse <path>           Print the AST of a file\n"
    "  types <path>           Print the types, declarations and uses in a "
    "file\n"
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
    "krb config name                   # print 'name' kirby.project.toml\n"
    "krb config bin                    # print 'bin' kirby.project.toml\n"
    "krb config examples               # print 'examples' kirby.project.toml\n"
    "krb config libs                   # print 'libs' kirby.project.toml\n"
    "krb repl\n"
    "krb compile path/to/file.krb\n"
    "krb check                         # checks the whole project\n"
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

/* Reads kirby.project.toml from `root`, or the current directory when it is
 * NULL, if present, and exits if it isn't valid TOML. The caller frees the
 * result with projectFree(). */
static KirbyProject loadProject(const char *root) {
  KirbyProject project;
  ProjectError error;

  if (!projectLoad(&diskFileSource, root, &project, &error)) {
    fprintf(stderr, "%s\n", error.message);
    exit(error.exitCode);
  }

  return project;
}

/* Reports what is wrong with "libs", if anything. */
static bool checkLibs(const KirbyProject *project) {
  ProjectError error;

  if (!projectCheckLibs(project, &error)) {
    fprintf(stderr, "%s\n", error.message);
    return false;
  }

  return true;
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

/* Sets up the file set, the VM and the type checker, then loads the standard
 * library. */
static void sessionBegin(SourceFileSet *files, int argc, char *argv[]) {
  fileSetInit(files);
  initVM(argc, argv);
  typchkSessionBegin();
  loadFile(files, KIRBY_STDLIB);
}

/* Frees what sessionBegin set up. */
static void sessionEnd(SourceFileSet *files) {
  fileSetFree(files);
  compilerSessionEnd();
  typchkSessionEnd();
  freeVM();
}

/* True for the option that loads the project's libraries for any file. */
static bool isProjectOption(const char *arg) {
  return strcmp(arg, "-p") == 0 || strcmp(arg, "--project") == 0;
}

/* Compiles the libraries for the program at path, after the standard library,
 * and registers their prefixes for the program. Exits on any problem. Only the
 * project's "bin" file and its examples get them, unless forced is true, which
 * also makes a missing kirby.project.toml an error. The caller frees the list
 * with projectLibsFree() after the program. Each library is added to files.
 * What the checker finds in them is recorded in info, unless it is NULL. The
 * project is the one in `root`, or the current directory when it is NULL. */
static ProjectLibs compileProjectLibs(SourceFileSet *files, const char *root,
                                      const char *path, bool forced,
                                      TypeInfo *info) {
  ProjectLibs libs;
  ProjectError error;

  if (!projectLibsCompileWithInfo(&diskFileSource, files, root, path, forced,
                                  /*pathMayBeLib=*/false,
                                  /*checkBroken=*/false, &libs, &error, info)) {
    if (error.message[0] != '\0')
      fprintf(stderr, "%s\n", error.message);

    exit(error.exitCode);
  }

  return libs;
}

/* Runs the file at path with the standard library loaded, and the project's
 * libraries if the file is one of the project's programs, or if withLibs is
 * true. The script's own arguments are argv[scriptStart] on. */
static void runProgram(int argc, char *argv[], const char *root,
                       const char *path, int scriptStart, bool withLibs) {
  int scriptArgc;
  char **args = scriptArgv((char *)path, argc, argv, scriptStart, &scriptArgc);

  SourceFileSet files;
  sessionBegin(&files, scriptArgc, args);

  ProjectLibs libs = compileProjectLibs(&files, root, path, withLibs, NULL);

  for (int i = 0; i < libs.units.count; i++) {
    CompiledUnit *unit = libs.units.items[i];
    libs.units.items[i] = NULL; // interpret() frees it

    if (interpret(unit, true) == INTERPRET_RUNTIME_ERROR)
      exit(EXIT_CODE_RUNTIME_ERR);
  }

  runFile(&files, path);
  projectLibsFree(&libs);
  sessionEnd(&files);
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
    char *name = projectNameForCurrentFolder();

    fprintf(fp, "%sname = \"%s\"\n", name != NULL ? "" : "# ",
            name != NULL ? name : "my_project");
    free(name);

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

  char *root = NULL;
  char *bin = NULL;

  if (pathIndex < argc && strcmp(argv[pathIndex], "--") != 0) {
    file = argv[pathIndex];
    root = projectRootForCommand(&diskFileSource, file);
  } else {
    root = projectRootForCommand(&diskFileSource, NULL);
    project = loadProject(root);

    if (project.bin != NULL)
      file = bin = projectPath(root, project.bin);
  }

  if (file == NULL) {
    fprintf(stderr, "No file was passed\n");
    exit(1);
  }

  runProgram(argc, argv, root, file, pathIndex + 1, withLibs);
  projectFree(&project);
  free(bin);
  free(root);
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

  char *root = projectRootForCommand(&diskFileSource, NULL);
  KirbyProject project = loadProject(root);
  const char *dir = project.examples != NULL ? project.examples : "examples";
  const char *name = argv[2];

  size_t length = strlen(dir) + strlen("/") + strlen(name) + strlen(".krb") + 1;
  char *file = malloc(length);

  if (file == NULL) {
    fprintf(stderr, "Not enough memory to run example \"%s\".\n", name);
    exit(EXIT_CODE_OS_ERR);
  }

  snprintf(file, length, "%s/%s.krb", dir, name);

  char *located = projectPath(root, file);
  free(file);

  runProgram(argc, argv, root, located, 3, /*withLibs=*/false);
  free(located);
  free(root);
  projectFree(&project);
  return 0;
}

/* krb repl
 * Takes no arguments, so the REPL sees only itself. */
static int cmdRepl(int argc, char *argv[]) {
  int scriptArgc;
  char **args = scriptArgv("repl", argc, argv, argc, &scriptArgc);

  SourceFileSet files;
  sessionBegin(&files, scriptArgc, args);
  repl(&files);
  sessionEnd(&files);
  free(args);
  return 0;
}

/* krb exec <source> [args...] */
static int cmdExec(int argc, char *argv[]) {
  if (argc < 3)
    return usageError();

  int scriptArgc;
  char **args = scriptArgv("exec", argc, argv, 3, &scriptArgc);

  SourceFileSet files;
  sessionBegin(&files, scriptArgc, args);
  runCode(&files, argv[2], /*disassembleCode=*/true);
  sessionEnd(&files);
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
  ProjectError error;

  char *root = projectRootForCommand(&diskFileSource, path);
  bool ok = checkProgram(&diskFileSource, root, path, SOURCE_LIBRARY_FILE,
                         withLibs, &error);
  free(root);

  if (!ok) {
    if (error.message[0] != '\0')
      fprintf(stderr, "%s\n", error.message);

    exit(error.exitCode);
  }

  fprintf(stderr, "Compiled!\n");
  return 0;
}

/* Checks a file and prints the problem if it is not about the source. */
static bool checkFile(const char *root, const char *file, SourceKind kind) {
  ProjectError error = {0};
  char *path = projectPath(root, file);
  bool ok = checkProgram(&diskFileSource, root, path, kind,
                         /*withLibs=*/false, &error);
  free(path);

  if (!ok && error.message[0] != '\0')
    fprintf(stderr, "%s\n", error.message);

  return ok;
}

/* Checks a program of the project on its own. Leaves out one that uses src when
 * it has an error, as it can't be checked. */
static bool checkProgramIn(const char *root, const char *file,
                           bool canUseModules, int *checked, int *skipped) {
  char *path = projectPath(root, file);
  char *source = fileSourceRead(&diskFileSource, path);
  bool usesModules = source != NULL && sourceUsesProject(source);

  free(source);
  free(path);

  if (usesModules && !canUseModules) {
    (*skipped)++;
    return true;
  }

  (*checked)++;
  return checkFile(root, file, SOURCE_ENTRY_FILE);
}

/* Checks the programs in one folder of the project. */
static bool checkPrograms(const char *root, const char *folder,
                          bool canUseModules, int *checked, int *skipped) {
  ProjectFiles files;
  bool ok = true;

  projectFilesIn(&diskFileSource, root, folder, &files);

  for (int i = 0; i < files.count; i++)
    ok = checkProgramIn(root, files.items[i].path, canUseModules, checked,
                        skipped) &&
         ok;

  projectFilesFree(&files);
  return ok;
}

/* krb check
 * Checks every file in the project's src, bin, examples and tests. */
static int cmdCheck(int argc, char *argv[]) {
  (void)argv;

  if (argc != 2)
    return usageError();

  char *root = projectRootForCommand(&diskFileSource, NULL);
  char *projectFile = projectPath(root, "kirby.project.toml");
  bool hasProject = fileSourceExists(&diskFileSource, projectFile);
  free(projectFile);

  if (!hasProject) {
    fprintf(stderr, "There is no kirby.project.toml at or above the current "
                    "folder. Try running `krb init`.\n");
    free(root);
    return EXIT_CODE_OS_ERR;
  }

  KirbyProject project = loadProject(root);
  ProjectFiles modules;
  int checked = 0;
  int skipped = 0;

  projectFilesIn(&diskFileSource, root, "src", &modules);

  bool modulesOk = true;

  if (modules.count > 0) {
    ProjectError error;

    modulesOk = projectCheckName(&project, &error);

    if (!modulesOk)
      fprintf(stderr, "%s\n", error.message);
    else
      // One of them brings in all the others
      modulesOk = checkFile(root, modules.items[0].path, SOURCE_LIBRARY_FILE);
  }

  bool ok = modulesOk;
  checked += modules.count;
  projectFilesFree(&modules);

  ok = checkPrograms(root, "bin", modulesOk, &checked, &skipped) && ok;

  // The "bin" file can be in another folder
  if (project.bin != NULL && strncmp(project.bin, "bin/", 4) != 0)
    ok = checkProgramIn(root, project.bin, modulesOk, &checked, &skipped) && ok;

  ok = checkPrograms(root,
                     project.examples != NULL ? project.examples
                                              : PROJECT_DEFAULT_EXAMPLES,
                     modulesOk, &checked, &skipped) &&
       ok;
  ok = checkPrograms(root, "tests", modulesOk, &checked, &skipped) && ok;

  if (skipped > 0)
    fprintf(stderr, "%d file%s src %s not checked.\n", skipped,
            skipped == 1 ? " that uses" : "s that use",
            skipped == 1 ? "was" : "were");
  else if (ok)
    fprintf(stderr, "Checked %d file%s!\n", checked, checked == 1 ? "" : "s");

  projectFree(&project);
  free(root);
  return ok ? 0 : EXIT_CODE_COMPILER_ERR;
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

  SourceFileSet files;
  fileSetInit(&files);

  CompiledUnit *stdlib =
      compileSource(KIRBY_STDLIB, &files, SOURCE_STDLIB, STDLIB_SOURCE_NAME,
                    NULL, /*typecheck=*/true);

  if (stdlib == NULL)
    exit(EXIT_CODE_COMPILER_ERR);

  char *root = projectRootForCommand(&diskFileSource, path);
  ProjectLibs libs = compileProjectLibs(&files, root, path, withLibs, NULL);
  free(root);
  CompiledUnit *program = compileSource(source, &files, SOURCE_ENTRY_FILE, path,
                                        NULL, /*typecheck=*/true);
  free(source);

  if (program == NULL)
    exit(EXIT_CODE_COMPILER_ERR);

  StrBuf payload;
  sb_init(&payload);
  packagedAddUnit(&payload, stdlib);

  for (int i = 0; i < libs.units.count; i++)
    packagedAddUnit(&payload, libs.units.items[i]);

  projectLibsFree(&libs);
  packagedAddUnit(&payload, program);

  freeCompiledUnit(stdlib);
  free(stdlib);
  freeCompiledUnit(program);
  free(program);

  fileSetFree(&files);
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
  // The tree is only printed, so its file id is never read
  AstNode **ast = parse(source, 0, &outCount, &hadError, &end);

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

/* krb types <path> */
static int cmdTypes(int argc, char *argv[]) {
  if (argc != 3)
    return usageError();

  const char *path = argv[2];
  char *source = readFile(path);

  typchkSessionBegin();

  SourceFileSet files;
  fileSetInit(&files);

  TypeInfo info;
  typeInfoInit(&info);

  CompiledUnit *stdlib = compileSourceWithInfo(
      KIRBY_STDLIB, &files, SOURCE_STDLIB, STDLIB_SOURCE_NAME, NULL,
      /*typecheck=*/true, &info, /*checkBroken=*/false);

  if (stdlib == NULL)
    exit(EXIT_CODE_COMPILER_ERR);

  char *root = projectRootForCommand(&diskFileSource, path);
  ProjectLibs libs =
      compileProjectLibs(&files, root, path, /*forced=*/false, &info);
  free(root);

  int programId = files.count;
  CompiledUnit *program = compileSourceWithInfo(
      source, &files, SOURCE_ENTRY_FILE, path, NULL, /*typecheck=*/true, &info,
      /*checkBroken=*/false);
  int exitCode = program == NULL ? EXIT_CODE_COMPILER_ERR : 0;

  StrBuf output;
  sb_init(&output);
  typeInfoPrint(&output, &info, programId, source, &files);
  printf("%s", output.data);
  sb_free(&output);

  if (program != NULL) {
    freeCompiledUnit(program);
    free(program);
  }

  typeInfoFree(&info);
  freeCompiledUnit(stdlib);
  free(stdlib);

  projectLibsFree(&libs);
  free(source);
  fileSetFree(&files);
  compilerSessionEnd();
  typchkSessionEnd();
  return exitCode;
}

/* krb config */
static int cmdConfig(int argc, char *argv[]) {
  char *root = projectRootForCommand(&diskFileSource, NULL);
  char *projectFile = projectPath(root, "kirby.project.toml");
  FILE *fp = fopen(projectFile, "r");
  free(projectFile);
  int exitCode = 0;

  if (fp == NULL) {
    fprintf(stderr,
            "Error: kirby.project.toml not found. Try running `krb init`.\n");
  } else {
    switch (argc) {
    case 3: {
      char *arg = argv[2];
      KirbyProject krb_project = loadProject(root);

      if (strcmp(arg, "name") == 0) {
        ProjectError error;

        if (projectCheckName(&krb_project, &error)) {
          printf("%s\n", krb_project.name);
        } else {
          fprintf(stderr, "%s\n", error.message);
          exitCode = krb_project.name != NULL ? error.exitCode : 0;
        }
      }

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

      projectFree(&krb_project);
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

  free(root);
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
    {"init", cmdInit},   {"run", cmdRun},     {"example", cmdExample},
    {"repl", cmdRepl},   {"exec", cmdExec},   {"compile", cmdCompile},
    {"check", cmdCheck}, {"build", cmdBuild}, {"lex", cmdLex},
    {"parse", cmdParse}, {"types", cmdTypes}, {"config", cmdConfig},
    {"docs", cmdDocs},   {"lsp", cmdLsp}};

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

static void repl(SourceFileSet *files) {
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

    CompiledUnit *unit = compileSource(line, files, SOURCE_SNIPPET, "<repl>",
                                       NULL, /*typecheck=*/true);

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

static void runFile(SourceFileSet *files, const char *path) {
  char *source = readFile(path);
  CompiledUnit *unit = compileSource(source, files, SOURCE_ENTRY_FILE, path,
                                     NULL, /*typecheck=*/true);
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
static void loadFile(SourceFileSet *files, const char *source) {
  CompiledUnit *unit =
      compileSource(source, files, SOURCE_STDLIB, STDLIB_SOURCE_NAME, NULL,
                    /*typecheck=*/true);

  if (unit == NULL) {
    exit(EXIT_CODE_COMPILER_ERR);
  }

  InterpretResult result = interpret(unit, false);

  if (result == INTERPRET_RUNTIME_ERROR)
    exit(EXIT_CODE_RUNTIME_ERR);
}

static void runCode(SourceFileSet *files, const char *source,
                    bool disassembleCode) {
  CompiledUnit *unit = compileSource(source, files, SOURCE_SNIPPET, "<code>",
                                     NULL, /*typecheck=*/true);

  if (unit == NULL) {
    exit(EXIT_CODE_COMPILER_ERR);
  }

  InterpretResult result = interpret(unit, disassembleCode);

  if (result == INTERPRET_RUNTIME_ERROR)
    exit(EXIT_CODE_RUNTIME_ERR);
}
