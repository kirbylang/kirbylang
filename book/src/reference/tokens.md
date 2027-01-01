# Tokens

## Generate Tokens

```c
// src/lexer.h

TokenStream lex(const char *source);
```

```c
// src/token_stream.h

typedef struct {
	Token *tokens;
	int count;
	int capacity;
	int current;
} TokenStream;

void tsInit(TokenStream *ts);
void tsFree(TokenStream *ts);
void tsWrite(TokenStream *ts, Token token);
Token tsPeek(TokenStream *ts);
Token tsPeekNext(TokenStream *ts);
Token tsAdvance(TokenStream *ts);
bool tsIsAtEnd(TokenStream *ts);
```

```c
// src/token.h

typedef struct {
	TokenType type;
	const char *start;
	int length;
	int line;   // line where the token starts, starts at 0
	int column; // bytes from the start of that line, starts at 0
} Token;
```

## TokenType

| Idx | Token                     |         Example |
| --: | :------------------------ | --------------: |
|   0 | `TOKEN_LEFT_PAREN`        |             `(` |
|   1 | `TOKEN_RIGHT_PAREN`       |             `)` |
|   2 | `TOKEN_LEFT_BRACE`        |             `{` |
|   3 | `TOKEN_RIGHT_BRACE`       |             `}` |
|   4 | `TOKEN_LEFT_BRACKET`      |             `[` |
|   5 | `TOKEN_RIGHT_BRACKET`     |             `]` |
|   6 | `TOKEN_COMMA`             |             `,` |
|   7 | `TOKEN_COLON`             |             `:` |
|   8 | `TOKEN_DOT`               |             `.` |
|   9 | `TOKEN_MINUS`             |             `-` |
|  10 | `TOKEN_PLUS`              |             `+` |
|  11 | `TOKEN_SEMICOLON`         |             `;` |
|  12 | `TOKEN_SLASH`             |             `/` |
|  13 | `TOKEN_STAR`              |             `*` |
|  14 | `TOKEN_MODULO`            |             `%` |
|  15 | `TOKEN_COLON_COLON`       |            `::` |
|  16 | `TOKEN_DOT_DOT`           |            `..` |
|  17 | `TOKEN_BANG`              |             `!` |
|  18 | `TOKEN_BANG_EQUAL`        |            `!=` |
|  19 | `TOKEN_EQUAL`             |             `=` |
|  20 | `TOKEN_EQUAL_EQUAL`       |            `==` |
|  21 | `TOKEN_FAT_ARROW`         |            `=>` |
|  22 | `TOKEN_GREATER`           |             `>` |
|  23 | `TOKEN_GREATER_EQUAL`     |            `>=` |
|  24 | `TOKEN_LESS`              |             `<` |
|  25 | `TOKEN_LESS_EQUAL`        |            `<=` |
|  26 | `TOKEN_QUESTION_QUESTION` |            `??` |
|  27 | `TOKEN_IDENTIFIER`        | `StringBuilder` |
|  28 | `TOKEN_STRING`            | `"Hello World"` |
|  29 | `TOKEN_NUMBER`            |       `1234.56` |
|  30 | `TOKEN_NUMBER_SUFFIXED`   |          `12u8` |
|  31 | `TOKEN_INTERP_STRING`     |      `$"Hello"` |
|  32 | `TOKEN_INTERP_START`      |     `$"Hello {` |
|  33 | `TOKEN_INTERP_MIDDLE`     |          `}, {` |
|  34 | `TOKEN_INTERP_END`        |           `}!"` |
|  35 | `TOKEN_AND`               |           `and` |
|  36 | `TOKEN_STRUCT`            |        `struct` |
|  37 | `TOKEN_IMPL`              |          `impl` |
|  38 | `TOKEN_TRAIT`             |         `trait` |
|  39 | `TOKEN_ELSE`              |          `else` |
|  40 | `TOKEN_FALSE`             |         `false` |
|  41 | `TOKEN_FOR`               |           `for` |
|  42 | `TOKEN_FUN`               |           `fun` |
|  43 | `TOKEN_IF`                |            `if` |
|  44 | `TOKEN_OR`                |            `or` |
|  45 | `TOKEN_PUB`               |           `pub` |
|  46 | `TOKEN_RETURN`            |        `return` |
|  47 | `TOKEN_SELF`              |          `self` |
|  48 | `TOKEN_TRUE`              |          `true` |
|  49 | `TOKEN_TYPE`              |          `type` |
|  50 | `TOKEN_VAR`               |           `var` |
|  51 | `TOKEN_LET`               |           `let` |
|  52 | `TOKEN_WHILE`             |         `while` |
|  53 | `TOKEN_BREAK`             |         `break` |
|  54 | `TOKEN_CONTINUE`          |      `continue` |
|  55 | `TOKEN_AS`                |            `as` |
|  56 | `TOKEN_NATIVE`            |        `native` |
|  57 | `TOKEN_CONST`             |         `const` |
|  58 | `TOKEN_ENUM`              |          `enum` |
|  59 | `TOKEN_MATCH`             |         `match` |
|  60 | `TOKEN_USE`               |           `use` |
|  61 | `TOKEN_MODULE`            |        `module` |
|  62 | `TOKEN_SUPER`             |         `super` |
|  63 | `TOKEN_ERROR`             |             n/a |
|  64 | `TOKEN_EOF`               |             n/a |
