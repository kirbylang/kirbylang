#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "common.h"
#include "span_table.h"

void spanTableAdd(SpanTable *table, int pc, Span span) {
  if (table->count > 0 &&
      memcmp(&table->entries[table->count - 1].span, &span, sizeof(Span)) == 0)
    return;

  if (table->count == table->capacity) {
    table->capacity = table->capacity == 0 ? 8 : table->capacity * 2;
    table->entries = (SpanEntry *)realloc(
        table->entries, sizeof(SpanEntry) * (size_t)table->capacity);

    if (table->entries == NULL) {
      fprintf(stderr, "Out of memory for the span table\n");
      exit(EXIT_CODE_OS_ERR);
    }
  }

  table->entries[table->count++] = (SpanEntry){pc, span};
}

Span spanTableFind(const SpanTable *table, int pc) {
  int low = 0;
  int high = table->count;

  // Find the last entry that starts at or before `pc`
  while (low < high) {
    int middle = low + (high - low) / 2;

    if (table->entries[middle].pc <= pc) {
      low = middle + 1;
    } else {
      high = middle;
    }
  }

  return low == 0 ? spanOfLine(NO_LINE) : table->entries[low - 1].span;
}

void spanTableFree(SpanTable *table) {
  free(table->entries);
  *table = (SpanTable){0};
}
