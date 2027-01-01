#include "lsp_module_name.h"
#include "scanner.h"
#include "strbuf.h"

static bool canBeInPath(TokenType type) {
  return type == TOKEN_IDENTIFIER || type == TOKEN_SELF || type == TOKEN_SUPER;
}

const Module *lspModuleNamedAt(const Module *from, const char *text, int offset,
                               LspByteRange *name) {
  const Module *found = NULL;
  Scanner scanner;
  TokenType previous = TOKEN_EOF;
  bool inUseLine = false;
  // The path that ends at the token, and the one before the braces of a `use`
  StrBuf path;
  StrBuf outer;

  sb_init(&path);
  sb_init(&outer);
  initScanner(&scanner, text);

  Token token = scanToken(&scanner);

  while (from != NULL && token.type != TOKEN_EOF &&
         token.start - text <= offset) {
    Token next = scanToken(&scanner);
    int start = (int)(token.start - text);

    if (token.type == TOKEN_USE) {
      inUseLine = true;
      outer.len = 0;
    } else if (token.type == TOKEN_SEMICOLON) {
      inUseLine = false;
    } else if (token.type == TOKEN_LEFT_BRACE && inUseLine) {
      outer.len = 0;

      if (path.len > 0)
        sb_append_bytes(&outer, path.data, path.len);
    } else if (canBeInPath(token.type)) {
      bool isAlias = previous == TOKEN_AS;

      if (previous != TOKEN_COLON_COLON) {
        path.len = 0;

        if (inUseLine && !isAlias && outer.len > 0)
          sb_append_bytes(&path, outer.data, outer.len);
      }

      if (path.len > 0)
        sb_append(&path, "::");

      sb_append_bytes(&path, token.start, (size_t)token.length);

      if (offset < start + token.length &&
          (inUseLine || next.type == TOKEN_COLON_COLON)) {
        found = moduleFind(from, path.data, inUseLine && !isAlias);
        *name = (LspByteRange){start, start + token.length};
      }
    }

    previous = token.type;
    token = next;
  }

  sb_free(&path);
  sb_free(&outer);
  return found;
}
