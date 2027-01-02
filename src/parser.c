#include <errno.h>
#include <float.h>
#include <limits.h>
#include <math.h>
#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "ast.h"
#include "error_position.h"
#include "lexer.h"
#include "object.h"
#include "parser.h"
#include "source_error.h"
#include "token.h"
#include "token_stream.h"
#include "types.h"

// A tuple's item count has to fit in one byte
#define MAX_TUPLE_ITEMS UINT8_MAX
#define MAX_ARRAY_PATTERN_ITEMS UINT8_MAX

#ifndef TRACELN
#define TRACELN(...) ((void)0)
#endif

typedef struct {
  TokenStream *tokens;
  // The text being parsed, which token offsets count from
  const char *source;
  // The id the spans of this source carry
  int fileId;
  Token previous;
  Token current;
  bool hadError;
  bool panicMode;
  // The indent of the statement being read in the innermost block
  int statementIndent;
  // Where the last error that damages what is around it was found
  int errorOffset;
  // Set while reading a name after '.' or '::'
  bool isMemberName;
  // How many more '{' than '}' the file has
  int unclosedBraces;
  // The column where the line of the current token, and of the previous one,
  // starts
  int lineColumn;
  int previousLineColumn;
  // The last string that spans lines: where it starts and ends. An end of 0
  // means there is none
  int stringStartLine;
  int stringEndLine;
  /**
   * How many `{ }` bodies we are inside. `struct` and `impl` are declarations
   * and are only legal where this is 0.
   */
  int blockDepth;
  /**
   * Whether the source is the language's own: the standard library and the
   * native function signatures. Only they can name an array's length with a
   * placeholder such as `[T; N]`, and only they can write an impl for a
   * primitive type.
   */
  bool isStdlib;
  // Whether anything but a `use` line was read at the top level
  bool hasDeclaration;
  // Set while reading the parameters after `impl`, where a `;` means the array
  // target was written without them
  bool inImplParams;
  // Set while reading the pattern of a match arm, where a part of a pattern may
  // be a literal
  bool inArmPattern;
} Parser;

typedef enum {
  PREC_NONE,
  PREC_ASSIGNMENT, // =
  PREC_OR,         // or || ??
  PREC_AND,        // and &&
  PREC_EQUALITY,   // == !=
  PREC_COMPARISON, // < > <= >=
  PREC_TERM,       // + -
  PREC_FACTOR,     // * /
  PREC_UNARY,      // ! -
  PREC_CALL,       // . ()
  PREC_PRIMARY
} Precedence;

typedef AstNode *(*PrefixParseFn)(Parser *p, bool canAssign);
typedef AstNode *(*InfixParseFn)(Parser *p, AstNode *left, bool canAssign);

typedef struct {
  PrefixParseFn prefix;
  InfixParseFn infix;
  Precedence precedence;
} ParseRule;

static AstNode *expression(Parser *p);
static AstNode *statement(Parser *p);
static AstNode *whileStatement(Parser *p);
static AstNode *forStatement(Parser *p);
static AstNode *returnStatement(Parser *p);
static AstNode *breakStatement(Parser *p);
static AstNode *continueStatement(Parser *p);
static AstNode *declaration(Parser *p);
static AstNode *parse_precedence(Parser *p, Precedence prec);
static ParseRule *get_rule(TokenType type);
static void parse_error_at(Parser *p, Token *token, const char *message);
static Span token_span(Parser *p, const Token *token);
static void error_at_current(Parser *p, const char *message);
static void parse_error(Parser *p, const char *message);
static AstNode *blockExpr(Parser *p, bool canAssign);
static BlockNode parseBlock(Parser *p);
static AstNode *lambda(Parser *p, bool canAssign);
static AstNode *ifExpr(Parser *p, bool canAssign);
static AstNode *matchExpr(Parser *p, bool canAssign);
static AstNode *or_else(Parser *p, AstNode *left, bool canAssign);
static AstNode *cast_(Parser *p, AstNode *left, bool canAssign);
static AstNode *struct_(Parser *p, AstNode *left, bool canAssign);
static AstNode *varDeclaration(Parser *p, bool isMutable);
static AstNode *parseType(Parser *p);
static int parseTraitArguments(Parser *p, AstNode **buf);

// Remembers a string that opens on `startLine` and closes with `last`, if the
// two are on different lines
static void noteString(Parser *p, int startLine, const Token *last) {
  int endLine = last->line;

  for (int i = 0; i < last->length; i++) {
    if (last->start[i] == '\n')
      endLine++;
  }

  if (endLine != startLine) {
    p->stringStartLine = startLine;
    p->stringEndLine = endLine;
  }
}

static void advance(Parser *parser) {
  parser->previous = parser->current;

  for (;;) {
    parser->current = tsAdvance(parser->tokens);

    if (parser->current.type != TOKEN_ERROR)
      break;

    error_at_current(parser, parser->current.start);
  }

  if (parser->current.type == TOKEN_STRING ||
      parser->current.type == TOKEN_INTERP_STRING)
    noteString(parser, parser->current.line, &parser->current);

  parser->previousLineColumn = parser->lineColumn;

  if (parser->current.line != parser->previous.line)
    parser->lineColumn = parser->current.column;
}

static bool check(Parser *parser, TokenType type) {
  return parser->current.type == type;
}

/**
 * Checks if the current token matches the given type.
 *
 * Advances to the next token if it does match
 */
static bool match(Parser *parser, TokenType type) {
  if (!check(parser, type))
    return false;

  advance(parser);

  return true;
}

// Matches a `,` and says whether another list item follows it, rather than the
// closing bracket of a trailing comma
static bool match_next_item(Parser *parser, TokenType close) {
  return match(parser, TOKEN_COMMA) && !check(parser, close);
}

/**
 * Consumes the current token by type
 *
 * Throws an error if the current token type doesn't match
 */
static void consume(Parser *parser, TokenType type, const char *message) {
  if (parser->current.type == type) {
    advance(parser);
    return;
  }

  error_at_current(parser, message);
}

static bool is_at_end(Parser *parser) {
  return parser->current.type == TOKEN_EOF;
}

// Whether the current token is the first one on its line
static bool startsLine(Parser *p) {
  return p->current.line != p->previous.line;
}

// `@println` at the start of a line is a call, not the name or type that the
// line before leaves out
static bool isNextCall(Parser *p) {
  return p->current.type == TOKEN_IDENTIFIER && startsLine(p) &&
         p->current.start[0] == '@';
}

// A name at the start of a line that is assigned to, read from or called is
// not a type
static bool startsStatementLine(Parser *p) {
  if (p->current.type != TOKEN_IDENTIFIER || !startsLine(p))
    return false;

  TokenType next = tsPeek(p->tokens).type;
  return next == TOKEN_EQUAL || next == TOKEN_DOT || next == TOKEN_LEFT_PAREN;
}

// The identifier that comes next. Where there is none, an empty token after the
// last one read
static Token consumeName(Parser *p, const char *message) {
  if (!isNextCall(p) && match(p, TOKEN_IDENTIFIER))
    return p->previous;

  error_at_current(p, message);

  Span before = token_span(p, &p->previous);
  Token missing = p->previous;
  missing.type = TOKEN_IDENTIFIER;
  missing.start += missing.length;
  missing.length = 0;
  missing.line = before.endLine;
  missing.column = before.endColumn;
  return missing;
}

static Token consumeDeclarationName(Parser *p, const char *message) {
  Token name = consumeName(p, message);

  if (name.length > 0 && name.start[0] == '@')
    parse_error(p, "'@' is a reserved character.");

  return name;
}

// Like consumeName, for a name after '.' or '::'. One left out doesn't damage
// what is around it
static Token consumeMemberName(Parser *p, const char *message) {
  p->isMemberName = true;
  Token name = consumeName(p, message);
  p->isMemberName = false;
  return name;
}

// One token for the path from `first` to `last`, such as `shop::cart`
static Token joinPath(Token first, Token last) {
  first.length = (int)(last.start + last.length - first.start);
  return first;
}

// The name after a `::`. It can be `super`, which goes up one module
static Token consumePathName(Parser *p, const char *message) {
  if (match(p, TOKEN_SUPER)) {
    Token name = p->previous;
    name.type = TOKEN_IDENTIFIER;
    return name;
  }

  return consumeMemberName(p, message);
}

// Whether a path starts here with `self::` or `super::`
static bool atRelativePath(Parser *p) {
  return (check(p, TOKEN_SELF) || check(p, TOKEN_SUPER)) &&
         tsPeek(p->tokens).type == TOKEN_COLON_COLON;
}

// Adds each `::name` that follows to the name already read
static Token consumeRestOfPath(Parser *p, Token path, const char *message) {
  while (match(p, TOKEN_COLON_COLON))
    path = joinPath(path, consumePathName(p, message));

  return path;
}

// A name that can have the module it is in before it, as in `shop::Cart`
static Token consumePath(Parser *p, const char *message) {
  Token first;

  if (atRelativePath(p)) {
    advance(p);
    first = p->previous;
    first.type = TOKEN_IDENTIFIER;
  } else {
    first = consumeName(p, message);
  }

  return consumeRestOfPath(p, first, "Expect a name after '::'.");
}

// Discards tokens until a statement boundary is found (panic-mode recovery).
// A name on a new line that is indented no further than the broken line is one.
static void synchronize(Parser *p) {
  p->panicMode = false;

  while (!is_at_end(p)) {
    if (p->previous.type == TOKEN_SEMICOLON)
      return;
    switch (p->current.type) {
    case TOKEN_STRUCT:
    case TOKEN_ENUM:
    case TOKEN_IMPL:
    case TOKEN_TRAIT:
    case TOKEN_TYPE:
    case TOKEN_USE:
    case TOKEN_MODULE:
    case TOKEN_FUN:
    case TOKEN_VAR:
    case TOKEN_LET:
    case TOKEN_PUB:
    case TOKEN_FOR:
    case TOKEN_IF:
    case TOKEN_WHILE:
    case TOKEN_RETURN:
    case TOKEN_RIGHT_BRACE:
      return;
    case TOKEN_IDENTIFIER:
    case TOKEN_SELF:
      if (p->blockDepth > 0 && startsLine(p) &&
          p->current.column <= p->statementIndent)
        return;
      break;
    default:;
    }

    advance(p);
  }
}

// Whether a braced body whose '{' is on a line starting at `indent` ends here,
// without its '}'. Only a file with a brace left open is guessed about
static bool endsUnclosedBody(Parser *p, int indent) {
  if ((p->unclosedBraces <= 0 && !p->hadError) ||
      p->current.column != p->lineColumn || p->current.column > indent)
    return false;

  switch (p->current.type) {
  case TOKEN_STRUCT:
  case TOKEN_ENUM:
  case TOKEN_IMPL:
  case TOKEN_TRAIT:
  case TOKEN_TYPE:
  case TOKEN_USE:
  case TOKEN_MODULE:
  case TOKEN_PUB:
    return true;
  case TOKEN_FUN:
    return tsPeek(p->tokens).type != TOKEN_LEFT_PAREN;
  default:
    return false;
  }
}

// Whether a body of members, fields or arms ends here without its '}'. None of
// them is on a line indented no further than the line with the '{', so in a
// file with a brace left open such a line belongs to the code around
static bool endsUnclosedList(Parser *p, int indent) {
  return p->unclosedBraces > 0 && startsLine(p) &&
         p->current.column <= indent && !check(p, TOKEN_RIGHT_BRACE);
}

// Reads the '{' of a body. False when there is none and what follows is not
// indented like a body, so it must not be read as one
static bool openBody(Parser *p, const char *message) {
  if (match(p, TOKEN_LEFT_BRACE))
    return true;

  int headerIndent = p->previousLineColumn;
  error_at_current(p, message);

  return !is_at_end(p) && !(startsLine(p) && p->current.column <= headerIndent);
}

static bool atBodyEnd(Parser *p, int indent) {
  return check(p, TOKEN_RIGHT_BRACE) || is_at_end(p) ||
         endsUnclosedBody(p, indent);
}

static void closeBody(Parser *p, int indent, const char *message) {
  if (endsUnclosedBody(p, indent))
    p->unclosedBraces--;

  consume(p, TOKEN_RIGHT_BRACE, message);
}

static void closeList(Parser *p, int indent, const char *message) {
  if (endsUnclosedList(p, indent))
    p->unclosedBraces--;

  consume(p, TOKEN_RIGHT_BRACE, message);
}

// Steps over a token that nothing read, so a loop over items can't stall
static void skipIfStuck(Parser *p, const char *itemStart) {
  if (is_at_end(p) || p->current.start != itemStart)
    return;

  advance(p);
  synchronize(p);
}

// Recover from a parser error when it occurs inside a {} delimited block
static void recoverInBraceBody(Parser *p, const char *itemStart) {
  if (!p->panicMode)
    return;

  synchronize(p);

  if (!check(p, TOKEN_RIGHT_BRACE))
    skipIfStuck(p, itemStart);
}

// Whether the current token starts a statement that no expression or pattern
// can
static bool startsStatement(Parser *p) {
  switch (p->current.type) {
  case TOKEN_STRUCT:
  case TOKEN_ENUM:
  case TOKEN_IMPL:
  case TOKEN_TRAIT:
  case TOKEN_TYPE:
  case TOKEN_USE:
  case TOKEN_MODULE:
  case TOKEN_VAR:
  case TOKEN_LET:
  case TOKEN_PUB:
  case TOKEN_FOR:
  case TOKEN_WHILE:
  case TOKEN_RETURN:
  case TOKEN_BREAK:
  case TOKEN_CONTINUE:
    return true;
  case TOKEN_FUN:
    // `fun (` is a lambda
    return tsPeek(p->tokens).type != TOKEN_LEFT_PAREN;
  default:
    return false;
  }
}

// Whether the current token belongs to the code around a missing expression
static bool endsExpression(Parser *p) {
  switch (p->current.type) {
  case TOKEN_RIGHT_PAREN:
  case TOKEN_RIGHT_BRACKET:
  case TOKEN_RIGHT_BRACE:
  case TOKEN_COMMA:
  case TOKEN_SEMICOLON:
  case TOKEN_ELSE:
  case TOKEN_EOF:
    return true;
  default:
    return startsStatement(p);
  }
}

// The span of a piece of source text that starts at `line` and `column`
static Span text_span(Parser *p, const char *chars, int length, int line,
                      int column) {
  Span span = {
      .fileId = p->fileId,
      .startOffset = (int)(chars - p->source),
      .endOffset = (int)(chars - p->source) + length,
      .startLine = line,
      .startColumn = column,
      .endLine = line,
      .endColumn = column,
  };

  // Only a string holds a newline
  for (int i = 0; i < length; i++) {
    if (chars[i] == '\n') {
      span.endLine++;
      span.endColumn = 0;
    } else {
      span.endColumn++;
    }
  }

  return span;
}

static Span token_span(Parser *p, const Token *token) {
  return text_span(p, token->start, token->length, token->line, token->column);
}

// The span of `name` where it is the first thing in `start`
static Span name_span_at_start(Span start, Token name) {
  start.endOffset = start.startOffset + name.length;
  start.endLine = start.startLine;
  start.endColumn = start.startColumn + name.length;
  return start;
}

static Span node_span_or_previous(Parser *p, const AstNode *node) {
  return node != NULL ? node->span : token_span(p, &p->previous);
}

// `start`, ending where the last consumed token ends
static Span span_to_previous(Parser *p, Span start) {
  Span end = token_span(p, &p->previous);

  start.endOffset = end.endOffset;
  start.endLine = end.endLine;
  start.endColumn = end.endColumn;
  return start;
}

// A node from `start` to the last consumed token
static AstNode *new_node(Parser *p, NodeKind kind, Span start) {
  AstNode *node = astAlloc(kind, span_to_previous(p, start));
  node->broken = p->hadError && p->errorOffset >= start.startOffset;
  return node;
}

// A node for a part that the source leaves out, placed after the last token
// read
static AstNode *missingNode(Parser *p) {
  return new_node(p, NODE_ERROR, token_span(p, &p->previous));
}

static AstNode *parse_precedence(Parser *parser, Precedence precedence) {
  TRACELN("parser.parse_precedence(%d)", precedence);

  if (endsExpression(parser)) {
    error_at_current(parser, "Expect expression.");
    return missingNode(parser);
  }

  advance(parser);

  PrefixParseFn prefixRule = get_rule(parser->previous.type)->prefix;

  if (prefixRule == NULL) {
    parse_error(parser, "Expect expression.");
    return missingNode(parser);
  }

  bool canAssign = precedence <= PREC_ASSIGNMENT;
  AstNode *left = prefixRule(parser, canAssign);

  while (precedence <= get_rule(parser->current.type)->precedence) {
    advance(parser);
    InfixParseFn infixRule = get_rule(parser->previous.type)->infix;
    left = infixRule(parser, left, canAssign);
  }

  if (canAssign && match(parser, TOKEN_EQUAL)) {
    parse_error(parser, "Invalid assignment target.");
  }

  TRACELN("parser.parse_precedence() end");

  return left;
}

static AstNode *expression(Parser *parser) {
  TRACELN("parser.expression()");
  return parse_precedence(parser, PREC_ASSIGNMENT);
}

