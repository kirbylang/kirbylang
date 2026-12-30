#include <stdio.h>

#include "ast.h"
#include "debug.h"
#include "object.h"
#include "value.h"

void disassembleChunk(Chunk *chunk, const char *name) {
  fprintf(stderr, "== %s ==\n", name);

  for (int offset = 0; offset < chunk->count;) {
    offset = disassembleInstruction(chunk, offset);
  }
}

static int simpleInstruction(const char *name, int offset) {
  fprintf(stderr, "%s\n", name);
  return offset + 1;
}

static int byteInstruction(const char *name, Chunk *chunk, int offset) {
  uint8_t slot = chunk->code[offset + 1];
  fprintf(stderr, "%-16s %4d\n", name, slot);
  return offset + 2;
}

static int jumpInstruction(const char *name, int sign, Chunk *chunk,
                           int offset) {
  uint16_t jump = (uint16_t)(chunk->code[offset + 1] << 8);
  jump |= chunk->code[offset + 2];
  fprintf(stderr, "%-16s %4d -> %d\n", name, offset, offset + 3 + sign * jump);
  return offset + 3;
}

static int constantInstruction(const char *name, Chunk *chunk, int offset) {
  uint8_t constant = chunk->code[offset + 1];
  fprintf(stderr, "%-16s %4d '", name, constant);
  printValueToErr(chunk->constants.values[constant]);
  fprintf(stderr, "'\n");

  return offset + 2;
}

// A constant index followed by a one-byte flag, e.g. OP_FIELD.
static int fieldInstruction(const char *name, Chunk *chunk, int offset) {
  uint8_t constant = chunk->code[offset + 1];
  uint8_t public = chunk->code[offset + 2];
  uint8_t mutable = chunk->code[offset + 3];
  fprintf(stderr, "%-16s %4d '", name, constant);
  printValueToErr(chunk->constants.values[constant]);
  fprintf(stderr, "' %s", public ? "public" : "private");
  fprintf(stderr, " %s\n", mutable ? "mutable" : "immutable");
  return offset + 4;
}

static int traitMethodInstruction(Chunk *chunk, int offset) {
  uint8_t name = chunk->code[offset + 1];
  uint8_t qualified = chunk->code[offset + 2];
  fprintf(stderr, "%-16s %4d '", "OP_TRAIT_METHOD", name);
  printValueToErr(chunk->constants.values[name]);
  fprintf(stderr, "' %4d '", qualified);
  printValueToErr(chunk->constants.values[qualified]);
  fprintf(stderr, "'\n");
  return offset + 3;
}

static int invokeInstruction(const char *name, Chunk *chunk, int offset) {
  uint8_t constant = chunk->code[offset + 1];
  uint8_t argCount = chunk->code[offset + 2];
  fprintf(stderr, "%-16s (%d args) %4d '", name, argCount, constant);
  printValueToErr(chunk->constants.values[constant]);
  fprintf(stderr, "'\n");
  return offset + 3;
}

// A name constant and a value count
static int declareVariantInstruction(const char *name, Chunk *chunk,
                                     int offset) {
  uint8_t constant = chunk->code[offset + 1];
  uint8_t count = chunk->code[offset + 2];
  fprintf(stderr, "%-16s %4d '", name, constant);
  printValueToErr(chunk->constants.values[constant]);
  fprintf(stderr, "' (%d values)\n", count);
  return offset + 3;
}

// A variant's index in its enum, then its name
static void printVariantIndexAndName(const char *name, Chunk *chunk,
                                     int offset) {
  uint16_t index = (uint16_t)(chunk->code[offset + 1] << 8);
  index |= chunk->code[offset + 2];
  fprintf(stderr, "%-16s %4d '", name, index);
  printValueToErr(chunk->constants.values[chunk->code[offset + 3]]);
  fprintf(stderr, "'");
}

static int variantIndexInstruction(const char *name, Chunk *chunk, int offset) {
  printVariantIndexAndName(name, chunk, offset);
  fprintf(stderr, "\n");
  return offset + 4;
}

