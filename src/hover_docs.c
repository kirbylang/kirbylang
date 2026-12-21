#include <string.h>

#include "hover_docs.h"

const char *hoverDocFor(const char *name, int length) {
  for (int i = 0; i < KIRBY_HOVER_DOCS_count; i++) {
    const HoverDoc *doc = &KIRBY_HOVER_DOCS[i];

    if ((int)strlen(doc->name) == length &&
        memcmp(doc->name, name, length) == 0)
      return doc->text;
  }

  return NULL;
}