static void numberLiteralError(Parser *parser, NumberKind kind) {
  char min[NUMBER_STRING_MAX];
  char max[NUMBER_STRING_MAX];
  char message[128];

  formatNumber(kind, (NumberPayload){.i64 = numberKindMin(kind)}, min,
               sizeof(min));
  formatNumber(kind, (NumberPayload){.u64 = numberKindMax(kind)}, max,
               sizeof(max));
  snprintf(message, sizeof(message),
           "invalid %s literal, expected an integer from %s to %s.",
           numberKindInfo(kind)->name, min, max);
  parse_error(parser, message);
}

static void floatLiteralError(Parser *parser, NumberKind kind) {
  char max[NUMBER_STRING_MAX];
  char message[128];

  formatNumber(kind, (NumberPayload){.f64 = FLT_MAX}, max, sizeof(max));
  snprintf(message, sizeof(message),
           "invalid %s literal, expected a number up to %s.",
           numberKindInfo(kind)->name, max);
  parse_error(parser, message);
}

// A plain number is an integer that may be coerced to a kind that expects
// one. A decimal point or a suffix is an explicit choice, so it never
// coerces.
static AstNode *number(Parser *parser, bool canAssign) {
  (void)canAssign;

  const char *text = parser->previous.start;
  int length = parser->previous.length;

  NumberKind kind = NUMBER_KIND_I64;

  bool hasSuffix = parser->previous.type == TOKEN_NUMBER_SUFFIXED;
  bool hasPoint = false;

  int digitsLength = 0;

  while (digitsLength < length &&
         ((text[digitsLength] >= '0' && text[digitsLength] <= '9') ||
          text[digitsLength] == '.')) {
    hasPoint = hasPoint || text[digitsLength] == '.';
    digitsLength++;
  }

  if (hasPoint) {
    kind = NUMBER_KIND_F64;
  }

  if (hasSuffix) {
    char name[8] = {0};
    int nameLength = length - digitsLength;

    if (nameLength > 0 && nameLength < (int)sizeof(name)) {
      memcpy(name, text + digitsLength, (size_t)nameLength);
      if (name[0] >= 'A' && name[0] <= 'Z')
        name[0] = (char)(name[0] - 'A' + 'a');
    }

    numberKindFromName(name, nameLength, &kind);
  }

  bool isPlainInteger = !hasSuffix && !hasPoint;

  AstNode *node =
      new_node(parser, NODE_LITERAL, token_span(parser, &parser->previous));
  node->as.literal.kind = LITERAL_NUMBER;
  node->as.literal.as.number.kind = kind;
  node->as.literal.as.number.literalIsPlainInteger = isPlainInteger;

  if (isPlainInteger) {
    errno = 0;
    unsigned long long value = strtoull(text, NULL, 10);
    bool fits = errno == 0;

    node->as.literal.as.number.literalValue = value;
    node->as.literal.as.number.literalValueFits = fits;
    node->as.literal.as.number.as.u64 =
        fits && value <= numberKindMax(NUMBER_KIND_I64) ? value : 0;
    return node;
  }

  if (numberKindInfo(kind)->isFloat) {
    if (kind == NUMBER_KIND_F32) {
      float single = strtof(text, NULL);

      if (isinf(single))
        floatLiteralError(parser, kind);

      node->as.literal.as.number.as.f64 = single;
    } else {
      node->as.literal.as.number.as.f64 = strtod(text, NULL);
    }

    return node;
  }

  char digits[32];
  errno = 0;
  unsigned long long value = 0;
  bool valid =
      digitsLength > 0 && digitsLength < (int)sizeof(digits) && !hasPoint;

  if (valid) {
    memcpy(digits, text, (size_t)digitsLength);
    digits[digitsLength] = '\0';
    value = strtoull(digits, NULL, 10);
    valid = errno == 0 && value <= numberKindMax(kind);
  }

  if (!valid)
    numberLiteralError(parser, kind);

  node->as.literal.as.number.as.u64 = valid ? value : 0;
  return node;
}

/**
 * Builds a string literal node from the raw text between the quotes,
 * replacing escape sequences.
 *
 * `isInterp` is true for text from an interpolated string, where `{{` and
 * `}}` are literal braces and a single `}` is an error.
 */
static AstNode *stringLiteral(Parser *parser, const char *chars, int length,
                              bool isInterp, Span span) {
  AstNode *node = astAlloc(NODE_LITERAL, span);

  char *buffer = (char *)astAllocRaw((size_t)length + 1);
  int out = 0;

  for (int i = 0; i < length; i++) {
    if (chars[i] == '\\' && i + 1 < length) {
      i++;
      switch (chars[i]) {
      case 'n':
        buffer[out++] = '\n';
        break;
      case 'r':
        buffer[out++] = '\r';
        break;
      case 't':
        buffer[out++] = '\t';
        break;
      case '"':
        buffer[out++] = '"';
        break;
      case '\\':
        buffer[out++] = '\\';
        break;
      default: {
        char msg[48];
        snprintf(msg, sizeof(msg), "Invalid escape sequence: \\%c", chars[i]);
        parse_error(parser, msg);
        break;
      }
      }
    } else if (isInterp && (chars[i] == '{' || chars[i] == '}')) {
      // The scanner only leaves `{` in text doubled, so `{{` and `}}` are
      // literal braces and anything else is a single `}`.
      if (i + 1 < length && chars[i + 1] == chars[i]) {
        buffer[out++] = chars[i];
        i++;
      } else {
        parse_error(parser, "Single '}' in interpolated string. Write '}}' for "
                            "a literal '}'.");
      }
    } else {
      buffer[out++] = chars[i];
    }
  }

  buffer[out] = '\0';
  node->as.literal.kind = LITERAL_STRING;
  node->as.literal.as.string.chars = buffer;
  node->as.literal.as.string.length = out;

  return node;
}

static AstNode *string_(Parser *parser, bool canAssign) {
  (void)canAssign;

  // Drop the quotes: "text"
  return stringLiteral(parser, parser->previous.start + 1,
                       parser->previous.length - 2, false,
                       token_span(parser, &parser->previous));
}

// An interpolated string without placeholders: $"text"
static AstNode *interpString(Parser *parser, bool canAssign) {
  (void)canAssign;

  // Drop `$"` and `"`
  return stringLiteral(parser, parser->previous.start + 2,
                       parser->previous.length - 3, true,
                       token_span(parser, &parser->previous));
}

/**
 * Adds a literal text segment's node to `parts`, dropping the `skipStart`
 * leading and one trailing delimiter characters. Empty text is left out.
 */
static void interpText(Parser *parser, ArrayNodeData *parts, int skipStart) {
  Token token = parser->previous;
  int length = token.length - skipStart - 1;

  if (length > 0) {
    const char *text = token.start + skipStart;
    Span span =
        text_span(parser, text, length, token.line, token.column + skipStart);

    arrayNodeDataWrite(parts, stringLiteral(parser, text, length, true, span));
  }
}

// An interpolated string with placeholders: $"text{expr}text{expr}text"
static AstNode *interpolation(Parser *parser, bool canAssign) {
  (void)canAssign;

  Span start = token_span(parser, &parser->previous);
  int startLine = parser->previous.line;

  ArrayNodeData parts;
  arrayNodeDataInit(&parts);

  // `$"text{`
  interpText(parser, &parts, 2);

  for (;;) {
    if (check(parser, TOKEN_INTERP_MIDDLE) || check(parser, TOKEN_INTERP_END)) {
      error_at_current(parser, "Expect expression inside '{}'.");
      arrayNodeDataWrite(&parts, missingNode(parser));
    } else {
      arrayNodeDataWrite(&parts, expression(parser));
    }

    // `}text{`
    if (match(parser, TOKEN_INTERP_MIDDLE)) {
      interpText(parser, &parts, 1);
      continue;
    }

    // `}text"`
    if (match(parser, TOKEN_INTERP_END)) {
      noteString(parser, startLine, &parser->previous);
      interpText(parser, &parts, 1);
    } else {
      error_at_current(parser, "Expect '}' after placeholder expression.");
    }

    break;
  }

  AstNode *node = new_node(parser, NODE_INTERP_STRING, start);
  InterpStringNode *is = &node->as.interpString;

  is->count = parts.count;
  is->parts =
      (InterpPart *)astAllocRaw((size_t)parts.count * sizeof(InterpPart));

  for (int i = 0; i < parts.count; i++) {
    is->parts[i].expr = parts.data[i];
    is->parts[i].conversion = STRING_CONVERSION_UNDEFINED;
  }

  arrayNodeDataFree(&parts);

  return node;
}

static AstNode *literal(Parser *parser, bool canAssign) {
  (void)canAssign;

  AstNode *node =
      new_node(parser, NODE_LITERAL, token_span(parser, &parser->previous));

  switch (parser->previous.type) {
  case TOKEN_TRUE:
    node->as.literal.kind = LITERAL_BOOL;
    node->as.literal.as.boolean = true;
    break;
  case TOKEN_FALSE:
    node->as.literal.kind = LITERAL_BOOL;
    node->as.literal.as.boolean = false;
    break;
  default:
    break; // unreachable
  }

  return node;
}

// The rest of a tuple literal, after its first item and the `,` that follows
static AstNode *tuple(Parser *p, AstNode *first, Span start) {
  ArrayNodeData and;
  arrayNodeDataInit(&and);
  arrayNodeDataWrite(&and, first);

  // A tuple of one item has nothing after its `,`
  if (!check(p, TOKEN_RIGHT_PAREN)) {
    do {
      arrayNodeDataWrite(&and, expression(p));
    } while (match_next_item(p, TOKEN_RIGHT_PAREN));
  }

  if (and.count > MAX_TUPLE_ITEMS)
    parse_error(p, "Too many items in a tuple.");

  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after tuple items.");

  AstNode *node = new_node(p, NODE_TUPLE, start);
  node->as.tuple.count = and.count;
  node->as.tuple.items = (AstNode **)astAllocRaw(and.count * sizeof(AstNode *));
  memcpy(node->as.tuple.items, and.data, and.count * sizeof(AstNode *));

  arrayNodeDataFree(&and);

  return node;
}

static AstNode *grouping(Parser *p, bool canAssign) {
  (void)canAssign;

  Span start = token_span(p, &p->previous);

  // `()` is the unit value, not an empty grouping.
  if (match(p, TOKEN_RIGHT_PAREN)) {
    AstNode *unit = new_node(p, NODE_LITERAL, start);
    unit->as.literal.kind = LITERAL_UNIT;
    return unit;
  }

  AstNode *inner = expression(p);

  if (match(p, TOKEN_COMMA))
    return tuple(p, inner, start);

  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after expression.");

  AstNode *node = new_node(p, NODE_GROUPING, start);
  node->as.grouping.inner = inner;

  return node;
}

static AstNode *unary(Parser *p, bool canAssign) {
  (void)canAssign;

  Token op = p->previous;
  AstNode *operand = parse_precedence(p, PREC_UNARY);

  AstNode *node = new_node(p, NODE_UNARY, token_span(p, &op));
  node->as.unary.op = op;
  node->as.unary.operand = operand;

  return node;
}

static AstNode *variable(Parser *p, bool canAssign) {
  Token name = p->previous;

  if (canAssign && match(p, TOKEN_EQUAL)) {
    AstNode *value = expression(p);
    AstNode *node = new_node(p, NODE_ASSIGN, token_span(p, &name));
    node->as.assign.name = name;
    node->as.assign.nameSpan = token_span(p, &name);
    node->as.assign.value = value;

    return node;
  }

  AstNode *node = new_node(p, NODE_VARIABLE, token_span(p, &name));
  node->as.variable.name = name;
  node->as.variable.nameSpan = token_span(p, &name);

  return node;
}

// The `self` or `super` that starts a path. The `::` after it is read next
static AstNode *relativePath(Parser *p) {
  Token name = p->previous;
  name.type = TOKEN_IDENTIFIER;

  AstNode *node = new_node(p, NODE_VARIABLE, token_span(p, &name));
  node->as.variable.name = name;
  node->as.variable.nameSpan = token_span(p, &name);
  return node;
}

static AstNode *super_(Parser *p, bool canAssign) {
  (void)canAssign;

  if (!check(p, TOKEN_COLON_COLON)) {
    error_at_current(p, "Expect '::' after 'super'.");
    return missingNode(p);
  }

  return relativePath(p);
}

static AstNode *self_(Parser *p, bool canAssign) {
  (void)canAssign;

  // `self::name` is a path, and `self.name` reads the value
  if (check(p, TOKEN_COLON_COLON))
    return relativePath(p);

  AstNode *node = new_node(p, NODE_SELF, token_span(p, &p->previous));
  node->as.self_.keyword = p->previous;

  return node;
}

// A branch is an expression or a statement that leaves the branch. The ';' of
// `if (a) x; else y` belongs to the branch.
static AstNode *ifBranch(Parser *p) {
  if (match(p, TOKEN_RETURN))
    return returnStatement(p);
  if (match(p, TOKEN_BREAK))
    return breakStatement(p);
  if (match(p, TOKEN_CONTINUE))
    return continueStatement(p);
  if (match(p, TOKEN_WHILE))
    return whileStatement(p);
  if (match(p, TOKEN_FOR))
    return forStatement(p);

  AstNode *branch = expression(p);

  if (check(p, TOKEN_SEMICOLON) && tsPeek(p->tokens).type == TOKEN_ELSE)
    advance(p);

  return branch;
}

static AstNode *ifExpr(Parser *p, bool canAssign) {
  (void)canAssign;

  Span start = token_span(p, &p->previous);

  consume(p, TOKEN_LEFT_PAREN, "Expect '(' after 'if'.");

  AstNode *cond = expression(p);

  bool closed = check(p, TOKEN_RIGHT_PAREN);
  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after condition.");

  // With no ')' the condition can be half written
  if (!closed)
    cond->broken = true;

  AstNode *thenBranch = ifBranch(p);
  AstNode *elseBranch = NULL;

  if (match(p, TOKEN_ELSE)) {
    elseBranch = ifBranch(p);
  }

  AstNode *node = new_node(p, NODE_IF, start);
  node->as.if_.condition = cond;
  node->as.if_.thenBranch = thenBranch;
  node->as.if_.elseBranch = elseBranch;

  return node;
}

static AstNode *arrayLiteral(Parser *p, bool canAssign) {
  (void)canAssign;

  Token bracket = p->previous;

  ArrayNodeData and;
  arrayNodeDataInit(&and);

  TRACELN("arrayLiteral data initialized empty");

  if (!check(p, TOKEN_RIGHT_BRACKET)) {
    TRACELN("right bracket not found");

    do {
      AstNode *expr_node = expression(p);
      arrayNodeDataWrite(&and, expr_node);

    } while (match_next_item(p, TOKEN_RIGHT_BRACKET));
  }

  consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after array elements.");

  TRACELN("right bracket found");

  AstNode *node = new_node(p, NODE_ARRAY, token_span(p, &bracket));
  node->as.array.count = and.count;

  if (and.count > 0) {
    AstNode **items = (AstNode **)astAllocRaw(and.count * sizeof(AstNode *));
    memcpy(items, and.data, and.count * sizeof(AstNode *));
    node->as.array.items = items;
  } else {
    node->as.array.items = NULL;
  }

  arrayNodeDataFree(&and);

  return node;
}

static AstNode *binary(Parser *p, AstNode *left, bool canAssign) {
  (void)canAssign;

  Token op = p->previous;

  ParseRule *rule = get_rule(op.type);
  AstNode *right = parse_precedence(p, (Precedence)(rule->precedence + 1));

  AstNode *node = new_node(p, NODE_BINARY, node_span_or_previous(p, left));
  node->as.binary.op = op;
  node->as.binary.left = left;
  node->as.binary.right = right;

  return node;
}

static AstNode *and_(Parser *p, AstNode *left, bool canAssign) {
  (void)canAssign;

  AstNode *right = parse_precedence(p, PREC_AND);

  AstNode *node = new_node(p, NODE_AND, node_span_or_previous(p, left));
  node->as.logical.left = left;
  node->as.logical.right = right;

  return node;
}

static AstNode *or_(Parser *p, AstNode *left, bool canAssign) {
  (void)canAssign;

  AstNode *right = parse_precedence(p, PREC_OR);

  AstNode *node = new_node(p, NODE_OR, node_span_or_previous(p, left));
  node->as.logical.left = left;
  node->as.logical.right = right;

  return node;
}

static AstNode *or_else(Parser *p, AstNode *left, bool canAssign) {
  (void)canAssign;

  AstNode *right = parse_precedence(p, PREC_OR);

  AstNode *node = new_node(p, NODE_OR_ELSE, node_span_or_previous(p, left));
  node->as.logical.left = left;
  node->as.logical.right = right;

  return node;
}

/**
 * `expr as Type` -- an explicit conversion between number types, e.g.
 * `value as u8`. The right side is a type, not an expression, so this rule
 * parses it with parseType(). Cast binds looser than arithmetic, comparison,
 * and unary, so `-1 as u8` is `(-1) as u8` and `2 * 3 as u8` is
 * `(2 * 3) as u8`. Wrap the operand in parentheses to cast just a part of
 * an expression, e.g. `a + (b as u8)`.
 */
static AstNode *cast_(Parser *p, AstNode *left, bool canAssign) {
  (void)canAssign;

  Token as = p->previous;
  AstNode *type = parseType(p);

  AstNode *node = new_node(p, NODE_CAST, node_span_or_previous(p, left));
  node->as.cast.expr = left;
  node->as.cast.type = type;
  node->as.cast.as = as;
  node->as.cast.target = NUMBER_KIND_F64; // set by the type checker
  return node;
}

