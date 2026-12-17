#ifndef kirby_span_table_h
#define kirby_span_table_h

#include "span.h"

typedef struct {
  int pc; // The first bytecode position that came from `span`
  Span span;
} SpanEntry;

// Which part of the source each bytecode position came from. Positions are in
// order, and each entry runs up to the next one.
typedef struct {
  SpanEntry *entries;
  int count;
  int capacity;
} SpanTable;

/**
 * Records that the bytes from `pc` on came from `span`. Call in order of `pc`.
 * Nothing is added when `span` is the same as the last one.
 */
void spanTableAdd(SpanTable *table, int pc, Span span);

// Where the byte at `pc` came from. NO_LINE if the table is empty.
Span spanTableFind(const SpanTable *table, int pc);

void spanTableFree(SpanTable *table);

#endif
