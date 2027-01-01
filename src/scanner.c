#include "scanner.h"

#include <assert.h>
#include <stdio.h>
#include <string.h>

#include "assert.h"
#include "common.h"
#include "number_kind.h"

static bool isDigit(char c);
static bool isAlpha(char c);
static char peek(Scanner *scanner);
static char advance(Scanner *scanner);
static bool isAtEnd(Scanner *scanner);
static char peekNext(Scanner *scanner);
static bool match(Scanner *scanner, char expected);
static Token makeToken(Scanner *scanner, TokenType type);
static Token errorToken(Scanner *scanner, const char *message);
static TokenType checkKeyword(Scanner *scanner, int start, int length,
                              const char *rest, TokenType type);
static TokenType identifierType(Scanner *scanner);
static Token identifier(Scanner *scanner);
static Token number(Scanner *scanner, bool isPosition);
static Token string(Scanner *scanner);
static Token interpSegment(Scanner *scanner, TokenType placeholderType,
                           TokenType endType);
static void skipWhitespace(Scanner *scanner);
static void newLine(Scanner *scanner);

/**
 * Initialize the scanner's state
 */
void initScanner(Scanner *scanner, const char *source) {
  TRACELN("scanner.initScanner()");

  scanner->start = source;
  scanner->current = source;
  scanner->line = 0;
  scanner->lineStart = source;
  scanner->tokenLine = 0;
  scanner->tokenColumn = 0;
  scanner->interpDepth = 0;
  scanner->afterDot = false;
}

/**
 * Advance scanner to the next character and return the associated token
 */
Token scanToken(Scanner *scanner) {
  TRACELN(ANSI_COLOR_GREEN "scanner.scanToken()" ANSI_COLOR_RESET);

  skipWhitespace(scanner);

  scanner->start = scanner->current;
  scanner->tokenLine = scanner->line;
  scanner->tokenColumn = (int)(scanner->current - scanner->lineStart);

  bool afterDot = scanner->afterDot;
  scanner->afterDot = false;

  if (isAtEnd(scanner)) {
    TRACELN(ANSI_COLOR_GREEN
            "scanner.scanToken.isAtEnd = true" ANSI_COLOR_RESET);
    return makeToken(scanner, TOKEN_EOF);
  }

  assert(*scanner->current != '\0');

  char c = advance(scanner);

  if (isAlpha(c))
    return identifier(scanner);

  if (c == '@' && isAlpha(peek(scanner)))
    return identifier(scanner);

  if (c == '$' && peek(scanner) == '"') {
    advance(scanner);
    return interpSegment(scanner, TOKEN_INTERP_START, TOKEN_INTERP_STRING);
  }

  if (isDigit(c))
    return number(scanner, afterDot);

  switch (c) {
  case '(':
    return makeToken(scanner, TOKEN_LEFT_PAREN);
  case ')':
    return makeToken(scanner, TOKEN_RIGHT_PAREN);
  case '{':
    if (scanner->interpDepth > 0)
      scanner->interpBraces[scanner->interpDepth - 1]++;

    return makeToken(scanner, TOKEN_LEFT_BRACE);
  case '}':
    if (scanner->interpDepth > 0) {
      int *open = &scanner->interpBraces[scanner->interpDepth - 1];

      // This `}` closes the placeholder, not a brace inside it.
      if (*open == 0) {
        scanner->interpDepth--;
        return interpSegment(scanner, TOKEN_INTERP_MIDDLE, TOKEN_INTERP_END);
      }

      (*open)--;
    }

    return makeToken(scanner, TOKEN_RIGHT_BRACE);
  case '[':
    return makeToken(scanner, TOKEN_LEFT_BRACKET);
  case ']':
    return makeToken(scanner, TOKEN_RIGHT_BRACKET);
  case ';':
    return makeToken(scanner, TOKEN_SEMICOLON);
  case ',':
    return makeToken(scanner, TOKEN_COMMA);
  case ':':
    return makeToken(scanner,
                     match(scanner, ':') ? TOKEN_COLON_COLON : TOKEN_COLON);
  case '.':
    if (match(scanner, '.'))
      return makeToken(scanner, TOKEN_DOT_DOT);

    scanner->afterDot = true;
    return makeToken(scanner, TOKEN_DOT);
  case '-':
    return makeToken(scanner, TOKEN_MINUS);
  case '+':
    return makeToken(scanner, TOKEN_PLUS);
  case '/':
    return makeToken(scanner, TOKEN_SLASH);
  case '*':
    return makeToken(scanner, TOKEN_STAR);
  case '?':
    return makeToken(scanner, match(scanner, '?') ? TOKEN_QUESTION_QUESTION
                                                  : TOKEN_ERROR);
  case '&':
    return makeToken(scanner, match(scanner, '&') ? TOKEN_AND : TOKEN_ERROR);
  case '|':
    return makeToken(scanner, match(scanner, '|') ? TOKEN_OR : TOKEN_ERROR);
  case '!':
    return makeToken(scanner,
                     match(scanner, '=') ? TOKEN_BANG_EQUAL : TOKEN_BANG);
  case '=':
    if (match(scanner, '=')) {
      return makeToken(scanner, TOKEN_EQUAL_EQUAL);
    }
    if (match(scanner, '>')) {
      return makeToken(scanner, TOKEN_FAT_ARROW);
    }
    return makeToken(scanner, TOKEN_EQUAL);
  case '<':
    return makeToken(scanner,
                     match(scanner, '=') ? TOKEN_LESS_EQUAL : TOKEN_LESS);
  case '>':
    return makeToken(scanner,
                     match(scanner, '=') ? TOKEN_GREATER_EQUAL : TOKEN_GREATER);
  case '%':
    return makeToken(scanner, TOKEN_MODULO);
  case '"':
    return string(scanner);
  }

  return errorToken(scanner, "Unexpected character.");
}