static AstNode *call(Parser *p, AstNode *left, bool canAssign) {
  (void)canAssign;

  AstNode *argBuf[256];
  int argCount = 0;

  if (!check(p, TOKEN_RIGHT_PAREN)) {
    do {
      if (argCount >= 255) {
        error_at_current(p, "Can't have more than 255 arguments.");
      }

      AstNode *arg = expression(p);

      if (argCount < 255)
        argBuf[argCount++] = arg;
    } while (match_next_item(p, TOKEN_RIGHT_PAREN));
  }

  Token paren = p->current;

  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after arguments.");

  AstNode **args = NULL;

  if (argCount > 0) {
    args = (AstNode **)astAllocRaw(argCount * sizeof(AstNode *));
    memcpy(args, argBuf, argCount * sizeof(AstNode *));
  }

  if (left->kind == NODE_GET)
    left->as.get.isCalled = true;

  AstNode *node = new_node(p, NODE_CALL, node_span_or_previous(p, left));
  node->as.call.callee = left;
  node->as.call.paren = paren;
  node->as.call.args = args;
  node->as.call.argCount = argCount;

  return node;
}

// The name after a `::`: a variant, or something a module declares. Which one
// is not known until the names are looked up, so it is read as a variant.
static AstNode *variantAccess(Parser *p, AstNode *left, bool canAssign) {
  // `shop::Shape::Rect` is read as `shop::Shape` first
  if (left->kind == NODE_VARIANT) {
    Token path = joinPath(left->as.variant.owner, left->as.variant.name);
    Span span = left->span;

    left = new_node(p, NODE_VARIABLE, span);
    left->span = span;
    left->as.variable.name = path;
    left->as.variable.nameSpan = token_span(p, &path);
  }

  if (left->kind != NODE_VARIABLE)
    parse_error(p, "Expect an enum name before '::'.");

  // `Source::[i64]` gives a trait its type arguments
  if (left->kind == NODE_VARIABLE && check(p, TOKEN_LEFT_BRACKET)) {
    AstNode *argBuf[255];
    int count = parseTraitArguments(p, argBuf);

    if (count > 0 && !p->panicMode) {
      left->as.variable.typeArgs =
          (AstNode **)astAllocRaw(count * sizeof(AstNode *));
      memcpy(left->as.variable.typeArgs, argBuf, count * sizeof(AstNode *));
      left->as.variable.typeArgCount = count;
    }

    left->span = span_to_previous(p, left->span);

    return left;
  }

  Token name = consumePathName(p, "Expect variant name after '::'.");

  if (canAssign && left->kind == NODE_VARIABLE && match(p, TOKEN_EQUAL)) {
    Token path = joinPath(left->as.variable.name, name);
    AstNode *value = expression(p);
    AstNode *node = new_node(p, NODE_ASSIGN, left->span);

    node->as.assign.name = path;
    node->as.assign.nameSpan = token_span(p, &path);
    node->as.assign.value = value;
    return node;
  }

  // Without a name on the left, the rest of the path means nothing
  if (left->kind != NODE_VARIABLE)
    return missingNode(p);

  AstNode *node = new_node(p, NODE_VARIANT, node_span_or_previous(p, left));

  node->as.variant.owner = left->as.variable.name;
  node->as.variant.ownerSpan =
      name_span_at_start(left->span, left->as.variable.name);
  node->as.variant.name = name;
  node->as.variant.nameSpan = token_span(p, &name);
  return node;
}

static AstNode *dot(Parser *p, AstNode *left, bool canAssign) {
  Token name;

  // A number is the position of a tuple item
  if (match(p, TOKEN_NUMBER_SUFFIXED)) {
    parse_error(p, "A tuple position can't have a suffix.");
    name = p->previous;
  } else if (match(p, TOKEN_NUMBER)) {
    name = p->previous;
  } else {
    name = consumeMemberName(p, "Expect property name after '.'.");
  }

  if (canAssign && match(p, TOKEN_EQUAL)) {
    AstNode *value = expression(p);
    AstNode *node = new_node(p, NODE_SET, node_span_or_previous(p, left));
    node->as.set.object = left;
    node->as.set.name = name;
    node->as.set.nameSpan = token_span(p, &name);
    node->as.set.value = value;
    return node;
  }

  AstNode *node = new_node(p, NODE_GET, node_span_or_previous(p, left));
  node->as.get.object = left;
  node->as.get.name = name;
  node->as.get.nameSpan = token_span(p, &name);
  return node;
}

static AstNode *struct_(Parser *p, AstNode *name, bool canAssign) {
  (void)canAssign;

  bool isVariant = name != NULL && name->kind == NODE_VARIANT;
  bool isStructName =
      name != NULL && (name->kind == NODE_VARIABLE || isVariant);

  if (!isStructName) {
    parse_error(p, "Only a struct name can be initialized with '{'.");
  }

  StructInitFieldNode fieldBuf[256];
  int fieldCount = 0;

  if (!check(p, TOKEN_RIGHT_BRACE)) {
    do {
      // Trailing comma
      if (check(p, TOKEN_RIGHT_BRACE))
        break;

      if (fieldCount >= 255) {
        error_at_current(p, "Can't have more than 255 fields.");
      }

      Token fieldName = consumeName(p, "Expect field name.");

      for (int i = 0; i < fieldCount; i++) {
        if (fieldBuf[i].name.length == fieldName.length &&
            memcmp(fieldBuf[i].name.start, fieldName.start,
                   (size_t)fieldName.length) == 0) {
          parse_error(p, "Duplicate field in struct initializer.");
          break;
        }
      }

      AstNode *value;

      if (check(p, TOKEN_COMMA) || check(p, TOKEN_RIGHT_BRACE)) {
        // `Point { x }` is `Point { x: x }`
        value = new_node(p, NODE_VARIABLE, token_span(p, &fieldName));
        value->as.variable.name = fieldName;
        value->as.variable.nameSpan = token_span(p, &fieldName);
      } else {
        consume(p, TOKEN_COLON, "Expect ':' after field name.");
        value = expression(p);
      }

      if (fieldCount < 255) {
        fieldBuf[fieldCount].name = fieldName;
        fieldBuf[fieldCount].nameSpan = token_span(p, &fieldName);
        fieldBuf[fieldCount].value = value;
        fieldBuf[fieldCount].position = fieldCount;
        fieldCount++;
      }
    } while (match(p, TOKEN_COMMA));
  }

  consume(p, TOKEN_RIGHT_BRACE, "Expect '}' after struct initializer.");

  if (!isStructName)
    return name;

  Token name_token =
      isVariant ? name->as.variant.owner : name->as.variable.name;

  StructInitFieldNode *fields = NULL;
  if (fieldCount > 0) {
    fields = (StructInitFieldNode *)astAllocRaw(fieldCount *
                                                sizeof(StructInitFieldNode));
    memcpy(fields, fieldBuf, fieldCount * sizeof(StructInitFieldNode));
  }

  AstNode *node = new_node(p, NODE_STRUCT_INIT, node_span_or_previous(p, name));
  node->as.structInit.name = name_token;
  node->as.structInit.nameSpan =
      isVariant ? name->as.variant.ownerSpan : name->as.variable.nameSpan;
  node->as.structInit.variant = isVariant ? name : NULL;
  node->as.structInit.fields = fields;
  node->as.structInit.fieldCount = fieldCount;

  return node;
}

static AstNode *index_(Parser *p, AstNode *left, bool canAssign) {
  Token bracket = p->previous;
  AstNode *index = expression(p);
  consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after index.");

  if (canAssign && match(p, TOKEN_EQUAL)) {
    AstNode *value = expression(p);
    AstNode *node = new_node(p, NODE_INDEX_SET, node_span_or_previous(p, left));
    node->as.indexSet.object = left;
    node->as.indexSet.index = index;
    node->as.indexSet.value = value;
    node->as.indexSet.bracket = bracket;
    return node;
  }

  AstNode *node = new_node(p, NODE_INDEX_GET, node_span_or_previous(p, left));
  node->as.indexGet.object = left;
  node->as.indexGet.index = index;
  node->as.indexGet.bracket = bracket;
  return node;
}

static ParseRule rules[] = {
    [TOKEN_LEFT_PAREN] = {grouping, call, PREC_CALL},
    [TOKEN_RIGHT_PAREN] = {NULL, NULL, PREC_NONE},
    [TOKEN_LEFT_BRACE] = {blockExpr, struct_, PREC_CALL},
    [TOKEN_RIGHT_BRACE] = {NULL, NULL, PREC_NONE},
    [TOKEN_LEFT_BRACKET] = {arrayLiteral, index_, PREC_CALL},
    [TOKEN_RIGHT_BRACKET] = {NULL, NULL, PREC_NONE},
    [TOKEN_COMMA] = {NULL, NULL, PREC_NONE},
    [TOKEN_COLON] = {NULL, NULL, PREC_NONE},
    [TOKEN_COLON_COLON] = {NULL, variantAccess, PREC_CALL},
    [TOKEN_DOT] = {NULL, dot, PREC_CALL},
    [TOKEN_MINUS] = {unary, binary, PREC_TERM},
    [TOKEN_PLUS] = {NULL, binary, PREC_TERM},
    [TOKEN_SEMICOLON] = {NULL, NULL, PREC_NONE},
    [TOKEN_SLASH] = {NULL, binary, PREC_FACTOR},
    [TOKEN_STAR] = {NULL, binary, PREC_FACTOR},
    [TOKEN_BANG] = {unary, NULL, PREC_NONE},
    [TOKEN_BANG_EQUAL] = {NULL, binary, PREC_EQUALITY},
    [TOKEN_EQUAL] = {NULL, NULL, PREC_NONE},
    [TOKEN_EQUAL_EQUAL] = {NULL, binary, PREC_EQUALITY},
    [TOKEN_GREATER] = {NULL, binary, PREC_COMPARISON},
    [TOKEN_GREATER_EQUAL] = {NULL, binary, PREC_COMPARISON},
    [TOKEN_LESS] = {NULL, binary, PREC_COMPARISON},
    [TOKEN_LESS_EQUAL] = {NULL, binary, PREC_COMPARISON},
    [TOKEN_IDENTIFIER] = {variable, NULL, PREC_NONE},
    [TOKEN_STRING] = {string_, NULL, PREC_NONE},
    [TOKEN_NUMBER] = {number, NULL, PREC_NONE},
    [TOKEN_NUMBER_SUFFIXED] = {number, NULL, PREC_NONE},
    [TOKEN_INTERP_STRING] = {interpString, NULL, PREC_NONE},
    [TOKEN_INTERP_START] = {interpolation, NULL, PREC_NONE},
    [TOKEN_INTERP_MIDDLE] = {NULL, NULL, PREC_NONE},
    [TOKEN_INTERP_END] = {NULL, NULL, PREC_NONE},
    [TOKEN_AND] = {NULL, and_, PREC_AND},
    [TOKEN_STRUCT] = {NULL, NULL, PREC_NONE},
    [TOKEN_IMPL] = {NULL, NULL, PREC_NONE},
    [TOKEN_ELSE] = {NULL, NULL, PREC_NONE},
    [TOKEN_ENUM] = {NULL, NULL, PREC_NONE},
    [TOKEN_MATCH] = {matchExpr, NULL, PREC_NONE},
    [TOKEN_USE] = {NULL, NULL, PREC_NONE},
    [TOKEN_MODULE] = {NULL, NULL, PREC_NONE},
    [TOKEN_SUPER] = {super_, NULL, PREC_NONE},
    [TOKEN_FALSE] = {literal, NULL, PREC_NONE},
    [TOKEN_FOR] = {NULL, NULL, PREC_NONE},
    [TOKEN_FUN] = {lambda, NULL, PREC_NONE},
    [TOKEN_IF] = {ifExpr, NULL, PREC_NONE},
    [TOKEN_OR] = {NULL, or_, PREC_OR},
    [TOKEN_QUESTION_QUESTION] = {NULL, or_else, PREC_OR},
    [TOKEN_RETURN] = {NULL, NULL, PREC_NONE},
    [TOKEN_SELF] = {self_, NULL, PREC_NONE},
    [TOKEN_TRUE] = {literal, NULL, PREC_NONE},
    [TOKEN_VAR] = {NULL, NULL, PREC_NONE},
    [TOKEN_LET] = {NULL, NULL, PREC_NONE},
    [TOKEN_PUB] = {NULL, NULL, PREC_NONE},
    [TOKEN_WHILE] = {NULL, NULL, PREC_NONE},
    [TOKEN_MODULO] = {NULL, binary, PREC_FACTOR},
    [TOKEN_AS] = {NULL, cast_, PREC_TERM},
    [TOKEN_BREAK] = {NULL, NULL, PREC_NONE},
    [TOKEN_CONTINUE] = {NULL, NULL, PREC_NONE},
    [TOKEN_ERROR] = {NULL, NULL, PREC_NONE},
    [TOKEN_EOF] = {NULL, NULL, PREC_NONE},
};

static ParseRule *get_rule(TokenType type) { return &rules[type]; }

static AstNode *finishExpressionStatement(Parser *p, AstNode *expr, Span start);

// Whether the upcoming token starts an expression rather than a declaration or
// statement. `fun` starts a lambda only when `(` follows; a declaration always
// has a name there.
static bool isExpressionStart(Parser *p) {
  if (p->current.type == TOKEN_FUN)
    return tsPeek(p->tokens).type == TOKEN_LEFT_PAREN;
  return get_rule(p->current.type)->prefix != NULL;
}

// Parses an expression at the start of a statement. An `if`, `match` or block
// ends the statement, so a following '{' or '(' starts a new one.
static AstNode *statementExpression(Parser *p) {
  if (match(p, TOKEN_IF))
    return ifExpr(p, false);
  if (match(p, TOKEN_MATCH))
    return matchExpr(p, false);
  if (match(p, TOKEN_LEFT_BRACE))
    return blockExpr(p, false);
  return expression(p);
}

// Parses the items of a block after its '{'. An expression directly before the
// '}' is the block's value.
static BlockNode parseBlock(Parser *p) {
  Span open = token_span(p, &p->previous);
  int indent = p->previousLineColumn;

  p->blockDepth++;
  int capacity = 8, count = 0;
  AstNode **buf = (AstNode **)malloc(capacity * sizeof(AstNode *));
  AstNode *tailNode = NULL;

  int outerIndent = p->statementIndent;

  while (!atBodyEnd(p, indent)) {
    AstNode *node;
    const char *itemStart = p->current.start;
    p->statementIndent = p->lineColumn;

    if (isExpressionStart(p)) {
      Span start = token_span(p, &p->current);
      AstNode *expr = statementExpression(p);

      if (check(p, TOKEN_RIGHT_BRACE)) {
        tailNode = expr;
        break;
      }

      node = finishExpressionStatement(p, expr, start);
    } else {
      node = declaration(p);
    }

    if (count >= capacity) {
      capacity *= 2;
      buf = (AstNode **)realloc(buf, capacity * sizeof(AstNode *));
    }

    buf[count++] = node;

    if (p->panicMode)
      synchronize(p);

    skipIfStuck(p, itemStart);
  }

  p->statementIndent = outerIndent;
  closeBody(p, indent, "Expect '}' after block.");

  AstNode **stmts = NULL;

  if (count > 0) {
    stmts = (AstNode **)astAllocRaw(count * sizeof(AstNode *));
    memcpy(stmts, buf, count * sizeof(AstNode *));
  }

  free(buf);

  BlockNode block;
  block.stmts = stmts;
  block.count = count;
  block.value = tailNode;
  block.span = span_to_previous(p, open);

  p->blockDepth--;

  return block;
}

static AstNode *breakStatement(Parser *p) {
  Token token = p->previous;

  consume(p, TOKEN_SEMICOLON, "Expect ';' after break.");

  AstNode *node = new_node(p, NODE_BREAK, token_span(p, &token));
  node->as.break_.token = token;

  return node;
}

static AstNode *continueStatement(Parser *p) {
  Token token = p->previous;

  consume(p, TOKEN_SEMICOLON, "Expect ';' after continue.");

  AstNode *node = new_node(p, NODE_CONTINUE, token_span(p, &token));
  node->as.continue_.token = token;

  return node;
}

// Ends an expression used as a statement. A block-like expression, or one whose
// last token is the ';' of a branch statement, is already terminated. An `if`,
// `match` or block keeps its own node so its value is discarded.
static AstNode *finishExpressionStatement(Parser *p, AstNode *expr,
                                          Span start) {
  TokenType last = p->previous.type;

  if (last == TOKEN_RIGHT_BRACE || last == TOKEN_SEMICOLON) {
    match(p, TOKEN_SEMICOLON);
  } else if (!match(p, TOKEN_SEMICOLON)) {
    parse_error(p, "Expect ';' after expression.");
  }

  if (expr != NULL && (expr->kind == NODE_IF || expr->kind == NODE_MATCH ||
                       expr->kind == NODE_BLOCK))
    return expr;

  AstNode *node = new_node(p, NODE_EXPR_STMT, start);
  node->as.exprStmt.expr = expr;

  return node;
}

