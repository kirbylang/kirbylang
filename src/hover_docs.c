#include <string.h>

#include "hover_docs.h"

const char *hoverDocFor(const char *name, int length) {
  // self.md describes `Self` too. Two files can't differ only in case on every
  // system.
  if (length == 4 && memcmp(name, "Self", 4) == 0)
    name = "self";

  for (int i = 0; i < KIRBY_HOVER_DOCS_count; i++) {
    const HoverDoc *doc = &KIRBY_HOVER_DOCS[i];

    if ((int)strlen(doc->name) == length &&
        memcmp(doc->name, name, length) == 0)
      return doc->text;
  }

  return NULL;
}