static bool isDigit(char c) { return c >= '0' && c <= '9'; }

static bool isAlpha(char c) {
  return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_';
}

static char peek(Scanner *scanner) {
  char peeked = *scanner->current;

  TRACELN("scanner.peek() -> '%c'", peeked);

  return peeked;
}

static char advance(Scanner *scanner) {
  TRACELN("scanner.advance()");
  if (isAtEnd(scanner))
    return '\0';
  scanner->current++;
  return scanner->current[-1];
}

static bool isAtEnd(Scanner *scanner) { return *scanner->current == '\0'; }

static char peekNext(Scanner *scanner) {
  TRACELN("scanner.peekNext()");
  if (isAtEnd(scanner) || scanner->current[1] == '\0')
    return '\0';
  return scanner->current[1];
}

static bool match(Scanner *scanner, char expected) {
  TRACELN("scanner.match(%s)", &expected);

  if (isAtEnd(scanner))
    return false;
  if (*scanner->current != expected)
    return false;
  scanner->current++;
  return true;
}

static Token makeToken(Scanner *scanner, TokenType type) {
  const char *start = scanner->start;
  int length = (int)(scanner->current - scanner->start);

#ifdef DEBUG_TRACE_EXECUTION
  if (type == TOKEN_IDENTIFIER) {
    const char *typeString = tokenTypeToString(type);
    TRACELN("scanner.makeToken() -> %s = '%.*s'", typeString, length, start);
  } else {
    const char *typeString = tokenTypeToString(type);
    TRACELN("scanner.makeToken() -> %s", typeString);
  }
#endif // DEBUG_TRACE_EXECUTION

  Token token = {0};
  token.type = type;
  token.start = start;
  token.length = length;
  token.line = scanner->tokenLine;
  token.column = scanner->tokenColumn;
  return token;
}

static Token errorToken(Scanner *scanner, const char *message) {
  TRACELN("errorToken() -> %s", message);
  Token token = {0};
  token.type = TOKEN_ERROR;
  token.start = message;
  token.length = (int)strlen(message);
  token.line = scanner->tokenLine;
  token.column = scanner->tokenColumn;
  return token;
}

static TokenType checkKeyword(Scanner *scanner, int start, int length,
                              const char *rest, TokenType type) {
  if (scanner->current - scanner->start == start + length &&
      memcmp(scanner->start + start, rest, length) == 0) {
    return type;
  }

  return TOKEN_IDENTIFIER;
}