static AstNode *expressionStatement(Parser *p) {
  Span start = token_span(p, &p->current);
  AstNode *expr = statementExpression(p);

  return finishExpressionStatement(p, expr, start);
}

static AstNode *whileStatement(Parser *p) {
  Span start = token_span(p, &p->previous);
  consume(p, TOKEN_LEFT_PAREN, "Expect '(' after 'while'.");
  AstNode *cond = expression(p);
  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after condition.");
  AstNode *body = statement(p);

  AstNode *node = new_node(p, NODE_WHILE, start);
  node->as.while_.condition = cond;
  node->as.while_.body = body;
  return node;
}

static AstNode *forStatement(Parser *p) {
  Span start = token_span(p, &p->previous);
  consume(p, TOKEN_LEFT_PAREN, "Expect '(' after 'for'.");

  AstNode *init = NULL;
  if (match(p, TOKEN_SEMICOLON)) {
    // no initialiser
  } else if (match(p, TOKEN_VAR)) {
    init = varDeclaration(p, /*isMutable=*/true);
  } else if (match(p, TOKEN_LET)) {
    init = varDeclaration(p, /*isMutable=*/false);
  } else {
    init = expressionStatement(p);
  }

  AstNode *cond = NULL;
  if (!check(p, TOKEN_SEMICOLON))
    cond = expression(p);
  consume(p, TOKEN_SEMICOLON, "Expect ';' after loop condition.");

  AstNode *incr = NULL;
  if (!check(p, TOKEN_RIGHT_PAREN))
    incr = expression(p);
  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after for clauses.");

  AstNode *body = statement(p);

  if (cond == NULL) {
    // A missing condition is `true`, written where the `for` is
    cond = astAlloc(NODE_LITERAL, start);
    cond->as.literal.kind = LITERAL_BOOL;
    cond->as.literal.as.boolean = true;
  }

  AstNode *loop = new_node(p, NODE_FOR, start);
  loop->as.for_.init = init;
  loop->as.for_.condition = cond;
  loop->as.for_.body = body;
  loop->as.for_.increment = incr;
  return loop;
}

static AstNode *blockExpr(Parser *p, bool canAssign) {
  (void)canAssign;
  Span start = token_span(p, &p->previous);
  BlockNode block = parseBlock(p);
  AstNode *node = new_node(p, NODE_BLOCK, start);
  node->as.block = block;
  return node;
}

static AstNode *returnStatement(Parser *p) {
  Span start = token_span(p, &p->previous);
  AstNode *value = NULL;
  if (!check(p, TOKEN_SEMICOLON))
    value = expression(p);
  consume(p, TOKEN_SEMICOLON, "Expect ';' after return value.");
  AstNode *node = new_node(p, NODE_RETURN, start);
  node->as.return_.value = value;
  return node;
}

static AstNode *statement(Parser *p) {
  if (match(p, TOKEN_WHILE))
    return whileStatement(p);
  if (match(p, TOKEN_FOR))
    return forStatement(p);
  if (match(p, TOKEN_RETURN))
    return returnStatement(p);
  if (match(p, TOKEN_BREAK))
    return breakStatement(p);
  if (match(p, TOKEN_CONTINUE))
    return continueStatement(p);
  return expressionStatement(p);
}

// A tuple type, after its `(`
static AstNode *parseTupleType(Parser *p) {
  Span start = token_span(p, &p->previous);

  ArrayNodeData and;
  arrayNodeDataInit(&and);
  arrayNodeDataWrite(&and, parseType(p));

  consume(p, TOKEN_COMMA, "Expect ',' after the first type of a tuple type.");

  // A tuple type of one item has nothing after its `,`
  if (!check(p, TOKEN_RIGHT_PAREN)) {
    do {
      arrayNodeDataWrite(&and, parseType(p));
    } while (match_next_item(p, TOKEN_RIGHT_PAREN));
  }

  if (and.count > MAX_TUPLE_ITEMS)
    parse_error(p, "Too many types in a tuple type.");

  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after tuple type.");

  AstNode *node = new_node(p, NODE_TYPE_TUPLE, start);
  node->as.typeTuple.count = and.count;
  node->as.typeTuple.itemTypes =
      (AstNode **)astAllocRaw(and.count * sizeof(AstNode *));
  memcpy(node->as.typeTuple.itemTypes, and.data, and.count * sizeof(AstNode *));

  arrayNodeDataFree(&and);

  return node;
}

static AstNode *parseType(Parser *p) {
  if (match(p, TOKEN_LEFT_PAREN))
    return parseTupleType(p);

  // `fun name` declares a function, so it is not read as a function type
  if (check(p, TOKEN_FUN) && tsPeek(p->tokens).type != TOKEN_IDENTIFIER &&
      match(p, TOKEN_FUN)) {
    Span start = token_span(p, &p->previous);
    consume(p, TOKEN_LEFT_PAREN, "Expect '(' after 'fun' in function type.");

    ArrayNodeData paramTypes;
    arrayNodeDataInit(&paramTypes);

    if (!check(p, TOKEN_RIGHT_PAREN)) {
      do {
        arrayNodeDataWrite(&paramTypes, parseType(p));
      } while (match_next_item(p, TOKEN_RIGHT_PAREN));
    }

    consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after function type parameters.");

    consume(p, TOKEN_FAT_ARROW, "Expect '=>' after function type parameters.");

    AstNode *returnType = parseType(p);

    AstNode *node = new_node(p, NODE_TYPE_FUNCTION, start);
    node->as.typeFunction.paramCount = paramTypes.count;

    if (paramTypes.count > 0) {
      AstNode **types =
          (AstNode **)astAllocRaw(paramTypes.count * sizeof(AstNode *));
      memcpy(types, paramTypes.data, paramTypes.count * sizeof(AstNode *));
      node->as.typeFunction.paramTypes = types;
    } else {
      node->as.typeFunction.paramTypes = NULL;
    }

    node->as.typeFunction.returnType = returnType;

    arrayNodeDataFree(&paramTypes);
    return node;
  }

  if (match(p, TOKEN_LEFT_BRACKET)) {
    Span start = token_span(p, &p->previous);
    AstNode *elementType = parseType(p);

    if (match(p, TOKEN_SEMICOLON)) {
      AstNode *length = expression(p);

      consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after array length.");

      AstNode *node = new_node(p, NODE_TYPE_ARRAY, start);
      node->as.typeArray.elementType = elementType;
      node->as.typeArray.length = length;
      return node;
    }

    consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after list element type.");

    AstNode *node = new_node(p, NODE_TYPE_LIST, start);
    node->as.typeList.elementType = elementType;
    return node;
  }

  if (!atRelativePath(p) && (!check(p, TOKEN_IDENTIFIER) || isNextCall(p) ||
                             startsStatementLine(p))) {
    error_at_current(p, "Expect type name.");
    return missingNode(p);
  }

  Token name = consumePath(p, "Expect type name.");

  AstNode **genericArgs = NULL;
  int genericArgCount = 0;

  if (match(p, TOKEN_LEFT_BRACKET)) {
    ArrayNodeData and;
    arrayNodeDataInit(&and);

    do {
      arrayNodeDataWrite(&and, parseType(p));
    } while (match_next_item(p, TOKEN_RIGHT_BRACKET));

    consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after generic arguments.");

    genericArgCount = and.count;
    if (and.count > 0) {
      genericArgs = (AstNode **)astAllocRaw(and.count * sizeof(AstNode *));
      memcpy(genericArgs, and.data, and.count * sizeof(AstNode *));
    }

    arrayNodeDataFree(&and);
  }

  AstNode *node = new_node(p, NODE_TYPE, token_span(p, &name));
  node->as.type_.name = name;
  node->as.type_.nameSpan = token_span(p, &name);
  node->as.type_.genericArgs = genericArgs;
  node->as.type_.genericArgCount = genericArgCount;
  return node;
}

static AstNode *pattern(Parser *p);

// The rest of a struct pattern, after its `{`
static AstNode *structPattern(Parser *p, Token name) {
  PatternFieldNode fieldBuf[256];
  int fieldCount = 0;

  if (!check(p, TOKEN_RIGHT_BRACE)) {
    do {
      // Trailing comma
      if (check(p, TOKEN_RIGHT_BRACE))
        break;

      if (fieldCount >= 255) {
        error_at_current(p, "Can't have more than 255 fields.");
      }

      Token fieldName = consumeName(p, "Expect field name.");

      for (int i = 0; i < fieldCount; i++) {
        if (fieldBuf[i].name.length == fieldName.length &&
            memcmp(fieldBuf[i].name.start, fieldName.start,
                   (size_t)fieldName.length) == 0) {
          parse_error(p, "Duplicate field in struct pattern.");
          break;
        }
      }

      AstNode *fieldPattern;

      if (match(p, TOKEN_COLON)) {
        fieldPattern = pattern(p);
      } else {
        // `Point { x }` is `Point { x: x }`
        fieldPattern =
            new_node(p, NODE_PATTERN_NAME, token_span(p, &fieldName));
        fieldPattern->as.patternName.name = fieldName;
      }

      if (fieldCount < 255) {
        fieldBuf[fieldCount].name = fieldName;
        fieldBuf[fieldCount].nameSpan = token_span(p, &fieldName);
        fieldBuf[fieldCount].pattern = fieldPattern;
        fieldCount++;
      }
    } while (match(p, TOKEN_COMMA));
  }

  consume(p, TOKEN_RIGHT_BRACE, "Expect '}' after struct pattern.");

  PatternFieldNode *fields = NULL;
  if (fieldCount > 0) {
    fields =
        (PatternFieldNode *)astAllocRaw(fieldCount * sizeof(PatternFieldNode));
    memcpy(fields, fieldBuf, fieldCount * sizeof(PatternFieldNode));
  }

  AstNode *node = new_node(p, NODE_PATTERN_STRUCT, token_span(p, &name));
  node->as.patternStruct.name = name;
  node->as.patternStruct.nameSpan = token_span(p, &name);
  node->as.patternStruct.fields = fields;
  node->as.patternStruct.fieldCount = fieldCount;

  return node;
}

// The rest of a tuple pattern, after its `(`
static AstNode *tuplePattern(Parser *p) {
  Span start = token_span(p, &p->previous);
  ArrayNodeData and;
  arrayNodeDataInit(&and);

  if (check(p, TOKEN_RIGHT_PAREN)) {
    error_at_current(p, "A tuple pattern needs at least one item.");
  } else {
    arrayNodeDataWrite(&and, pattern(p));

    if (!match(p, TOKEN_COMMA)) {
      error_at_current(p,
                       "Expect ',' after the first item of a tuple pattern.");
    } else if (!check(p, TOKEN_RIGHT_PAREN)) {
      do {
        arrayNodeDataWrite(&and, pattern(p));
      } while (match_next_item(p, TOKEN_RIGHT_PAREN));
    }
  }

  if (and.count > MAX_TUPLE_ITEMS)
    parse_error(p, "Too many items in a tuple pattern.");

  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after tuple pattern items.");

  AstNode *node = new_node(p, NODE_PATTERN_TUPLE, start);
  node->as.patternTuple.count = and.count;
  node->as.patternTuple.items =
      (AstNode **)astAllocRaw(and.count * sizeof(AstNode *));
  if (and.count > 0)
    memcpy(node->as.patternTuple.items, and.data,
           and.count * sizeof(AstNode *));

  arrayNodeDataFree(&and);

  return node;
}

// The rest of an array pattern, after its `[`
static AstNode *arrayPattern(Parser *p) {
  Span start = token_span(p, &p->previous);
  ArrayNodeData and;
  arrayNodeDataInit(&and);
  bool hasRest = false;

  if (!check(p, TOKEN_RIGHT_BRACKET)) {
    do {
      // Trailing comma
      if (check(p, TOKEN_RIGHT_BRACKET))
        break;

      if (match(p, TOKEN_DOT_DOT)) {
        hasRest = true;
        break;
      }

      arrayNodeDataWrite(&and, pattern(p));
    } while (match(p, TOKEN_COMMA));
  }

  if (and.count > MAX_ARRAY_PATTERN_ITEMS)
    parse_error(p, "Too many items in an array pattern.");

  if (hasRest) {
    match(p, TOKEN_COMMA);
    consume(p, TOKEN_RIGHT_BRACKET,
            "A '..' has to be the last item of an array pattern.");
  } else {
    consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after array pattern items.");
  }

  AstNode *node = new_node(p, NODE_PATTERN_ARRAY, start);
  node->as.patternArray.count = and.count;
  node->as.patternArray.items =
      (AstNode **)astAllocRaw(and.count * sizeof(AstNode *));
  if (and.count > 0)
    memcpy(node->as.patternArray.items, and.data,
           and.count * sizeof(AstNode *));
  node->as.patternArray.hasRest = hasRest;
  node->as.patternArray.checkLength = false;

  arrayNodeDataFree(&and);

  return node;
}

// A number (that may start with `-`), a plain string, `true` or
// `false`.
static AstNode *literalPattern(Parser *p) {
  Span start = token_span(p, &p->current);
  AstNode *value = parse_precedence(p, PREC_UNARY);

  bool isLiteral =
      (value->kind == NODE_LITERAL ||
       (value->kind == NODE_UNARY && value->as.unary.op.type == TOKEN_MINUS &&
        value->as.unary.operand->kind == NODE_LITERAL &&
        value->as.unary.operand->as.literal.kind == LITERAL_NUMBER));

  if (!isLiteral) {
    parse_error(p, "Expect a number, string or bool literal in a pattern.");
    return missingNode(p);
  }

  AstNode *node = new_node(p, NODE_PATTERN_LITERAL, start);
  node->as.patternLiteral.value = value;
  return node;
}

static bool atLiteralPattern(Parser *p) {
  return check(p, TOKEN_NUMBER) || check(p, TOKEN_NUMBER_SUFFIXED) ||
         check(p, TOKEN_STRING) || check(p, TOKEN_TRUE) ||
         check(p, TOKEN_FALSE) || check(p, TOKEN_MINUS);
}

// The values of a variant pattern, after its `(` or `{`
static void variantPatternValues(Parser *p, AstNode *node, bool isNamed) {
  TokenType close = isNamed ? TOKEN_RIGHT_BRACE : TOKEN_RIGHT_PAREN;
  Token nameBuf[255];
  Span nameSpanBuf[255];
  AstNode *itemBuf[255];
  int count = 0;

  if (check(p, close))
    error_at_current(p, "A variant pattern needs at least one value.");

  while (!check(p, close) && !is_at_end(p)) {
    if (count >= 255) {
      error_at_current(p, "Can't have more than 255 values in a variant.");
      break;
    }

    Token valueName = {0};
    AstNode *item;

    if (isNamed) {
      valueName = consumeName(p, "Expect value name.");

      for (int i = 0; i < count; i++) {
        if (tokensEqual(&nameBuf[i], &valueName)) {
          parse_error(p, "Duplicate value in variant pattern.");
          break;
        }
      }

      if (match(p, TOKEN_COLON)) {
        item = pattern(p);
      } else {
        // `Shape::Rect { width }` is `Shape::Rect { width: width }`
        item = new_node(p, NODE_PATTERN_NAME, token_span(p, &valueName));
        item->as.patternName.name = valueName;
      }
    } else {
      item = pattern(p);
    }

    nameBuf[count] = valueName;
    nameSpanBuf[count] = isNamed ? token_span(p, &valueName) : (Span){0};
    itemBuf[count++] = item;

    if (!match(p, TOKEN_COMMA))
      break;
  }

  consume(p, close,
          isNamed ? "Expect '}' after variant pattern values."
                  : "Expect ')' after variant pattern values.");

  PatternVariantNode *pv = &node->as.patternVariant;

  pv->itemCount = count;
  pv->isNamed = isNamed;
  pv->items =
      (AstNode **)astAllocRaw((count > 0 ? count : 1) * sizeof(AstNode *));
  memcpy(pv->items, itemBuf, count * sizeof(AstNode *));

  if (isNamed) {
    pv->itemNames =
        (Token *)astAllocRaw((count > 0 ? count : 1) * sizeof(Token));
    memcpy(pv->itemNames, nameBuf, count * sizeof(Token));
    pv->itemNameSpans =
        (Span *)astAllocRaw((count > 0 ? count : 1) * sizeof(Span));
    memcpy(pv->itemNameSpans, nameSpanBuf, count * sizeof(Span));
  }
}

// The rest of a variant pattern, after its enum name and `::`
static AstNode *variantPattern(Parser *p, Token owner) {
  Token name = consumePathName(p, "Expect variant name after '::'.");

  while (match(p, TOKEN_COLON_COLON)) {
    owner = joinPath(owner, name);
    name = consumePathName(p, "Expect variant name after '::'.");
  }

  AstNode *variant = new_node(p, NODE_VARIANT, token_span(p, &owner));
  variant->as.variant.owner = owner;
  variant->as.variant.ownerSpan = token_span(p, &owner);
  variant->as.variant.name = name;
  variant->as.variant.nameSpan = token_span(p, &name);

  AstNode *node = new_node(p, NODE_PATTERN_VARIANT, token_span(p, &owner));
  node->as.patternVariant.variant = variant;
  node->as.patternVariant.isInArm = p->inArmPattern;

  bool isNamed = check(p, TOKEN_LEFT_BRACE);

  if (isNamed || check(p, TOKEN_LEFT_PAREN)) {
    advance(p);
    variantPatternValues(p, node, isNamed);
    node->span = span_to_previous(p, node->span);
  }

  return node;
}

