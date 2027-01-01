#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "common.h"
#include "lsp_outline.h"
#include "parser.h"
#include "scanner.h"
#include "source_error.h"
#include "strbuf.h"

typedef struct {
  const char *text;
  LspOutline *outline;
  // The entry of the `module` block around the declaration, or -1
  int parent;
} Builder;

static void *checkAllocated(void *allocated) {
  if (allocated == NULL) {
    fputs("Not enough memory to outline a file.\n", stderr);
    exit(EXIT_CODE_OS_ERR);
  }

  return allocated;
}

static char *copyOf(const char *chars, int length) {
  char *copy = checkAllocated(malloc((size_t)length + 1));

  memcpy(copy, chars, (size_t)length);
  copy[length] = '\0';
  return copy;
}

static LspTextRange rangeOf(const Builder *builder, Span span) {
  return (LspTextRange){lspTextPositionInLine(builder->text + span.startOffset,
                                              span.startLine, span.startColumn),
                        lspTextPositionInLine(builder->text + span.endOffset,
                                              span.endLine, span.endColumn)};
}

// From the start of `first` to the end of `last`, neither of which holds a line
// break
static LspTextRange rangeOfTokens(const Token *first, const Token *last) {
  return (LspTextRange){
      lspTextPositionInLine(first->start, first->line, first->column),
      lspTextPositionInLine(last->start + last->length, last->line,
                            last->column + last->length)};
}

// Adds an entry and returns its position. Takes ownership of `name`.
static int addEntry(Builder *builder, char *name, LspSymbolKind kind,
                    Span whole, LspTextRange nameRange, int parent) {
  LspOutline *outline = builder->outline;

  if (outline->count == outline->capacity) {
    outline->capacity = outline->capacity == 0 ? 16 : outline->capacity * 2;
    outline->items = checkAllocated(realloc(
        outline->items, sizeof(LspOutlineEntry) * (size_t)outline->capacity));
  }

  outline->items[outline->count] =
      (LspOutlineEntry){.name = name,
                        .kind = kind,
                        .range = rangeOf(builder, whole),
                        .nameRange = nameRange,
                        .parent = parent};
  return outline->count++;
}

// Adds an entry for a declared name. Gives -1 when the name is missing, which
// the protocol has no way to show.
static int addNamed(Builder *builder, const Token *name, LspSymbolKind kind,
                    Span whole, int parent) {
  if (name->length == 0)
    return -1;

  return addEntry(builder, copyOf(name->start, name->length), kind, whole,
                  rangeOfTokens(name, name), parent);
}

static void addMethods(Builder *builder, FunctionNode **methods, int count,
                       int parent) {
  for (int i = 0; i < count; i++)
    addNamed(builder, &methods[i]->name, LSP_SYMBOL_METHOD,
             astFunctionSpan(methods[i]), parent);
}

static void addStruct(Builder *builder, const AstNode *node) {
  const StructNode *declared = &node->as.struct_;
  int entry = addNamed(builder, &declared->name, LSP_SYMBOL_STRUCT, node->span,
                       builder->parent);

  if (entry < 0)
    return;

  for (int i = 0; i < declared->fieldCount; i++)
    addNamed(builder, &declared->fields[i].name, LSP_SYMBOL_FIELD,
             declared->fields[i].span, entry);
}

static void addEnum(Builder *builder, const AstNode *node) {
  const EnumNode *declared = &node->as.enum_;
  int entry = addNamed(builder, &declared->name, LSP_SYMBOL_ENUM, node->span,
                       builder->parent);

  if (entry < 0)
    return;

  for (int i = 0; i < declared->variantCount; i++)
    addNamed(builder, &declared->variants[i].name, LSP_SYMBOL_ENUM_MEMBER,
             declared->variants[i].span, entry);
}

static void addTrait(Builder *builder, const AstNode *node) {
  const TraitNode *declared = &node->as.trait_;
  int entry = addNamed(builder, &declared->name, LSP_SYMBOL_INTERFACE,
                       node->span, builder->parent);

  if (entry >= 0)
    addMethods(builder, declared->methods, declared->methodCount, entry);
}

// The token after the type parameters of `impl[T: Display]`, or `token` itself
// when it does not start them
static Token skipTypeParams(Scanner *scanner, Token token) {
  if (token.type != TOKEN_LEFT_BRACKET)
    return token;

  int depth = 0;

  do {
    if (token.type == TOKEN_LEFT_BRACKET)
      depth++;
    else if (token.type == TOKEN_RIGHT_BRACKET)
      depth--;

    token = scanToken(scanner);
  } while (depth > 0 && token.type != TOKEN_EOF);

  return token;
}