static TokenType identifierType(Scanner *scanner) {
  switch (scanner->start[0]) {
  case 'a':
    if (scanner->current - scanner->start > 1) {
      switch (scanner->start[1]) {
      case 'n':
        return checkKeyword(scanner, 2, 1, "d", TOKEN_AND);
      case 's':
        return checkKeyword(scanner, 2, 0, "", TOKEN_AS);
      }
    }
    break;
  case 'b':
    return checkKeyword(scanner, 1, 4, "reak", TOKEN_BREAK);
  case 'c':
    if (scanner->current - scanner->start > 3 && scanner->start[1] == 'o' &&
        scanner->start[2] == 'n') {
      switch (scanner->start[3]) {
      case 's':
        return checkKeyword(scanner, 4, 1, "t", TOKEN_CONST);
      case 't':
        return checkKeyword(scanner, 4, 4, "inue", TOKEN_CONTINUE);
      }
    }
    break;
  case 'e':
    if (scanner->current - scanner->start > 1) {
      switch (scanner->start[1]) {
      case 'l':
        return checkKeyword(scanner, 2, 2, "se", TOKEN_ELSE);
      case 'n':
        return checkKeyword(scanner, 2, 2, "um", TOKEN_ENUM);
      }
    }
    break;
  case 'f':
    if (scanner->current - scanner->start > 1) {
      switch (scanner->start[1]) {
      case 'a':
        return checkKeyword(scanner, 2, 3, "lse", TOKEN_FALSE);
      case 'o':
        return checkKeyword(scanner, 2, 1, "r", TOKEN_FOR);
      case 'u':
        return checkKeyword(scanner, 2, 1, "n", TOKEN_FUN);
      }
    }
    break;
  case 'i':
    if (scanner->current - scanner->start > 1) {
      switch (scanner->start[1]) {
      case 'f':
        return checkKeyword(scanner, 1, 1, "f", TOKEN_IF);
      case 'm':
        return checkKeyword(scanner, 1, 3, "mpl", TOKEN_IMPL);
      }
    }
    break;
  case 'l':
    return checkKeyword(scanner, 1, 2, "et", TOKEN_LET);
  case 'm':
    if (scanner->current - scanner->start > 1) {
      switch (scanner->start[1]) {
      case 'a':
        return checkKeyword(scanner, 2, 3, "tch", TOKEN_MATCH);
      case 'o':
        return checkKeyword(scanner, 2, 4, "dule", TOKEN_MODULE);
      }
    }
    break;
  case 'n':
    return checkKeyword(scanner, 1, 5, "ative", TOKEN_NATIVE);
  case 'o':
    return checkKeyword(scanner, 1, 1, "r", TOKEN_OR);
  case 'p':
    if (scanner->current - scanner->start > 1) {
      switch (scanner->start[1]) {
      case 'u':
        return checkKeyword(scanner, 2, 1, "b", TOKEN_PUB);
      }
    }

    break;
  case 'r':
    return checkKeyword(scanner, 1, 5, "eturn", TOKEN_RETURN);
  case 's':
    if (scanner->current - scanner->start > 1) {
      switch (scanner->start[1]) {
      case 'e':
        return checkKeyword(scanner, 2, 2, "lf", TOKEN_SELF);
      case 't':
        return checkKeyword(scanner, 2, 4, "ruct", TOKEN_STRUCT);
      case 'u':
        return checkKeyword(scanner, 2, 3, "per", TOKEN_SUPER);
      }
    }
    break;
  case 't':
    if (scanner->current - scanner->start > 1) {
      switch (scanner->start[1]) {
      case 'r':
        if (scanner->current - scanner->start > 2) {
          switch (scanner->start[2]) {
          case 'u':
            return checkKeyword(scanner, 3, 1, "e", TOKEN_TRUE);
          case 'a':
            return checkKeyword(scanner, 3, 2, "it", TOKEN_TRAIT);
          }
        }
        break;
      case 'y':
        return checkKeyword(scanner, 2, 2, "pe", TOKEN_TYPE);
      }
    }
    break;
  case 'u':
    return checkKeyword(scanner, 1, 2, "se", TOKEN_USE);
  case 'v':
    return checkKeyword(scanner, 1, 2, "ar", TOKEN_VAR);
  case 'w':
    return checkKeyword(scanner, 1, 4, "hile", TOKEN_WHILE);
  }

  return TOKEN_IDENTIFIER;
}

static Token identifier(Scanner *scanner) {
  TRACELN("scanner.identifier()");

  while (isAlpha(peek(scanner)) || isDigit(peek(scanner)))
    advance(scanner);
  return makeToken(scanner, identifierType(scanner));
}