static int newVariantInstruction(const char *name, Chunk *chunk, int offset) {
  printVariantIndexAndName(name, chunk, offset);
  fprintf(stderr, " (%d values)\n", chunk->code[offset + 4]);
  return offset + 5;
}

int disassembleInstruction(Chunk *chunk, int offset) {
  fprintf(stderr, "%04d ", offset);

  int line = chunkSpan(chunk, offset).startLine;

  if (offset > 0 && line == chunkSpan(chunk, offset - 1).startLine) {
    fprintf(stderr, "   | ");
  } else {
    fprintf(stderr, "%4d ", line + 1);
  }

  uint8_t instruction = chunk->code[offset];
  switch (instruction) {
  case OP_PRINT:
    return simpleInstruction("OP_PRINT", offset);
  case OP_RETURN:
    return simpleInstruction("OP_RETURN", offset);
  case OP_NEGATE:
    return simpleInstruction("OP_NEGATE", offset);
  case OP_CONSTANT:
    return constantInstruction("OP_CONSTANT", chunk, offset);
  case OP_UNIT:
    return simpleInstruction("OP_UNIT", offset);
  case OP_TRUE:
    return simpleInstruction("OP_TRUE", offset);
  case OP_FALSE:
    return simpleInstruction("OP_FALSE", offset);
  case OP_GET_LOCAL:
    return byteInstruction("OP_GET_LOCAL", chunk, offset);
  case OP_SET_LOCAL:
    return byteInstruction("OP_SET_LOCAL", chunk, offset);
  case OP_GET_GLOBAL:
    return constantInstruction("OP_GET_GLOBAL", chunk, offset);
  case OP_SET_GLOBAL:
    return constantInstruction("OP_SET_GLOBAL", chunk, offset);
  case OP_DEFINE_GLOBAL:
    return constantInstruction("OP_DEFINE_GLOBAL", chunk, offset);
  case OP_EQUAL:
    return simpleInstruction("OP_EQUAL", offset);
  case OP_GREATER:
    return simpleInstruction("OP_GREATER", offset);
  case OP_LESS:
    return simpleInstruction("OP_LESS", offset);
  case OP_LESS_EQUAL:
    return simpleInstruction("OP_LESS_EQUAL", offset);
  case OP_GREATER_EQUAL:
    return simpleInstruction("OP_GREATER_EQUAL", offset);
  case OP_ADD:
    return simpleInstruction("OP_ADD", offset);
  case OP_MODULO:
    return simpleInstruction("OP_MODULO", offset);
  case OP_SUBTRACT:
    return simpleInstruction("OP_SUBTRACT", offset);
  case OP_MULTIPLY:
    return simpleInstruction("OP_MULTIPLY", offset);
  case OP_DIVIDE:
    return simpleInstruction("OP_DIVIDE", offset);
  case OP_NOT:
    return simpleInstruction("OP_NOT", offset);
  case OP_BIND_METHOD:
    return simpleInstruction("OP_BIND_METHOD", offset);
  case OP_POP:
    return simpleInstruction("OP_POP", offset);
  case OP_JUMP:
    return jumpInstruction("OP_JUMP", 1, chunk, offset);
  case OP_JUMP_IF_FALSE:
    return jumpInstruction("OP_JUMP_IF_FALSE", 1, chunk, offset);
  case OP_LOOP:
    return jumpInstruction("OP_LOOP", -1, chunk, offset);
  case OP_CALL:
    return byteInstruction("OP_CALL", chunk, offset);
  case OP_CLOSURE: {
    offset++;
    uint8_t constant = chunk->code[offset++];
    fprintf(stderr, "%-16s %4d ", "OP_CLOSURE", constant);
    printValueToErr(chunk->constants.values[constant]);
    fprintf(stderr, "\n");

    ObjFunction *function = AS_FUNCTION(chunk->constants.values[constant]);
    for (int j = 0; j < function->upvalueCount; j++) {
      int isLocal = chunk->code[offset++];
      int index = chunk->code[offset++];
      fprintf(stderr, "%04d      |                     %s %d\n", offset - 2,
              isLocal ? "local" : "upvalue", index);
    }

    return offset;
  }
  case OP_GET_UPVALUE: {
    return byteInstruction("OP_GET_UPVALUE", chunk, offset);
  }
  case OP_SET_UPVALUE: {
    return byteInstruction("OP_SET_UPVALUE", chunk, offset);
  }
  case OP_CLOSE_UPVALUE:
    return simpleInstruction("OP_CLOSE_UPVALUE", offset);
  case OP_STRUCT:
    return constantInstruction("OP_STRUCT", chunk, offset);
  case OP_ENUM:
    return constantInstruction("OP_ENUM", chunk, offset);
  case OP_GET_PROPERTY:
    return constantInstruction("OP_GET_PROPERTY", chunk, offset);
  case OP_GET_METHOD:
    return constantInstruction("OP_GET_METHOD", chunk, offset);
  case OP_SET_PROPERTY:
    return constantInstruction("OP_SET_PROPERTY", chunk, offset);
  case OP_STRUCT_INIT:
    return byteInstruction("OP_STRUCT_INIT", chunk, offset);
  case OP_FIELD:
    return fieldInstruction("OP_FIELD", chunk, offset);
  case OP_METHOD:
    return constantInstruction("OP_METHOD", chunk, offset);
  case OP_VARIANT:
    return declareVariantInstruction("OP_VARIANT", chunk, offset);
  case OP_GET_VARIANT:
    return variantIndexInstruction("OP_GET_VARIANT", chunk, offset);
  case OP_VARIANT_NUMBER:
    return variantIndexInstruction("OP_VARIANT_NUMBER", chunk, offset);
  case OP_TRAIT_METHOD:
    return traitMethodInstruction(chunk, offset);
  case OP_INVOKE:
    return invokeInstruction("OP_INVOKE", chunk, offset);
  case OP_INVOKE_METHOD:
    return invokeInstruction("OP_INVOKE_METHOD", chunk, offset);
  case OP_LIST:
    return byteInstruction("OP_LIST", chunk, offset);
  case OP_ARRAY:
    return byteInstruction("OP_ARRAY", chunk, offset);
  case OP_TUPLE:
    return byteInstruction("OP_TUPLE", chunk, offset);
  case OP_GET_TUPLE_ITEM:
    return byteInstruction("OP_GET_TUPLE_ITEM", chunk, offset);
  case OP_ASSERT_LENGTH:
    return byteInstruction("OP_ASSERT_LENGTH", chunk, offset);
  case OP_GET_FIXED_INDEX:
    return byteInstruction("OP_GET_FIXED_INDEX", chunk, offset);
  case OP_ASSERT_MIN_LENGTH:
    return byteInstruction("OP_ASSERT_MIN_LENGTH", chunk, offset);
  case OP_NO_MATCH:
    return simpleInstruction("OP_NO_MATCH", offset);
  case OP_TEST_LENGTH:
    return byteInstruction("OP_TEST_LENGTH", chunk, offset);
  case OP_TEST_MIN_LENGTH:
    return byteInstruction("OP_TEST_MIN_LENGTH", chunk, offset);
  case OP_NEW_VARIANT:
    return newVariantInstruction("OP_NEW_VARIANT", chunk, offset);
  case OP_TEST_VARIANT:
    return variantIndexInstruction("OP_TEST_VARIANT", chunk, offset);
  case OP_GET_VARIANT_VALUE:
    return byteInstruction("OP_GET_VARIANT_VALUE", chunk, offset);
  case OP_GET_INDEX:
    return simpleInstruction("OP_GET_INDEX", offset);
  case OP_SET_INDEX:
    return simpleInstruction("OP_SET_INDEX", offset);
  case OP_CLOSE_BLOCK_EXPR:
    return byteInstruction("OP_CLOSE_BLOCK_EXPR", chunk, offset);
  case OP_CAST: {
    offset++;
    uint8_t target = chunk->code[offset++];
    fprintf(stderr, "%-16s %s\n", "OP_CAST",
            target < NUMBER_KIND_COUNT ? numberKindInfo(target)->name : "?");
    return offset;
  }
  default:
    fprintf(stderr, "Unknown opcode %d\n", instruction);
    return offset + 1;
  }
}