// The name a pattern starts with. It can start a path, as in
// `super::Point { x }`
static Token consumePatternName(Parser *p, const char *message) {
  if (!atRelativePath(p))
    return consumeDeclarationName(p, message);

  advance(p);
  Token name = p->previous;
  name.type = TOKEN_IDENTIFIER;
  return name;
}

static AstNode *pattern(Parser *p) {
  if (p->inArmPattern && atLiteralPattern(p))
    return literalPattern(p);

  if (match(p, TOKEN_LEFT_PAREN))
    return tuplePattern(p);

  if (match(p, TOKEN_LEFT_BRACKET))
    return arrayPattern(p);

  Token name = consumePatternName(p, "Expect a pattern.");

  if (match(p, TOKEN_COLON_COLON))
    return variantPattern(p, name);

  if (match(p, TOKEN_LEFT_BRACE))
    return structPattern(p, name);

  // Only a pattern treats `_` as a placeholder
  if (tokenTextEquals(&name, "_"))
    return new_node(p, NODE_PATTERN_WILDCARD, token_span(p, &name));

  AstNode *node = new_node(p, NODE_PATTERN_NAME, token_span(p, &name));
  node->as.patternName.name = name;
  return node;
}

// The pattern of a match arm. A literal or a variant may be the whole pattern
// or a part of one, which a `let` doesn't take.
static AstNode *matchArmPattern(Parser *p) {
  bool previous = p->inArmPattern;

  p->inArmPattern = true;
  AstNode *result = pattern(p);
  p->inArmPattern = previous;

  return result;
}

// Whether a `pattern =>` starts at the current token
static bool startsArm(Parser *p) {
  int depth = 0;

  // The current token was taken from the stream already
  for (int i = p->tokens->current - 1; i < p->tokens->count; i++) {
    switch (p->tokens->tokens[i].type) {
    case TOKEN_LEFT_PAREN:
    case TOKEN_LEFT_BRACE:
    case TOKEN_LEFT_BRACKET:
      depth++;
      break;
    case TOKEN_RIGHT_PAREN:
    case TOKEN_RIGHT_BRACE:
    case TOKEN_RIGHT_BRACKET:
      if (--depth < 0)
        return false;
      break;
    case TOKEN_FAT_ARROW:
      return depth == 0;
    case TOKEN_COMMA:
    case TOKEN_SEMICOLON:
      if (depth == 0)
        return false;
      break;
    default:
      break;
    }
  }

  return false;
}

// `match (value) { pattern => body, ... }`. An arm ends with a comma. The comma
// may be left out after the last arm, after a body that ends with a `}`, such
// as a block, and after a `return`, `break`, `continue`, `while` or `for`.
static AstNode *matchExpr(Parser *p, bool canAssign) {
  (void)canAssign;

  Token keyword = p->previous;

  int keywordIndent = p->lineColumn;
  bool hasParen = check(p, TOKEN_LEFT_PAREN);
  consume(p, TOKEN_LEFT_PAREN, "Expect '(' after 'match'.");

  // With no '(' and a line that isn't indented past the 'match', the value is
  // missing and the line is left alone
  if (!hasParen && startsLine(p) && p->current.column <= keywordIndent) {
    AstNode *node = new_node(p, NODE_MATCH, token_span(p, &keyword));
    node->as.match_.keyword = keyword;
    node->as.match_.value = missingNode(p);
    return node;
  }

  AstNode *value = expression(p);
  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after match value.");

  // A ';' here means the value was a statement of its own, so there are no arms
  if (check(p, TOKEN_SEMICOLON)) {
    AstNode *node = new_node(p, NODE_MATCH, token_span(p, &keyword));
    node->as.match_.keyword = keyword;
    node->as.match_.value = value;
    return node;
  }
  bool hasBody = openBody(p, "Expect '{' before match arms.");
  int indent = p->previousLineColumn;

  int capacity = 4, count = 0;
  MatchArmNode *arms = (MatchArmNode *)malloc(capacity * sizeof(MatchArmNode));

  if (hasBody && check(p, TOKEN_RIGHT_BRACE))
    error_at_current(p, "A match needs at least one arm.");

  while (hasBody && !check(p, TOKEN_RIGHT_BRACE) && !startsStatement(p) &&
         !endsUnclosedList(p, indent) && !is_at_end(p)) {
    const char *armStart = p->current.start;
    AstNode *armPattern = matchArmPattern(p);
    bool hasArrow = check(p, TOKEN_FAT_ARROW);
    consume(p, TOKEN_FAT_ARROW, "Expect '=>' after match pattern.");
    AstNode *body;

    // An arm with nothing after its '=>' leaves the next arm alone
    if (hasArrow && startsLine(p) && startsArm(p)) {
      error_at_current(p, "Expect expression.");
      p->panicMode = false;
      body = missingNode(p);
    } else {
      body = ifBranch(p);
    }

    if (count == capacity) {
      capacity *= 2;
      arms = (MatchArmNode *)realloc(arms, capacity * sizeof(MatchArmNode));
    }
    arms[count].pattern = armPattern;
    arms[count].body = body;
    count++;

    bool endsItself = body != NULL &&
                      (body->kind == NODE_RETURN || body->kind == NODE_BREAK ||
                       body->kind == NODE_CONTINUE ||
                       body->kind == NODE_WHILE || body->kind == NODE_FOR ||
                       (p->previous.type == TOKEN_RIGHT_BRACE &&
                        (body->kind == NODE_BLOCK || body->kind == NODE_IF ||
                         body->kind == NODE_MATCH)));

    if (!match(p, TOKEN_COMMA) && !endsItself && body->kind != NODE_ERROR &&
        !check(p, TOKEN_RIGHT_BRACE))
      error_at_current(p, "Expect ',' after match arm.");

    // So the loop can't stall
    if (p->current.start == armStart && !startsStatement(p) && !is_at_end(p))
      advance(p);
  }

  if (hasBody)
    closeList(p, indent, "Expect '}' after match arms.");

  AstNode *node = new_node(p, NODE_MATCH, token_span(p, &keyword));
  node->as.match_.keyword = keyword;
  node->as.match_.value = value;
  node->as.match_.armCount = count;
  node->as.match_.arms = (MatchArmNode *)astAllocRaw((count > 0 ? count : 1) *
                                                     sizeof(MatchArmNode));
  if (count > 0)
    memcpy(node->as.match_.arms, arms, count * sizeof(MatchArmNode));

  free(arms);

  return node;
}

// A `let` or `var` that starts with a pattern. `pattern_` is the pattern
// already read, or NULL if it starts at the current token.
static AstNode *patternDeclaration(Parser *p, bool isMutable, AstNode *pattern_,
                                   Span start) {

  if (pattern_ == NULL)
    pattern_ = pattern(p);

  if (match(p, TOKEN_COLON)) {
    parse_error(p, "A pattern can't have a type.");
    parseType(p);
  }

  AstNode *initializer = NULL;
  if (match(p, TOKEN_EQUAL)) {
    initializer = expression(p);
  } else {
    parse_error(p, "A pattern needs an initializer.");
    initializer = missingNode(p);
  }

  consume(p, TOKEN_SEMICOLON, "Expect ';' after variable declaration.");

  AstNode *node = new_node(p, NODE_PATTERN_DECL, start);
  node->as.patternDecl.pattern = pattern_;
  node->as.patternDecl.initializer = initializer;
  node->as.patternDecl.isMutable = isMutable;
  return node;
}

static AstNode *varDeclaration(Parser *p, bool isMutable) {
  // The `let` or `var`
  Span start = token_span(p, &p->previous);

  if (check(p, TOKEN_LEFT_PAREN) || check(p, TOKEN_LEFT_BRACKET))
    return patternDeclaration(p, isMutable, NULL, start);

  Token name = consumePatternName(p, "Expect variable name.");
  Span nameSpan = token_span(p, &name);

  if (match(p, TOKEN_LEFT_BRACE))
    return patternDeclaration(p, isMutable, structPattern(p, name), start);

  if (match(p, TOKEN_COLON_COLON))
    return patternDeclaration(p, isMutable, variantPattern(p, name), start);

  AstNode *declaredType = NULL;
  if (match(p, TOKEN_COLON)) {
    declaredType = parseType(p);
  }

  AstNode *initializer = NULL;
  if (match(p, TOKEN_EQUAL)) {
    initializer = expression(p);
  } else if (!isMutable) {
    parse_error(p, "'let' binding requires an initializer.");
    initializer = missingNode(p);
  }

  consume(p, TOKEN_SEMICOLON, "Expect ';' after variable declaration.");

  AstNode *node = new_node(p, NODE_VAR_DECL, start);
  node->as.varDecl.name = name;
  node->as.varDecl.nameSpan = nameSpan;
  node->as.varDecl.initializer = initializer;
  node->as.varDecl.declaredType = declaredType;
  node->as.varDecl.isMutable = isMutable;
  node->as.varDecl.isPublic = false; // only struct fields can be private/public
  return node;
}

// What follows a function's return type
typedef enum {
  BODY_REQUIRED,
  BODY_NONE_TRAIT_METHOD,
  BODY_NONE_NATIVE,
} FunctionBodyKind;

// Parses the "(params) { body }" or "(params) = expr;" tail shared by
// functions, methods, and lambdas.
// Whether a line that starts `name:` follows a parameter with no ','. Reports
// the missing text, so the list carries on
static bool startsParamLine(Parser *p) {
  if (!check(p, TOKEN_IDENTIFIER) || !startsLine(p) ||
      tsPeek(p->tokens).type != TOKEN_COLON)
    return false;

  error_at_current(p, "Expect ')' after parameters.");
  p->panicMode = false;
  return true;
}

static AstNode *functionTail(Parser *p, Token name, bool isMethod,
                             bool isLambda, FunctionBodyKind bodyKind,
                             Span start) {
  consume(p, TOKEN_LEFT_PAREN, "Expect '(' after function name.");

  Token paramBuf[256];
  Span nameSpanBuf[256];
  Span wholeSpanBuf[256];
  AstNode *typeBuf[256];
  int arity = 0;

  bool hasSelf = false;
  Span selfSpan = {0};
  if (check(p, TOKEN_SELF)) {
    if (!isMethod) {
      error_at_current(
          p, "Only methods in an 'impl' block can declare a 'self' parameter.");
    }
    advance(p);
    hasSelf = true;
    selfSpan = token_span(p, &p->previous);
  }

  if (!check(p, TOKEN_RIGHT_PAREN) &&
      (!hasSelf || match_next_item(p, TOKEN_RIGHT_PAREN))) {
    do {
      if (arity >= 255) {
        error_at_current(p, "Can't have more than 255 parameters.");
      }

      if (check(p, TOKEN_SELF)) {
        error_at_current(p, "'self' must be the first parameter.");
      }
      Token paramName = consumeDeclarationName(p, "Expect parameter name.");
      Span paramNameSpan = token_span(p, &paramName);

      AstNode *paramType = NULL;
      if (match(p, TOKEN_COLON)) {
        paramType = parseType(p);
      }

      if (arity < 255) {
        paramBuf[arity] = paramName;
        nameSpanBuf[arity] = paramNameSpan;
        wholeSpanBuf[arity] = span_to_previous(p, paramNameSpan);
        typeBuf[arity] = paramType;
        arity++;
      }
    } while (match_next_item(p, TOKEN_RIGHT_PAREN) || startsParamLine(p));
  }
  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after parameters.");

  AstNode *returnType = NULL;
  if (match(p, TOKEN_COLON)) {
    returnType = parseType(p);
  }

  Token *params = NULL;
  Span *nameSpans = NULL;
  Span *wholeSpans = NULL;
  AstNode **paramTypes = NULL;
  if (arity > 0) {
    params = (Token *)astAllocRaw(arity * sizeof(Token));
    memcpy(params, paramBuf, arity * sizeof(Token));

    nameSpans = (Span *)astAllocRaw(arity * sizeof(Span));
    memcpy(nameSpans, nameSpanBuf, arity * sizeof(Span));

    wholeSpans = (Span *)astAllocRaw(arity * sizeof(Span));
    memcpy(wholeSpans, wholeSpanBuf, arity * sizeof(Span));

    paramTypes = (AstNode **)astAllocRaw(arity * sizeof(AstNode *));
    memcpy(paramTypes, typeBuf, arity * sizeof(AstNode *));
  }

  AstNode *node = new_node(p, NODE_FUNCTION, start);
  node->as.function.name = name;
  node->as.function.nameSpan = token_span(p, &name);
  node->as.function.params = params;
  node->as.function.paramNameSpans = nameSpans;
  node->as.function.paramSpans = wholeSpans;
  node->as.function.paramTypes = paramTypes;
  node->as.function.arity = arity;
  node->as.function.isMethod = isMethod;
  node->as.function.hasSelf = hasSelf;
  node->as.function.selfSpan = selfSpan;
  node->as.function.isLambda = isLambda;
  node->as.function.isPublic = false; // set by implDeclaration when `pub`
  node->as.function.isTraitSignature = bodyKind == BODY_NONE_TRAIT_METHOD;
  node->as.function.isNative = bodyKind == BODY_NONE_NATIVE;
  node->as.function.exprBody = NULL;
  node->as.function.returnType = returnType;
  node->as.function.body.stmts = NULL;
  node->as.function.body.count = 0;
  node->as.function.body.value = NULL;
  node->as.function.genericParams = NULL;
  node->as.function.genericParamSpans = NULL;
  node->as.function.genericParamCount = 0;
  node->as.function.genericIsConst = NULL;

  if (bodyKind != BODY_REQUIRED) {
    consume(p, TOKEN_SEMICOLON,
            bodyKind == BODY_NONE_NATIVE
                ? "Expect ';' after native declaration."
                : "Expect ';' after trait method signature.");
    node->span = span_to_previous(p, node->span);
    node->broken = p->hadError && p->errorOffset >= start.startOffset;
    node->as.function.broken = node->broken;
    return node;
  }

  // Is the function body an expression or a block statement
  if (!isLambda && match(p, TOKEN_EQUAL)) {
    node->as.function.exprBody = expression(p);
    consume(p, TOKEN_SEMICOLON, "Expect ';' after function body expression.");
  } else {
    if (openBody(p, "Expect '{' before function body."))
      node->as.function.body = parseBlock(p);
  }

  node->span = span_to_previous(p, node->span);
  node->broken = p->hadError && p->errorOffset >= start.startOffset;
  node->as.function.broken = node->broken;

  return node;
}

/**
 * Parse function and struct generic type param lists
 *
 * struct Struct[T, U] {}
 * fun sum[T](a: T, b: T): T = a + b;
 * fun show[T: Display](x: T): string = x.to_string();
 *
 * `boundBuf` receives the traits after each `:`, separated by `+`, and a count
 * of 0 for a parameter without any. It is NULL where bounds aren't supported,
 * and a `:` is then an error with `noBoundsMessage`.
 *
 * `constBuf` receives which parameters are lengths, as in `[T, const N]`. It is
 * NULL where lengths can't be declared.
 */
static int parseGenericParamList(Parser *p, Token *paramBuf, Span *spanBuf,
                                 GenericBounds *boundBuf,
                                 const char *noBoundsMessage, bool *constBuf) {
  int count = 0;

  if (match(p, TOKEN_LEFT_BRACKET)) {
    do {
      if (count >= 255) {
        error_at_current(p, "Can't have more than 255 generic parameters.");
      }
      bool isConst = match(p, TOKEN_CONST);
      if (isConst && !p->isStdlib && !p->inImplParams)
        parse_error(p, "A program can declare 'const' parameters only on an "
                       "impl for a list or array.");
      else if (isConst && constBuf == NULL)
        parse_error(p, "Only functions and list or array impls can declare "
                       "const parameters.");

      Token name = consumeDeclarationName(p, "Expect generic parameter name.");
      if (tokenTextEquals(&name, "Self"))
        parse_error(p, "'Self' can't be the name of a type parameter.");
      GenericBounds bounds;
      memset(&bounds, 0, sizeof(GenericBounds));

      if (isConst && check(p, TOKEN_COLON))
        error_at_current(p, "A const parameter can't have bounds.");

      if (match(p, TOKEN_COLON)) {
        if (boundBuf == NULL)
          parse_error(p, noBoundsMessage);

        Token traitBuf[256];
        Span traitSpanBuf[256];
        AstNode **argsBuf[256];
        int argCountBuf[256];
        int traitCount = 0;
        bool anyArgs = false;

        do {
          Token traitToken =
              consumePath(p, traitCount == 0 ? "Expect trait name after ':'."
                                             : "Expect trait name after '+'.");
          AstNode *argBuf[255];
          int argCount = 0;

          if (check(p, TOKEN_LEFT_BRACKET))
            argCount = parseTraitArguments(p, argBuf);

          if (traitCount >= 255) {
            error_at_current(p, "Can't have more than 255 bounds.");
          } else {
            traitBuf[traitCount] = traitToken;
            traitSpanBuf[traitCount] = token_span(p, &traitToken);
            argCountBuf[traitCount] = argCount;
            argsBuf[traitCount] = NULL;

            if (argCount > 0) {
              argsBuf[traitCount] =
                  (AstNode **)astAllocRaw((size_t)argCount * sizeof(AstNode *));
              memcpy(argsBuf[traitCount], argBuf,
                     (size_t)argCount * sizeof(AstNode *));
              anyArgs = true;
            }

            traitCount++;
          }
        } while (match(p, TOKEN_PLUS));

        if (boundBuf != NULL) {
          bounds.traits =
              (Token *)astAllocRaw((size_t)traitCount * sizeof(Token));
          memcpy(bounds.traits, traitBuf, (size_t)traitCount * sizeof(Token));
          bounds.traitSpans =
              (Span *)astAllocRaw((size_t)traitCount * sizeof(Span));
          memcpy(bounds.traitSpans, traitSpanBuf,
                 (size_t)traitCount * sizeof(Span));
          bounds.count = traitCount;

          if (anyArgs) {
            bounds.traitArgs = (AstNode ***)astAllocRaw((size_t)traitCount *
                                                        sizeof(AstNode **));
            bounds.traitArgCounts =
                (int *)astAllocRaw((size_t)traitCount * sizeof(int));
            memcpy(bounds.traitArgs, argsBuf,
                   (size_t)traitCount * sizeof(AstNode **));
            memcpy(bounds.traitArgCounts, argCountBuf,
                   (size_t)traitCount * sizeof(int));
          }
        }
      }

      if (count < 255) {
        paramBuf[count] = name;
        spanBuf[count] = token_span(p, &name);
        if (constBuf != NULL)
          constBuf[count] = isConst;
        if (boundBuf != NULL)
          boundBuf[count] = bounds;
        count++;
      }
    } while (match_next_item(p, TOKEN_RIGHT_BRACKET));
    if (p->inImplParams && check(p, TOKEN_SEMICOLON)) {
      error_at_current(p, "Declare the parameters after 'impl', as in "
                          "'impl[T, const N] [T; N]'.");
    }

    consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after generic parameters.");
  }
  return count;
}

