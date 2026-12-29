#include <string.h>

#include "lsp_type_text.h"
#include "types.h"

void lspHideUnknownTypes(StrBuf *text) {
  size_t length = strlen(UNKNOWN_TYPE_NAME);
  char *found;

  while ((found = strstr(text->data, UNKNOWN_TYPE_NAME)) != NULL) {
    *found = '_';
    memmove(found + 1, found + length, strlen(found + length) + 1);
    text->len -= length - 1;
  }
}