// Length of the type name at the cursor if it is a number suffix, otherwise 0.
// The letter may be upper case: `12U8`.
static int numberSuffixLength(Scanner *scanner) {
  for (int kind = 0; kind < NUMBER_KIND_COUNT; kind++) {
    const NumberKindInfo *info = numberKindInfo((NumberKind)kind);

    int length = (int)strlen(info->name);
    bool matches = true;

    for (int i = 0; i < length && matches; i++) {
      char expected = info->name[i];
      char actual = scanner->current[i];

      if (i == 0 && actual >= 'A' && actual <= 'Z')
        actual = (char)(actual - 'A' + 'a');

      matches = actual == expected;
    }

    if (matches)
      return length;
  }

  return 0;
}

static Token number(Scanner *scanner, bool isPosition) {
  TRACELN("scanner.number()");

  while (isDigit(peek(scanner)))
    advance(scanner);

  // Look for a fractional part.
  if (!isPosition && peek(scanner) == '.' && isDigit(peekNext(scanner))) {
    // Consume the ".".
    advance(scanner);

    while (isDigit(peek(scanner)))
      advance(scanner);
  }

  int suffixLength = numberSuffixLength(scanner);
  if (suffixLength > 0) {
    for (int i = 0; i < suffixLength; i++)
      advance(scanner);

    return makeToken(scanner, TOKEN_NUMBER_SUFFIXED);
  }

  return makeToken(scanner, TOKEN_NUMBER);
}

static Token string(Scanner *scanner) {
  TRACELN("scanner.string()");

  while (peek(scanner) != '"' && !isAtEnd(scanner)) {
    if (peek(scanner) == '\\' && peekNext(scanner) != '\0') {
      advance(scanner);
    }

    if (advance(scanner) == '\n')
      newLine(scanner);
  }

  if (isAtEnd(scanner))
    return errorToken(scanner, "Unterminated string.");

  // The closing quote.
  advance(scanner);
  return makeToken(scanner, TOKEN_STRING);
}

/**
 * Scans the literal text of an interpolated string up to the next single `{`
 * (a placeholder starts) or the closing `"` (the string ends).
 *
 * Literal `{` and `}` are written as `print $"{{Hello}}" // {Hello}`
 *
 * Returns `placeholderType` when the text ends at `{`, and `endType` when it
 * ends at `"`.
 */
static Token interpSegment(Scanner *scanner, TokenType placeholderType,
                           TokenType endType) {
  TRACELN("scanner.interpSegment()");

  while (peek(scanner) != '"' && !isAtEnd(scanner)) {
    if (peek(scanner) == '{') {
      // `{{` is a literal brace, not a placeholder.
      if (peekNext(scanner) != '{')
        break;

      advance(scanner);
    }

    if (peek(scanner) == '\\' && peekNext(scanner) != '\0') {
      advance(scanner);
    }

    if (advance(scanner) == '\n')
      newLine(scanner);
  }

  if (isAtEnd(scanner))
    return errorToken(scanner, "Unterminated string.");

  if (advance(scanner) == '{') {
    if (scanner->interpDepth == MAX_INTERP_DEPTH)
      return errorToken(scanner, "Interpolated strings nested too deeply.");

    // A placeholder opens.
    scanner->interpBraces[scanner->interpDepth++] = 0;
    return makeToken(scanner, placeholderType);
  }

  return makeToken(scanner, endType);
}

static void skipWhitespace(Scanner *scanner) {
  TRACELN("\nscanner.skipWhitespace()\n");

  for (;;) {
    char c = peek(scanner);
    switch (c) {
    case ' ':
    case '\r':
    case '\t':
      advance(scanner);
      break;
    case '\n':
      advance(scanner);
      newLine(scanner);
      break;
    case '#':
      if (peekNext(scanner) == '!') {
        while (peek(scanner) != '\n' && !isAtEnd(scanner))
          advance(scanner);
      } else {
        return;
      }
      break;
    case '/':
      if (peekNext(scanner) == '/') {
        while (peek(scanner) != '\n' && !isAtEnd(scanner))
          advance(scanner);
      } else {
        return;
      }
      break;
    default:
      return;
    }
  }
}

// Called just after a '\n' is consumed
static void newLine(Scanner *scanner) {
  scanner->line++;
  scanner->lineStart = scanner->current;
}