static Span *copySpans(const Span *buf, int count) {
  if (count == 0)
    return NULL;

  Span *spans = (Span *)astAllocRaw((size_t)count * sizeof(Span));
  memcpy(spans, buf, (size_t)count * sizeof(Span));
  return spans;
}

static bool *copyGenericIsConst(const bool *buf, int count) {
  if (count == 0)
    return NULL;

  bool *isConst = (bool *)astAllocRaw(count * sizeof(bool));
  memcpy(isConst, buf, count * sizeof(bool));
  return isConst;
}

static GenericBounds *copyGenericBounds(GenericBounds *buf, int count) {
  if (count == 0)
    return NULL;

  GenericBounds *bounds =
      (GenericBounds *)astAllocRaw(count * sizeof(GenericBounds));
  memcpy(bounds, buf, count * sizeof(GenericBounds));
  return bounds;
}

// Reads a function from its generic parameters on. The name has been read.
static AstNode *namedFunction(Parser *p, Token name, bool isMethod,
                              FunctionBodyKind bodyKind, Span start) {
  Token genericParamBuf[256];
  Span genericSpanBuf[256];
  GenericBounds genericBoundBuf[256];
  bool genericConstBuf[256];
  int genericParamCount =
      parseGenericParamList(p, genericParamBuf, genericSpanBuf, genericBoundBuf,
                            /*noBoundsMessage=*/NULL, genericConstBuf);

  AstNode *node =
      functionTail(p, name, isMethod, /*isLambda=*/false, bodyKind, start);

  if (genericParamCount > 0) {
    Token *genericParams =
        (Token *)astAllocRaw(genericParamCount * sizeof(Token));
    memcpy(genericParams, genericParamBuf, genericParamCount * sizeof(Token));
    node->as.function.genericParams = genericParams;
    node->as.function.genericParamSpans =
        copySpans(genericSpanBuf, genericParamCount);

    node->as.function.genericBounds =
        copyGenericBounds(genericBoundBuf, genericParamCount);
    node->as.function.genericIsConst =
        copyGenericIsConst(genericConstBuf, genericParamCount);
  } else {
    node->as.function.genericIsConst = NULL;
    node->as.function.genericParams = NULL;
    node->as.function.genericParamSpans = NULL;
    node->as.function.genericBounds = NULL;
  }
  node->as.function.genericParamCount = genericParamCount;

  return node;
}

static AstNode *functionDeclaration(Parser *p, Token name, bool isMethod,
                                    Span start) {
  return namedFunction(p, name, isMethod, BODY_REQUIRED, start);
}

// Only the standard library declares natives. User code is read the same way,
// so the one error is the only one reported.
static AstNode *nativeDeclaration(Parser *p) {
  Span start = token_span(p, &p->previous);

  if (!p->isStdlib)
    parse_error(p, "'native' is only allowed in the standard library.");
  else if (p->blockDepth > 0)
    parse_error(p, "'native' declarations can only appear at the top level.");

  consume(p, TOKEN_FUN, "Expect 'fun' after 'native'.");
  Token name = consumeName(p, "Expect native name.");

  if (name.length == 0 || name.start[0] != '@')
    parse_error(p, "A native's name starts with '@'.");

  return namedFunction(p, name, /*isMethod=*/false, BODY_NONE_NATIVE, start);
}

static AstNode *lambda(Parser *p, bool canAssign) {
  (void)canAssign;
  Token funKeyword = p->previous;
  return functionTail(p, funKeyword, /*isMethod=*/false,
                      /*isLambda=*/true, BODY_REQUIRED,
                      token_span(p, &funKeyword));
}

static AstNode *structDeclaration(Parser *p) {
  Span start = token_span(p, &p->previous);
  Token name = consumeDeclarationName(p, "Expect struct name.");
  Span nameSpan = token_span(p, &name);

  Token genericParamBuf[256];
  Span genericSpanBuf[256];
  GenericBounds genericBoundBuf[256];
  int genericParamCount =
      parseGenericParamList(p, genericParamBuf, genericSpanBuf, genericBoundBuf,
                            /*noBoundsMessage=*/NULL, /*constBuf=*/NULL);

  bool hasBody = openBody(p, "Expect '{' before struct body.");
  int indent = p->previousLineColumn;

  int fieldCap = 8;
  int fieldCount = 0;

  VarDeclNode *fieldBuf = (VarDeclNode *)malloc(fieldCap * sizeof(VarDeclNode));

  while (hasBody && !atBodyEnd(p, indent) && !endsUnclosedList(p, indent)) {
    const char *itemStart = p->current.start;
    if (fieldCount >= fieldCap) {
      fieldCap *= 2;
      fieldBuf =
          (VarDeclNode *)realloc(fieldBuf, fieldCap * sizeof(VarDeclNode));
    }

    Span fieldStart = token_span(p, &p->current);
    bool isPublic = match(p, TOKEN_PUB);
    bool isMutable = match(p, TOKEN_VAR);
    bool hasVarOrLet = isMutable || match(p, TOKEN_LET);

    if (!hasVarOrLet && check(p, TOKEN_FUN)) {
      error_at_current(p, "Expect field declaration. Methods belong in an "
                          "'impl' block.");
      advance(p); // 'fun'
      if (check(p, TOKEN_IDENTIFIER)) {
        advance(p); // the method name
        functionDeclaration(p, p->previous, /*isMethod=*/true,
                            token_span(p, &p->previous));
      }
      p->panicMode = false;
    } else {
      Token fieldName = consumeDeclarationName(
          p, hasVarOrLet ? "Expect field name."
                         : "Expect field name, 'let', or 'var'.");

      AstNode *fieldType = NULL;
      if (match(p, TOKEN_COLON)) {
        fieldType = parseType(p);
      }

      if (match(p, TOKEN_EQUAL)) {
        parse_error(p, "Struct fields don't support default values");
      }

      consume(p, TOKEN_SEMICOLON, "Expect ';' after field.");

      fieldBuf[fieldCount].span = span_to_previous(p, fieldStart);
      fieldBuf[fieldCount].name = fieldName;
      fieldBuf[fieldCount].nameSpan = token_span(p, &fieldName);
      fieldBuf[fieldCount].initializer = NULL;
      fieldBuf[fieldCount].declaredType = fieldType;
      fieldBuf[fieldCount].isMutable = isMutable;
      fieldBuf[fieldCount].isPublic = isPublic;
      fieldCount++;
    }

    recoverInBraceBody(p, itemStart);
  }
  if (hasBody)
    closeList(p, indent, "Expect '}' after struct body.");

  VarDeclNode *fields = NULL;
  if (fieldCount > 0) {
    fields = (VarDeclNode *)astAllocRaw(fieldCount * sizeof(VarDeclNode));
    memcpy(fields, fieldBuf, fieldCount * sizeof(VarDeclNode));
  }
  free(fieldBuf);

  AstNode *node = new_node(p, NODE_STRUCT, start);
  node->as.struct_.name = name;
  node->as.struct_.nameSpan = nameSpan;

  if (genericParamCount > 0) {
    Token *genericParams =
        (Token *)astAllocRaw(genericParamCount * sizeof(Token));
    memcpy(genericParams, genericParamBuf, genericParamCount * sizeof(Token));
    node->as.struct_.genericParams = genericParams;
    node->as.struct_.genericParamSpans =
        copySpans(genericSpanBuf, genericParamCount);
    node->as.struct_.genericBounds =
        copyGenericBounds(genericBoundBuf, genericParamCount);
  } else {
    node->as.struct_.genericParams = NULL;
    node->as.struct_.genericParamSpans = NULL;
    node->as.struct_.genericBounds = NULL;
  }
  node->as.struct_.genericParamCount = genericParamCount;

  node->as.struct_.fields = fields;
  node->as.struct_.fieldCount = fieldCount;
  return node;
}

// Whether `token` names a type the language defines, such as `string` or `u8`.
static bool isPrimitiveImplTarget(const Token *token) {
  NumberKind kind;

  return tokenIsPrimitiveTypeName(token) ||
         numberKindFromName(token->start, token->length, &kind);
}

// Skips what is left of an impl that was rejected, up to its closing brace, so
// the user sees no other error about it. Its node has no methods.
static bool startsOuterDeclaration(Parser *p, int indent) {
  if (!startsLine(p) || p->current.column > indent)
    return false;

  switch (p->current.type) {
  case TOKEN_STRUCT:
  case TOKEN_ENUM:
  case TOKEN_IMPL:
  case TOKEN_TRAIT:
  case TOKEN_TYPE:
  case TOKEN_FUN:
  case TOKEN_MODULE:
    return true;
  default:
    return false;
  }
}

static AstNode *skipRejectedImpl(Parser *p, Token target, Span start) {
  // The header's line is the last place its body can be told apart from what
  // follows, by indentation
  int indent = p->lineColumn;

  while (!check(p, TOKEN_LEFT_BRACE) && !is_at_end(p) &&
         !startsOuterDeclaration(p, indent))
    advance(p);

  int depth = 0;

  while (!is_at_end(p) && !startsOuterDeclaration(p, indent)) {
    if (check(p, TOKEN_LEFT_BRACE))
      depth++;
    else if (check(p, TOKEN_RIGHT_BRACE))
      depth--;

    advance(p);

    if (depth == 0)
      break;
  }

  AstNode *node = new_node(p, NODE_IMPL, start);
  node->as.impl.targetName = target;
  return node;
}

// The `[T]` or `[T; N]` an impl is for, after the `[`. `target` is that `[`
// token, and grows to cover the whole text up to `]`.
static void parseImplListOrArrayTarget(Parser *p, Token *target, Token *item,
                                       Span *itemSpan, Token *length,
                                       Span *lengthSpan, ImplTargetKind *kind) {
  consume(p, TOKEN_IDENTIFIER, "Expect the item type's name after '['.");
  *item = p->previous;
  *itemSpan = token_span(p, &p->previous);
  *kind = IMPL_TARGET_LIST;

  if (check(p, TOKEN_LEFT_BRACKET)) {
    parse_error_at(p, item,
                   "An impl names the item type with a type parameter, as in "
                   "'impl[T] [T]'.");
    return;
  }

  if (match(p, TOKEN_SEMICOLON)) {
    // A number is read here and reported by the type checker
    if (!match(p, TOKEN_NUMBER)) {
      consume(p, TOKEN_IDENTIFIER,
              "Expect a name or '_' for the array's length.");
    }

    *length = p->previous;
    *lengthSpan = token_span(p, &p->previous);
    *kind = IMPL_TARGET_ARRAY;
  }

  consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after the type.");
  target->length =
      (int)(p->previous.start + p->previous.length - target->start);
}

// The `(A, B)` an impl is for, after the `(`. `target` is that `(` token, and
// grows to cover the whole text up to `)`. Returns the item names, in the
// arena.
static Token *parseImplTupleTarget(Parser *p, Token *target, int *count,
                                   Span **spans) {
  Token buffer[256];
  Span spanBuffer[256];
  int n = 0;
  bool trailingComma = false;

  do {
    if (check(p, TOKEN_RIGHT_PAREN))
      break;

    if (n == 256) {
      error_at_current(p, "A tuple has too many items.");
      return NULL;
    }

    consume(p, TOKEN_IDENTIFIER, "Expect the item type's name.");

    if (p->panicMode)
      return NULL;

    spanBuffer[n] = token_span(p, &p->previous);
    buffer[n++] = p->previous;
    trailingComma = false;

    if (check(p, TOKEN_LEFT_BRACKET) || check(p, TOKEN_LEFT_PAREN)) {
      parse_error_at(p, &buffer[n - 1],
                     "An impl names the item type with a type parameter, as "
                     "in 'impl[A, B] (A, B)'.");
      return NULL;
    }

    trailingComma = check(p, TOKEN_COMMA);
  } while (match(p, TOKEN_COMMA));

  if (n == 0) {
    error_at_current(p, "Expect the item type's name after '('.");
    return NULL;
  }

  if (n == 1 && !trailingComma) {
    error_at_current(p, "Expect ',' after the only item of a one item tuple.");
    return NULL;
  }

  consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after the type.");

  if (p->panicMode)
    return NULL;

  target->length =
      (int)(p->previous.start + p->previous.length - target->start);
  *count = n;

  Token *items = (Token *)astAllocRaw((size_t)n * sizeof(Token));
  memcpy(items, buffer, (size_t)n * sizeof(Token));
  *spans = copySpans(spanBuffer, n);
  return items;
}

// True when the `[` that is the current token closes just before `for`, as in
// `impl Source[i64] for Counter`. A struct's `impl Box[T] {` does not.
static bool bracketsEndBeforeFor(Parser *p) {
  TokenStream *ts = p->tokens;
  int depth = 1;

  for (int i = ts->current; i < ts->count; i++) {
    TokenType type = ts->tokens[i].type;

    if (type == TOKEN_EOF)
      return false;

    if (type == TOKEN_LEFT_BRACKET) {
      depth++;
    } else if (type == TOKEN_RIGHT_BRACKET && --depth == 0) {
      return i + 1 < ts->count && ts->tokens[i + 1].type == TOKEN_FOR;
    }
  }

  return false;
}

// Reads `[A, B]` after a trait's name in an impl and returns the count.
static int parseTraitArguments(Parser *p, AstNode **buf) {
  int count = 0;

  consume(p, TOKEN_LEFT_BRACKET, "Expect '[' before trait arguments.");

  do {
    if (count >= 255) {
      error_at_current(p, "Can't have more than 255 trait arguments.");
      return count;
    }

    AstNode *arg = parseType(p);
    if (p->panicMode)
      return count;

    buf[count++] = arg;
  } while (match_next_item(p, TOKEN_RIGHT_BRACKET));

  consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after trait arguments.");
  return count;
}

// Reads the `[T, U]` after a struct's name in `impl[T, U] Trait for Box[T, U]`.
// The names have to be the impl's own parameters, in the same order, because
// the impl covers every argument of the struct.
// Reads the type parameters a struct's impl restates after the struct's name.
// `spans` gets the span of each one written.
static void parseStructImplArguments(Parser *p, Token *target,
                                     const Token *params, int paramCount,
                                     Span *spans) {
  int count = 0;

  if (match(p, TOKEN_LEFT_BRACKET)) {
    do {
      Token arg = p->current;
      consume(p, TOKEN_IDENTIFIER, "Expect type parameter name.");

      if (p->panicMode)
        return;

      if (count >= paramCount || arg.length != params[count].length ||
          memcmp(arg.start, params[count].start, (size_t)arg.length) != 0) {
        parse_error_at(p, &arg,
                       "A struct's impl takes the impl's type parameters in "
                       "order, as in 'impl[T] Display for Box[T]'.");
        return;
      }

      spans[count] = token_span(p, &arg);
      count++;
    } while (match_next_item(p, TOKEN_RIGHT_BRACKET));

    consume(p, TOKEN_RIGHT_BRACKET, "Expect ']' after type parameters.");
  }

  if (!p->panicMode && count != paramCount) {
    parse_error_at(p, target,
                   "A struct's impl takes the impl's type parameters in "
                   "order, as in 'impl[T] Display for Box[T]'.");
  }
}

static const char *structImplParamsMessage =
    "An impl takes its type parameters from the type it is for, as in "
    "'impl Box[T]'.";

