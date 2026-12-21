#ifndef kirby_hover_docs_h
#define kirby_hover_docs_h

typedef struct {
  // A native function with its `@`, a keyword, or a stdlib type
  const char *name;
  // Markdown
  const char *text;
} HoverDoc;

// Built from docs/hovers/*.md
extern const HoverDoc KIRBY_HOVER_DOCS[];
extern const int KIRBY_HOVER_DOCS_count;

// The markdown that describes `name`, or NULL when there is none
const char *hoverDocFor(const char *name, int length);

#endif