// The entry's name is the header as written, such as `impl Priced for Tea`,
// without the type parameters after `impl`. Comments and line breaks in it
// become one space. A header with nothing after `impl` has no entry.
static void addImpl(Builder *builder, const AstNode *node) {
  const char *start = builder->text + node->span.startOffset;
  const char *end = builder->text + node->span.endOffset;
  Scanner scanner;

  initScanner(&scanner, start);
  scanner.line = node->span.startLine;
  scanner.lineStart = start - node->span.startColumn;
  scanToken(&scanner); // `impl`

  Token first = skipTypeParams(&scanner, scanToken(&scanner));
  Token last = first;
  StrBuf name;

  sb_init(&name);
  sb_append(&name, "impl ");

  for (Token token = first; token.type != TOKEN_EOF &&
                            token.type != TOKEN_LEFT_BRACE && token.start < end;
       token = scanToken(&scanner)) {
    if (last.start + last.length < token.start)
      sb_append(&name, " ");

    sb_appendf(&name, "%.*s", token.length, token.start);
    last = token;
  }

  if (strcmp(name.data, "impl ") == 0) {
    sb_free(&name);
    return;
  }

  int entry = addEntry(builder, name.data, LSP_SYMBOL_OBJECT, node->span,
                       rangeOfTokens(&first, &last), builder->parent);

  addMethods(builder, node->as.impl.methods, node->as.impl.methodCount, entry);
}

typedef struct {
  Builder *builder;
  LspSymbolKind kind;
  Span whole;
} PatternNames;

static void addPatternName(const Token *name, void *context) {
  PatternNames *names = context;

  addNamed(names->builder, name, names->kind, names->whole,
           names->builder->parent);
}

// With a brace missing or extra, the variables of a body can be read as top
// level ones. Those are indented.
static bool mayBeLocal(const AstNode *node) {
  return (node->misplaced || node->broken) && node->span.startColumn > 0;
}

static LspSymbolKind variableKind(bool isMutable) {
  return isMutable ? LSP_SYMBOL_VARIABLE : LSP_SYMBOL_CONSTANT;
}

static void addDeclaration(Builder *builder, const AstNode *node);

static void addModule(Builder *builder, const AstNode *node) {
  const ModuleNode *block = &node->as.module;
  int outer = builder->parent;
  int entry =
      addNamed(builder, &block->name, LSP_SYMBOL_MODULE, node->span, outer);

  builder->parent = entry >= 0 ? entry : outer;

  for (int i = 0; i < block->itemCount; i++)
    addDeclaration(builder, block->items[i]);

  builder->parent = outer;
}

static void addDeclaration(Builder *builder, const AstNode *node) {
  switch (node->kind) {
  case NODE_MODULE:
    addModule(builder, node);
    break;
  case NODE_FUNCTION:
    if (!node->as.function.isLambda)
      addNamed(builder, &node->as.function.name, LSP_SYMBOL_FUNCTION,
               node->span, builder->parent);
    break;
  case NODE_STRUCT:
    addStruct(builder, node);
    break;
  case NODE_ENUM:
    addEnum(builder, node);
    break;
  case NODE_TRAIT:
    addTrait(builder, node);
    break;
  case NODE_IMPL:
    addImpl(builder, node);
    break;
  case NODE_TYPE_ALIAS:
    addNamed(builder, &node->as.typeAlias.name, LSP_SYMBOL_TYPE_PARAMETER,
             node->span, builder->parent);
    break;
  case NODE_VAR_DECL:
    if (!mayBeLocal(node))
      addNamed(builder, &node->as.varDecl.name,
               variableKind(node->as.varDecl.isMutable), node->span,
               builder->parent);
    break;
  case NODE_PATTERN_DECL:
    if (!mayBeLocal(node)) {
      PatternNames names = {
          builder, variableKind(node->as.patternDecl.isMutable), node->span};

      astPatternForEachName(node->as.patternDecl.pattern, addPatternName,
                            &names);
    }
    break;
  default:
    break;
  }
}

LspOutline lspOutline(const char *text) {
  LspOutline outline = {0};
  Builder builder = {.text = text, .outline = &outline, .parent = -1};
  int count = 0;
  bool hadError = false;
  Span end = {0};

  // The errors are published by the check of the document
  sourceErrorSetMuted(true);
  AstNode **ast = parse(text, 0, &count, &hadError, &end);
  sourceErrorSetMuted(false);

  for (int i = 0; i < count; i++)
    addDeclaration(&builder, ast[i]);

  astFreeAll();
  free(ast);
  return outline;
}

void lspOutlineFree(LspOutline *outline) {
  for (int i = 0; i < outline->count; i++)
    free(outline->items[i].name);

  free(outline->items);
  *outline = (LspOutline){0};
}
