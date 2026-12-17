#ifndef kirby_chunk_h
#define kirby_chunk_h

#include "common.h"
#include "gc.h"
#include "opcode.h"
#include "span_table.h"
#include "value.h"

/**
 * A runtime bytecode chunk: the compiled bytecode, line information, and
 * constant pool for one function.
 */
typedef struct {
  int count;
  int capacity;
  uint8_t *code;
  int *lines;
  ValueArray constants;
  // Empty unless the VM keeps tooling data
  SpanTable spans;
} Chunk;

/**
 * Initialize a new chunk
 */
void initChunk(Chunk *chunk);

/**
 * Free a chunk's memory
 */
void freeChunk(GC *gc, Chunk *chunk);

/**
 * Write a single byte to the chunk
 */
void writeChunk(GC *gc, Chunk *chunk, uint8_t byte, int line);

/**
 * Where the instruction at `offset` came from. Without a span table, only the
 * first line is known.
 */
Span chunkSpan(const Chunk *chunk, int offset);

/**
 * Add a new value to a chunk's constant pool
 */
int addConstantToChunk(GC *gc, Chunk *chunk, Value value);

#endif