static AstNode *implDeclaration(Parser *p) {
  Span start = token_span(p, &p->previous);
  Token name;
  Token genericParamBuf[256];
  Span genericSpanBuf[256];
  Span targetParamSpanBuf[256];
  bool genericConstBuf[256];
  GenericBounds genericBoundBuf[256];
  int genericParamCount = 0;
  ImplTargetKind targetKind = IMPL_TARGET_NAME;
  Token itemName = {0};
  Token lengthName = {0};
  Span itemNameSpan = {0};
  Span lengthNameSpan = {0};
  Span *tupleItemSpans = NULL;
  Token *tupleItems = NULL;
  int tupleItemCount = 0;
  bool hasTraitName = false;
  Token traitName = {0};
  Token targetName = {0};
  AstNode *traitArgBuf[255];
  int traitArgCount = 0;
  bool hasHeader = false;
  bool isStructTarget = false;

  if (check(p, TOKEN_LEFT_BRACKET)) {
    hasHeader = true;
    // `impl[T] [T]`: only lists and arrays declare parameters here
    Token bracket = p->current;

    p->inImplParams = true;
    genericParamCount = parseGenericParamList(
        p, genericParamBuf, genericSpanBuf, genericBoundBuf,
        /*noBoundsMessage=*/NULL, genericConstBuf);
    p->inImplParams = false;

    if (p->panicMode)
      return skipRejectedImpl(p, bracket, start);

    // `impl [T] {`, with the parameters left out
    if (check(p, TOKEN_LEFT_BRACE)) {
      parse_error_at(p, &bracket,
                     "Declare the type parameter after 'impl', as in "
                     "'impl[T] [T]'.");
      return skipRejectedImpl(p, bracket, start);
    }

    if (check(p, TOKEN_IDENTIFIER) || atRelativePath(p)) {
      traitName = consumePath(p, "Expect trait name.");
      hasTraitName = true;

      if (check(p, TOKEN_LEFT_BRACKET) && bracketsEndBeforeFor(p)) {
        traitArgCount = parseTraitArguments(p, traitArgBuf);

        if (p->panicMode)
          return skipRejectedImpl(p, traitName, start);
      }

      bool hasFor = match(p, TOKEN_FOR);

      isStructTarget =
          hasFor &&
          (atRelativePath(p) ||
           (check(p, TOKEN_IDENTIFIER) && !isPrimitiveImplTarget(&p->current)));

      if (!hasFor || !(isStructTarget || check(p, TOKEN_LEFT_BRACKET) ||
                       check(p, TOKEN_LEFT_PAREN))) {
        parse_error_at(p, &bracket,
                       isPrimitiveImplTarget(hasFor ? &p->current : &traitName)
                           ? "An impl for a built-in type has no type "
                             "parameters."
                           : structImplParamsMessage);
        return skipRejectedImpl(p, bracket, start);
      }
    }

    if (isStructTarget) {
      targetName = consumePath(p, "Expect struct name after 'for'.");
      parseStructImplArguments(p, &targetName, genericParamBuf,
                               genericParamCount, targetParamSpanBuf);
    } else if (match(p, TOKEN_LEFT_PAREN)) {
      targetName = p->previous;
      targetKind = IMPL_TARGET_TUPLE;
      tupleItems = parseImplTupleTarget(p, &targetName, &tupleItemCount,
                                        &tupleItemSpans);
    } else {
      consume(p, TOKEN_LEFT_BRACKET,
              "Expect a list, array or tuple type, such as '[T]', after the "
              "impl's parameters.");
      targetName = p->previous;
      parseImplListOrArrayTarget(p, &targetName, &itemName, &itemNameSpan,
                                 &lengthName, &lengthNameSpan, &targetKind);
    }

    if (p->panicMode)
      return skipRejectedImpl(p, targetName, start);
  } else {
    name = consumePath(p, "Expect struct or trait name after 'impl'.");
    targetName = name;
    traitName = name;

    if (check(p, TOKEN_LEFT_BRACKET) && bracketsEndBeforeFor(p)) {
      traitArgCount = parseTraitArguments(p, traitArgBuf);

      if (p->panicMode)
        return skipRejectedImpl(p, name, start);
    } else {
      genericParamCount =
          parseGenericParamList(p, genericParamBuf, genericSpanBuf,
                                /*boundBuf=*/NULL,
                                "An impl's type parameters take their bounds "
                                "from the type it is for.",
                                /*constBuf=*/NULL);
    }

    if (match(p, TOKEN_FOR)) {
      hasTraitName = true;

      if (match(p, TOKEN_LEFT_BRACKET)) {
        targetName = p->previous;

        parse_error_at(p, &targetName,
                       "Declare the type parameter after 'impl', as in "
                       "'impl[T] Display for [T]'.");

        return skipRejectedImpl(p, targetName, start);
      }

      if (match(p, TOKEN_LEFT_PAREN)) {
        targetName = p->previous;

        parse_error_at(p, &targetName,
                       "Declare the type parameters after 'impl', as in "
                       "'impl[A, B] Display for (A, B)'.");

        return skipRejectedImpl(p, targetName, start);
      }

      targetName =
          consumePath(p, "Expect struct or primitive type name after 'for'.");
    }
  }

  bool hasBody = openBody(p, "Expect '{' before impl body.");
  int indent = p->previousLineColumn;

  int methodCap = 8, methodCount = 0;
  FunctionNode **methodBuf =
      (FunctionNode **)malloc(methodCap * sizeof(FunctionNode *));

  while (hasBody && !atBodyEnd(p, indent) && !endsUnclosedList(p, indent)) {
    const char *itemStart = p->current.start;
    if (methodCount >= methodCap) {
      methodCap *= 2;
      methodBuf = (FunctionNode **)realloc(methodBuf,
                                           methodCap * sizeof(FunctionNode *));
    }

    Span methodStart = token_span(p, &p->current);
    bool isPublic = match(p, TOKEN_PUB);

    if (hasTraitName) {
      isPublic = true;
    }

    if (check(p, TOKEN_VAR)) {
      error_at_current(p, "Expect method declaration. Fields belong in the "
                          "'struct' declaration.");
      advance(p); // 'var'
      if (check(p, TOKEN_IDENTIFIER)) {
        advance(p);
        if (match(p, TOKEN_EQUAL))
          expression(p);
        match(p, TOKEN_SEMICOLON);
      }
      p->panicMode = false;
    } else {
      consume(p, TOKEN_FUN, "Expect 'fun' before method declaration.");
      Token methodName = consumeDeclarationName(p, "Expect method name.");
      AstNode *method =
          functionDeclaration(p, methodName, /*isMethod=*/true, methodStart);
      method->as.function.isPublic = isPublic;
      methodBuf[methodCount++] = &method->as.function;
    }

    recoverInBraceBody(p, itemStart);
  }
  if (hasBody)
    closeList(p, indent, "Expect '}' after impl body.");

  FunctionNode **methods = NULL;
  if (methodCount > 0) {
    methods =
        (FunctionNode **)astAllocRaw(methodCount * sizeof(FunctionNode *));
    memcpy(methods, methodBuf, methodCount * sizeof(FunctionNode *));
  }
  free(methodBuf);

  AstNode *node = new_node(p, NODE_IMPL, start);
  node->as.impl.targetKind = targetKind;
  node->as.impl.targetName = targetName;
  node->as.impl.targetNameSpan = token_span(p, &targetName);
  node->as.impl.hasTraitName = hasTraitName;
  node->as.impl.traitNameSpan = token_span(p, &traitName);
  node->as.impl.traitName = traitName;
  node->as.impl.traitArgCount = traitArgCount;
  node->as.impl.traitArgs = NULL;

  if (traitArgCount > 0) {
    node->as.impl.traitArgs =
        (AstNode **)astAllocRaw(traitArgCount * sizeof(AstNode *));
    memcpy(node->as.impl.traitArgs, traitArgBuf,
           traitArgCount * sizeof(AstNode *));
  }

  if (genericParamCount > 0) {
    Token *genericParams =
        (Token *)astAllocRaw(genericParamCount * sizeof(Token));
    memcpy(genericParams, genericParamBuf, genericParamCount * sizeof(Token));
    node->as.impl.genericParams = genericParams;
    node->as.impl.genericParamSpans =
        copySpans(genericSpanBuf, genericParamCount);
  } else {
    node->as.impl.genericParams = NULL;
    node->as.impl.genericParamSpans = NULL;
  }
  // Only a struct's impl with a header restates the parameters after the
  // struct's name
  node->as.impl.targetParamSpans =
      hasHeader && isStructTarget
          ? copySpans(targetParamSpanBuf, genericParamCount)
          : NULL;
  node->as.impl.genericParamCount = genericParamCount;
  node->as.impl.hasHeader = hasHeader;
  node->as.impl.genericIsConst =
      targetKind == IMPL_TARGET_NAME && !hasHeader
          ? NULL
          : copyGenericIsConst(genericConstBuf, genericParamCount);
  node->as.impl.genericBounds =
      targetKind == IMPL_TARGET_NAME && !hasHeader
          ? NULL
          : copyGenericBounds(genericBoundBuf, genericParamCount);
  node->as.impl.itemName = itemName;
  node->as.impl.lengthName = lengthName;
  node->as.impl.itemNameSpan = itemNameSpan;
  node->as.impl.lengthNameSpan = lengthNameSpan;
  node->as.impl.tupleItemSpans = tupleItemSpans;
  node->as.impl.tupleItems = tupleItems;
  node->as.impl.tupleItemCount = tupleItemCount;

  node->as.impl.methods = methods;
  node->as.impl.methodCount = methodCount;
  return node;
}

static AstNode *traitDeclaration(Parser *p) {
  Span start = token_span(p, &p->previous);
  Token name = consumeDeclarationName(p, "Expect trait name.");

  Token genericParamBuf[256];
  Span genericSpanBuf[256];
  int genericParamCount = parseGenericParamList(
      p, genericParamBuf, genericSpanBuf, /*boundBuf=*/NULL,
      "A trait's type parameters can't have bounds.", /*constBuf=*/NULL);

  bool hasSupertrait = false;
  Token supertrait = name;

  if (match(p, TOKEN_COLON)) {
    supertrait = consumePath(p, "Expect supertrait name after ':'.");
    hasSupertrait = true;
  }

  bool hasBody = openBody(p, "Expect '{' before trait body.");
  int indent = p->previousLineColumn;

  int methodCap = 8, methodCount = 0;
  FunctionNode **methodBuf =
      (FunctionNode **)malloc(methodCap * sizeof(FunctionNode *));

  while (hasBody && !atBodyEnd(p, indent) && !endsUnclosedList(p, indent)) {
    const char *itemStart = p->current.start;
    if (methodCount >= methodCap) {
      methodCap *= 2;
      methodBuf = (FunctionNode **)realloc(methodBuf,
                                           methodCap * sizeof(FunctionNode *));
    }

    Span methodStart = token_span(p, &p->current);
    consume(p, TOKEN_FUN, "Expect method signature in trait body.");
    Token methodName = consumeDeclarationName(p, "Expect method name.");

    AstNode *method =
        functionTail(p, methodName, /*isMethod=*/true,
                     /*isLambda=*/false, BODY_NONE_TRAIT_METHOD, methodStart);
    methodBuf[methodCount++] = &method->as.function;

    recoverInBraceBody(p, itemStart);
  }

  if (hasBody)
    closeList(p, indent, "Expect '}' after trait body.");

  FunctionNode **methods = NULL;

  if (methodCount > 0) {
    methods =
        (FunctionNode **)astAllocRaw(methodCount * sizeof(FunctionNode *));
    memcpy(methods, methodBuf, methodCount * sizeof(FunctionNode *));
  }

  free(methodBuf);

  Token *genericParams = NULL;
  if (genericParamCount > 0) {
    genericParams = (Token *)astAllocRaw(genericParamCount * sizeof(Token));
    memcpy(genericParams, genericParamBuf, genericParamCount * sizeof(Token));
  }

  AstNode *node = new_node(p, NODE_TRAIT, start);
  node->as.trait_.name = name;
  node->as.trait_.nameSpan = token_span(p, &name);
  node->as.trait_.genericParams = genericParams;
  node->as.trait_.genericParamSpans =
      copySpans(genericSpanBuf, genericParamCount);
  node->as.trait_.genericParamCount = genericParamCount;
  node->as.trait_.hasSupertrait = hasSupertrait;
  node->as.trait_.supertrait = supertrait;
  node->as.trait_.supertraitSpan = token_span(p, &supertrait);
  node->as.trait_.methods = methods;
  node->as.trait_.methodCount = methodCount;
  return node;
}

static AstNode *typeAliasDeclaration(Parser *p) {
  Span start = token_span(p, &p->previous);
  Token name = consumeDeclarationName(p, "Expect type alias name.");

  Token paramBuf[256];
  Span spanBuf[256];
  GenericBounds boundBuf[256];
  int paramCount = parseGenericParamList(p, paramBuf, spanBuf, boundBuf,
                                         /*noBoundsMessage=*/NULL,
                                         /*constBuf=*/NULL);

  consume(p, TOKEN_EQUAL, "Expect '=' after type alias name.");
  AstNode *target = parseType(p);
  consume(p, TOKEN_SEMICOLON, "Expect ';' after type alias.");

  Token *genericParams = NULL;
  if (paramCount > 0) {
    genericParams = (Token *)astAllocRaw(paramCount * sizeof(Token));
    memcpy(genericParams, paramBuf, paramCount * sizeof(Token));
  }

  AstNode *node = new_node(p, NODE_TYPE_ALIAS, start);
  node->as.typeAlias.name = name;
  node->as.typeAlias.nameSpan = token_span(p, &name);
  node->as.typeAlias.genericParams = genericParams;
  node->as.typeAlias.genericParamSpans = copySpans(spanBuf, paramCount);
  node->as.typeAlias.genericBounds = copyGenericBounds(boundBuf, paramCount);
  node->as.typeAlias.genericParamCount = paramCount;
  node->as.typeAlias.target = target;
  return node;
}

// Skips to the bracket that closes a variant's values, so error recovery
// doesn't mistake it for the end of the enum body.
static void skipVariantValues(Parser *p, TokenType close) {
  int depth = 0;

  while (!is_at_end(p) && (depth > 0 || !check(p, close))) {
    // The values were left open, and this is the enum's '}' or what follows it
    if ((depth == 0 && check(p, TOKEN_RIGHT_BRACE)) ||
        (startsLine(p) && startsStatement(p)))
      return;

    if (check(p, TOKEN_LEFT_PAREN) || check(p, TOKEN_LEFT_BRACE))
      depth++;
    else if (check(p, TOKEN_RIGHT_PAREN) || check(p, TOKEN_RIGHT_BRACE))
      depth--;

    advance(p);
  }

  if (check(p, close))
    advance(p);
}

static bool enumVariantValuesInner(Parser *p, EnumVariantNode *variant,
                                   bool isNamed, TokenType close) {
  Token nameBuf[255];
  Span nameSpanBuf[255];
  AstNode *typeBuf[255];
  int count = 0;

  if (check(p, close)) {
    error_at_current(p, "A variant with values needs at least one value.");
    return false;
  }

  while (!check(p, close) && !is_at_end(p)) {
    if (count >= 255) {
      error_at_current(p, "Can't have more than 255 values in a variant.");
      return false;
    }

    if (isNamed) {
      Token valueName = consumeDeclarationName(p, "Expect value name.");
      if (p->panicMode)
        return false;

      for (int i = 0; i < count; i++) {
        if (tokensEqual(&nameBuf[i], &valueName)) {
          parse_error(p, "Duplicate value name in variant.");
          return false;
        }
      }

      nameBuf[count] = valueName;
      nameSpanBuf[count] = token_span(p, &valueName);
      consume(p, TOKEN_COLON, "Expect ':' after value name.");
    }

    typeBuf[count] = parseType(p);
    if (p->panicMode)
      return false;
    count++;

    if (!match(p, TOKEN_COMMA))
      break;
  }

  consume(p, close,
          isNamed ? "Expect '}' after variant values."
                  : "Expect ')' after variant values.");
  if (p->panicMode)
    return false;

  variant->valueCount = count;
  variant->isNamed = isNamed;
  variant->valueTypes = (AstNode **)astAllocRaw(count * sizeof(AstNode *));
  memcpy(variant->valueTypes, typeBuf, count * sizeof(AstNode *));

  if (isNamed) {
    variant->valueNames = (Token *)astAllocRaw(count * sizeof(Token));
    memcpy(variant->valueNames, nameBuf, count * sizeof(Token));
    variant->valueNameSpans = (Span *)astAllocRaw(count * sizeof(Span));
    memcpy(variant->valueNameSpans, nameSpanBuf, count * sizeof(Span));
  }

  return true;
}

// Parses `(T, U)` or `{ a: T, b: U }` after a variant's name. Both allow a
// trailing comma and need at least one value.
static bool enumVariantValues(Parser *p, EnumVariantNode *variant) {
  bool isNamed = check(p, TOKEN_LEFT_BRACE);
  TokenType close = isNamed ? TOKEN_RIGHT_BRACE : TOKEN_RIGHT_PAREN;
  advance(p); // '(' or '{'

  if (enumVariantValuesInner(p, variant, isNamed, close))
    return true;

  skipVariantValues(p, close);
  return false;
}

