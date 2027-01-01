#ifndef kirby_token_h
#define kirby_token_h

#include <stdbool.h>

typedef enum {
  // Single-character tokens.
  TOKEN_LEFT_PAREN,
  TOKEN_RIGHT_PAREN,
  TOKEN_LEFT_BRACE,
  TOKEN_RIGHT_BRACE,
  TOKEN_LEFT_BRACKET,
  TOKEN_RIGHT_BRACKET,
  TOKEN_COMMA,
  TOKEN_COLON,
  TOKEN_DOT,
  TOKEN_MINUS,
  TOKEN_PLUS,
  TOKEN_SEMICOLON,
  TOKEN_SLASH,
  TOKEN_STAR,
  TOKEN_MODULO,
  // One or two character tokens.
  TOKEN_COLON_COLON,
  TOKEN_DOT_DOT,
  TOKEN_BANG,
  TOKEN_BANG_EQUAL,
  TOKEN_EQUAL,
  TOKEN_EQUAL_EQUAL,
  TOKEN_FAT_ARROW,
  TOKEN_GREATER,
  TOKEN_GREATER_EQUAL,
  TOKEN_LESS,
  TOKEN_LESS_EQUAL,
  TOKEN_QUESTION_QUESTION,
  // Literals.
  TOKEN_IDENTIFIER,
  TOKEN_STRING,
  // Numbers
  TOKEN_NUMBER,
  TOKEN_NUMBER_SUFFIXED, // e.g. 12u8
  // Interpolated strings.
  TOKEN_INTERP_STRING, // $"text" -- no placeholders
  TOKEN_INTERP_START,  // $"text{
  TOKEN_INTERP_MIDDLE, // }text{
  TOKEN_INTERP_END,    // }text"
  // Keywords.
  TOKEN_AND,
  TOKEN_STRUCT,
  TOKEN_IMPL,
  TOKEN_TRAIT,
  TOKEN_ELSE,
  TOKEN_FALSE,
  TOKEN_FOR,
  TOKEN_FUN,
  TOKEN_IF,
  TOKEN_OR,
  TOKEN_PUB,
  TOKEN_RETURN,
  TOKEN_SELF,
  TOKEN_TRUE,
  TOKEN_TYPE,
  TOKEN_VAR,
  TOKEN_LET,
  TOKEN_WHILE,
  TOKEN_BREAK,
  TOKEN_CONTINUE,
  TOKEN_AS,
  TOKEN_NATIVE,
  TOKEN_CONST,
  TOKEN_ENUM,
  TOKEN_MATCH,
  TOKEN_USE,
  TOKEN_MODULE,
  TOKEN_SUPER,

  TOKEN_ERROR,
  TOKEN_EOF,
  NumberOfDefinedTokens
} TokenType;

// For a token that did not come from source code
#define NO_LINE (-1)
#define NO_COLUMN (-1)

struct Decl;

typedef struct {
  const char *start;
  // The top-level declaration that a name refers to, or NULL when it is not
  // looked up, is a local, or is declared by nothing. The pass over names sets
  // it, and the text stays as it is written.
  const struct Decl *decl;
  TokenType type : 16;
  // 1 + the id of the token's file, or 0 when it has none
  unsigned file : 16;
  int length;
  int line;   // line where the token starts, starts at 0
  int column; // bytes from the start of that line, starts at 0
} Token;

const char *tokenTypeToString(TokenType type);

// True when both tokens have the same text
bool tokensEqual(const Token *a, const Token *b);

// True when the token's text is exactly `text`
bool tokenTextEquals(const Token *token, const char *text);

// An identifier token for a C string. The token does not copy `text`, so it
// must outlive the token.
Token tokenFromCString(const char *text);

// True for the names of the types every program has: unit, bool, string and
// f64
bool tokenIsPrimitiveTypeName(const Token *token);

#endif