// Parses one variant into `variant`. Returns false after reporting an error.
static bool enumVariant(Parser *p, EnumVariantNode *variant) {
  variant->name = consumeDeclarationName(p, "Expect variant name.");

  if (variant->name.length == 0 &&
      (check(p, TOKEN_LEFT_PAREN) || check(p, TOKEN_LEFT_BRACE)))
    p->panicMode = false;
  variant->span = token_span(p, &variant->name);
  variant->nameSpan = variant->span;
  variant->value = NULL;
  variant->isNegative = false;
  variant->hasNumber = false;
  variant->valueCount = 0;
  variant->isNamed = false;
  variant->valueNames = NULL;
  variant->valueNameSpans = NULL;
  variant->valueTypes = NULL;

  if (match(p, TOKEN_EQUAL)) {
    variant->isNegative = match(p, TOKEN_MINUS);

    if (!match(p, TOKEN_NUMBER) && !match(p, TOKEN_NUMBER_SUFFIXED)) {
      error_at_current(p, "Expect a number as the variant's value.");
      return false;
    }

    variant->value = number(p, /*canAssign=*/false);
  } else if (check(p, TOKEN_LEFT_PAREN) || check(p, TOKEN_LEFT_BRACE)) {
    if (!enumVariantValues(p, variant))
      return false;

    if (check(p, TOKEN_EQUAL)) {
      error_at_current(p, "A variant with values can't have a number.");
      return false;
    }
  }

  return !p->panicMode;
}

static AstNode *enumDeclaration(Parser *p) {
  Span start = token_span(p, &p->previous);
  AstNode *numberType = NULL;

  if (match(p, TOKEN_LEFT_PAREN)) {
    numberType = parseType(p);
    consume(p, TOKEN_RIGHT_PAREN, "Expect ')' after enum number type.");
  }

  Token name = consumeDeclarationName(p, "Expect enum name.");

  // A name left out alone doesn't damage the body
  if (name.length == 0 &&
      (check(p, TOKEN_LEFT_BRACE) || check(p, TOKEN_LEFT_BRACKET)))
    p->panicMode = false;

  Token genericParamBuf[256];
  Span genericSpanBuf[256];
  GenericBounds genericBoundBuf[256];
  int genericParamCount =
      parseGenericParamList(p, genericParamBuf, genericSpanBuf, genericBoundBuf,
                            /*noBoundsMessage=*/NULL,
                            /*constBuf=*/NULL);

  bool hasBody = openBody(p, "Expect '{' before enum body.");
  int indent = p->previousLineColumn;

  if (check(p, TOKEN_RIGHT_BRACE))
    error_at_current(p, "An enum needs at least one variant.");

  int variantCap = 8;
  int variantCount = 0;

  EnumVariantNode *variantBuf =
      (EnumVariantNode *)malloc(variantCap * sizeof(EnumVariantNode));

  while (hasBody && !atBodyEnd(p, indent) && !endsUnclosedList(p, indent)) {
    if (variantCount >= variantCap) {
      variantCap *= 2;
      variantBuf = (EnumVariantNode *)realloc(
          variantBuf, variantCap * sizeof(EnumVariantNode));
    }

    if (!enumVariant(p, &variantBuf[variantCount]))
      break;

    variantBuf[variantCount].span =
        span_to_previous(p, variantBuf[variantCount].span);

    variantCount++;

    if (!match(p, TOKEN_COMMA)) {
      if (!check(p, TOKEN_RIGHT_BRACE))
        error_at_current(p, "Expect ',' or '}' after variant.");
      break;
    }
  }

  // After an error, skip the rest of the body so it isn't read as code
  int depth = 0;

  while (hasBody && !is_at_end(p) && !endsUnclosedBody(p, indent) &&
         (depth > 0 || !check(p, TOKEN_RIGHT_BRACE))) {
    if (check(p, TOKEN_LEFT_BRACE))
      depth++;
    else if (check(p, TOKEN_RIGHT_BRACE))
      depth--;

    advance(p);
  }

  if (hasBody)
    closeList(p, indent, "Expect '}' after enum body.");

  EnumVariantNode *variants = NULL;
  if (variantCount > 0) {
    variants =
        (EnumVariantNode *)astAllocRaw(variantCount * sizeof(EnumVariantNode));
    memcpy(variants, variantBuf, variantCount * sizeof(EnumVariantNode));
  }
  free(variantBuf);

  AstNode *node = new_node(p, NODE_ENUM, start);
  node->as.enum_.name = name;
  node->as.enum_.nameSpan = token_span(p, &name);
  node->as.enum_.numberType = numberType;

  if (genericParamCount > 0) {
    Token *genericParams =
        (Token *)astAllocRaw(genericParamCount * sizeof(Token));
    memcpy(genericParams, genericParamBuf, genericParamCount * sizeof(Token));
    node->as.enum_.genericParams = genericParams;
    node->as.enum_.genericParamSpans =
        copySpans(genericSpanBuf, genericParamCount);
    node->as.enum_.genericBounds =
        copyGenericBounds(genericBoundBuf, genericParamCount);
  } else {
    node->as.enum_.genericParams = NULL;
    node->as.enum_.genericParamSpans = NULL;
    node->as.enum_.genericBounds = NULL;
  }
  node->as.enum_.genericParamCount = genericParamCount;

  node->as.enum_.variants = variants;
  node->as.enum_.variantCount = variantCount;
  return node;
}

// The last name of a path without braces, or one name in them
static UseItem useItem(Parser *p, Token name) {
  UseItem item = {.name = name,
                  .nameSpan = token_span(p, &name),
                  .alias = name,
                  .aliasSpan = token_span(p, &name)};

  if (match(p, TOKEN_AS)) {
    item.alias = consumeDeclarationName(p, "Expect a name after 'as'.");
    item.aliasSpan = token_span(p, &item.alias);
  }

  return item;
}

static AstNode *useDeclaration(Parser *p) {
  Span start = token_span(p, &p->previous);

  if (p->blockDepth > 0)
    parse_error(p, "A 'use' line goes at the top of a file, not in a block.");
  else if (p->hasDeclaration)
    parse_error(p, "A 'use' line goes before every declaration.");

  Token path = {0};
  Token name = consumePatternName(p, "Expect a module's path after 'use'.");
  UseItem itemBuf[256];
  int count = 0;
  bool hasBraces = false;

  while (match(p, TOKEN_COLON_COLON)) {
    path = path.length == 0 ? name : joinPath(path, name);

    if (match(p, TOKEN_LEFT_BRACE)) {
      hasBraces = true;
      break;
    }

    name = consumePathName(p, "Expect a name after '::'.");
  }

  if (hasBraces) {
    if (check(p, TOKEN_RIGHT_BRACE))
      error_at_current(p, "Expect a name between '{' and '}'.");

    while (!check(p, TOKEN_RIGHT_BRACE) && !is_at_end(p)) {
      if (count >= 255) {
        error_at_current(p, "Can't have more than 255 names in one 'use'.");
        break;
      }

      Token item = consumeName(p, "Expect a name.");
      itemBuf[count++] = useItem(p, item);

      if (!match(p, TOKEN_COMMA))
        break;
    }

    consume(p, TOKEN_RIGHT_BRACE, "Expect '}' after the names.");
  } else {
    itemBuf[count++] = useItem(p, name);
  }

  consume(p, TOKEN_SEMICOLON, "Expect ';' after 'use'.");

  AstNode *node = new_node(p, NODE_USE, start);
  node->as.use.path = path;
  node->as.use.pathSpan = path.length > 0 ? token_span(p, &path) : (Span){0};
  node->as.use.hasBraces = hasBraces;
  node->as.use.itemCount = count;
  node->as.use.items =
      (UseItem *)astAllocRaw(((size_t)count + 1) * sizeof(UseItem));
  memcpy(node->as.use.items, itemBuf, (size_t)count * sizeof(UseItem));
  return node;
}

static AstNode *moduleDeclaration(Parser *p) {
  Span start = token_span(p, &p->previous);
  Token name = consumeDeclarationName(p, "Expect module name.");
  bool hasBody = openBody(p, "Expect '{' before module body.");
  int indent = p->previousLineColumn;
  bool hadDeclaration = p->hasDeclaration;
  ArrayNodeData items;

  arrayNodeDataInit(&items);
  p->hasDeclaration = false;

  while (hasBody && !atBodyEnd(p, indent)) {
    const char *itemStart = p->current.start;
    AstNode *item = declaration(p);

    arrayNodeDataWrite(&items, item);
    skipIfStuck(p, itemStart);
  }

  p->hasDeclaration = hadDeclaration;

  if (hasBody)
    closeBody(p, indent, "Expect '}' after module body.");

  AstNode *node = new_node(p, NODE_MODULE, start);
  node->as.module.name = name;
  node->as.module.nameSpan = token_span(p, &name);
  node->as.module.itemCount = items.count;
  node->as.module.items =
      (AstNode **)astAllocRaw(((size_t)items.count + 1) * sizeof(AstNode *));

  if (items.count > 0)
    memcpy(node->as.module.items, items.data,
           (size_t)items.count * sizeof(AstNode *));

  arrayNodeDataFree(&items);
  return node;
}

// Whether a declaration that starts with this token can be marked `pub`
static bool canBePublic(TokenType type) {
  switch (type) {
  case TOKEN_FUN:
  case TOKEN_STRUCT:
  case TOKEN_ENUM:
  case TOKEN_TRAIT:
  case TOKEN_TYPE:
  case TOKEN_LET:
  case TOKEN_VAR:
  case TOKEN_MODULE:
  case TOKEN_USE:
    return true;
  default:
    return false;
  }
}

static AstNode *declaration(Parser *p) {
  AstNode *node = NULL;

  Span start = token_span(p, &p->current);
  bool isPublic = check(p, TOKEN_PUB);

  if (isPublic) {
    isPublic = p->blockDepth == 0 && canBePublic(tsPeek(p->tokens).type);

    if (!isPublic)
      error_at_current(p,
                       "'pub' is only valid on top-level declarations, 'use' "
                       "lines, struct fields and 'impl' methods.");

    advance(p); // 'pub', so the rest of the declaration still parses
  }

  if (p->blockDepth > 0 &&
      (check(p, TOKEN_STRUCT) || check(p, TOKEN_ENUM) || check(p, TOKEN_IMPL) ||
       check(p, TOKEN_TRAIT) || check(p, TOKEN_TYPE))) {
    error_at_current(p, "'struct', 'enum', 'impl', 'trait', and 'type' are "
                        "declarations and can only appear at the top level.");
  }

  if (p->blockDepth > 0 && check(p, TOKEN_MODULE))
    error_at_current(p, "A 'module' block can only be at the top level of a "
                        "file or of another 'module' block.");

  if (match(p, TOKEN_USE)) {
    node = useDeclaration(p);
  } else if (match(p, TOKEN_MODULE)) {
    node = moduleDeclaration(p);
  } else if (match(p, TOKEN_STRUCT)) {
    node = structDeclaration(p);
  } else if (match(p, TOKEN_ENUM)) {
    node = enumDeclaration(p);
  } else if (match(p, TOKEN_IMPL)) {
    node = implDeclaration(p);
  } else if (match(p, TOKEN_TRAIT)) {
    node = traitDeclaration(p);
  } else if (match(p, TOKEN_TYPE)) {
    node = typeAliasDeclaration(p);
  } else if (match(p, TOKEN_NATIVE)) {
    node = nativeDeclaration(p);
  } else if (check(p, TOKEN_FUN) &&
             tsPeek(p->tokens).type != TOKEN_LEFT_PAREN &&
             match(p, TOKEN_FUN)) {
    Span functionStart = token_span(p, &p->previous);
    Token name = consumeDeclarationName(p, "Expect function name.");
    node = functionDeclaration(p, name, /*isMethod=*/false, functionStart);
  } else if (match(p, TOKEN_VAR)) {
    node = varDeclaration(p, /*isMutable=*/true);
  } else if (match(p, TOKEN_LET)) {
    node = varDeclaration(p, /*isMutable=*/false);
  } else {
    node = statement(p);
  }

  if (node->kind != NODE_USE && p->blockDepth == 0)
    p->hasDeclaration = true;

  if (isPublic) {
    node->isPublic = true;
    node->span.startOffset = start.startOffset;
    node->span.startLine = start.startLine;
    node->span.startColumn = start.startColumn;
  }

  if (p->panicMode)
    synchronize(p);

  return node;
}

static void initParser(Parser *parser, const char *source, int fileId,
                       TokenStream *tokens) {
  parser->tokens = tokens;
  parser->source = source;
  parser->fileId = fileId;
  parser->hadError = false;
  parser->errorOffset = 0;
  parser->isMemberName = false;
  parser->panicMode = false;
  parser->statementIndent = 0;
  parser->stringStartLine = 0;
  parser->stringEndLine = 0;
  parser->blockDepth = 0;
  parser->unclosedBraces = 0;
  for (int i = 0; i < tokens->count; i++) {
    if (tokens->tokens[i].type == TOKEN_LEFT_BRACE)
      parser->unclosedBraces++;
    else if (tokens->tokens[i].type == TOKEN_RIGHT_BRACE)
      parser->unclosedBraces--;
  }
  parser->previous = (Token){0};
  parser->current = (Token){0};
  parser->lineColumn = 0;
  parser->previousLineColumn = 0;
  parser->isStdlib = false;
  parser->hasDeclaration = false;
  parser->inImplParams = false;
  parser->inArmPattern = false;
  advance(parser);
}

static bool mayBeInsideABody(const AstNode *node) {
  switch (node->kind) {
  case NODE_FUNCTION:
  case NODE_STRUCT:
  case NODE_IMPL:
  case NODE_TRAIT:
  case NODE_TYPE_ALIAS:
  case NODE_ENUM:
  case NODE_USE:
  case NODE_MODULE:
    return false;
  default:
    return true;
  }
}

static void markBroken(AstNode *node) {
  node->broken = true;

  if (node->kind == NODE_FUNCTION)
    node->as.function.broken = true;
}

static AstNode **parseProgram(const char *source, int fileId, bool isStdlib,
                              int *outCount, bool *hadError, Span *outEnd) {
  TokenStream tokens = lex(source);

  for (int i = 0; i < tokens.count; i++)
    tokens.tokens[i].file = (unsigned)(fileId + 1) & 0xffff;

  Parser parser;
  initParser(&parser, source, fileId, &tokens);
  parser.isStdlib = isStdlib;

  int capacity = 8;
  int count = 0;
  AstNode **ast = (AstNode **)malloc(capacity * sizeof(AstNode *));
  bool unbalanced = parser.unclosedBraces != 0;

  while (!is_at_end(&parser)) {
    if (count >= capacity) {
      capacity *= 2;
      ast = (AstNode **)realloc(ast, capacity * sizeof(AstNode *));
    }
    const char *itemStart = parser.current.start;

    // An extra '}' can have closed the declaration before it too early
    if (unbalanced && count > 0 && check(&parser, TOKEN_RIGHT_BRACE))
      markBroken(ast[count - 1]);

    ast[count++] = declaration(&parser);
    skipIfStuck(&parser, itemStart);
  }

  *outEnd = token_span(&parser, &parser.current); // the EOF token itself

  // After an error, a statement at the top level may belong inside a body.
  // With a brace missing or extra, so may a variable
  if (parser.hadError) {
    for (int i = 0; i < count; i++) {
      bool isVariable =
          ast[i]->kind == NODE_VAR_DECL || ast[i]->kind == NODE_PATTERN_DECL;

      if (!mayBeInsideABody(ast[i]))
        continue;

      if (!isVariable)
        ast[i]->misplaced = true;

      if (unbalanced && !ast[i]->broken) {
        ast[i]->broken = true;
        ast[i]->misplaced = true;
      }
    }
  }

  tsFree(&tokens);

  *outCount = count;
  *hadError = parser.hadError;

  return ast;
}

AstNode **parse(const char *source, int fileId, int *outCount, bool *hadError,
                Span *outEnd) {
  return parseProgram(source, fileId, false, outCount, hadError, outEnd);
}

AstNode **parseStdlib(const char *source, int fileId, int *outCount,
                      bool *hadError, Span *outEnd) {
  return parseProgram(source, fileId, true, outCount, hadError, outEnd);
}

AstNode *parseTypeText(const char *source, bool *hadError) {
  TokenStream tokens = lex(source);

  Parser parser;
  initParser(&parser, source, 0, &tokens);

  parser.isStdlib = true;

  AstNode *type = parseType(&parser);
  consume(&parser, TOKEN_EOF, "Expect end of type.");

  tsFree(&tokens);

  *hadError = parser.hadError;
  return parser.hadError ? NULL : type;
}

static void parse_error_at(Parser *p, Token *token, const char *message) {
  // Kept for errors that aren't reported too, as they also leave out text
  if (!p->isMemberName)
    p->errorOffset = token_span(p, &p->previous).startOffset;

  if (p->panicMode)
    return;

  p->panicMode = true;
  p->hadError = true;

  // A string with no closing quote runs into the next one, so the error is
  // found lines after the mistake
  if (p->stringEndLine != 0 && token->type != TOKEN_ERROR &&
      token->line == p->stringEndLine) {
    char text[256];
    snprintf(text, sizeof(text), "%s A string starting on line %d ends here.",
             message, p->stringStartLine + 1);
    p->stringEndLine = 0;
    sourceErrorAtToken(token, text);
    return;
  }

  sourceErrorAtToken(token, message);
}

static void error_at_current(Parser *p, const char *message) {
  parse_error_at(p, &p->current, message);
}

static void parse_error(Parser *p, const char *message) {
  parse_error_at(p, &p->previous, message);
}
