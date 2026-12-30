#ifndef kirby_opcode_h
#define kirby_opcode_h

#include <stdbool.h>

/**
 * Kirby's bytecode instruction set.
 */
typedef enum {
  OP_CONSTANT,      // 0
  OP_UNIT,          // 1
  OP_TRUE,          // 2
  OP_FALSE,         // 3
  OP_ADD,           // 4
  OP_SUBTRACT,      // 5
  OP_MULTIPLY,      // 6
  OP_DIVIDE,        // 7
  OP_MODULO,        // 8
  OP_NEGATE,        // 9
  OP_PRINT,         // 10; TODO: Remove this
  OP_RETURN,        // 11
  OP_EQUAL,         // 12
  OP_NOT,           // 13
  OP_POP,           // 14
  OP_CLOSE_UPVALUE, // 15
  OP_DEFINE_GLOBAL, // 16
  OP_GET_GLOBAL,    // 17
  OP_SET_GLOBAL,    // 18
  OP_GET_UPVALUE,   // 19
  OP_SET_UPVALUE,   // 20
  OP_GET_LOCAL,     // 21
  OP_SET_LOCAL,     // 22
  OP_JUMP_IF_FALSE, // 23
  OP_JUMP,          // 24
  OP_LOOP,          // 25
  OP_GREATER,       // 26
  OP_LESS,          // 27
  OP_CALL,          // 28
  OP_CLOSURE,       // 29
  OP_STRUCT,        // 30
  OP_STRUCT_INIT,   // 31; The struct's { field: value, } initializer
  OP_FIELD, // operands: name constant index, visibility flag (0 = private, 1 =
            // public), which only the disassembly shows
  OP_GET_PROPERTY,     // 33
  OP_SET_PROPERTY,     // 34
  OP_METHOD,           // 35
  OP_INVOKE,           // 36
  OP_LIST,             // 37
  OP_GET_INDEX,        // 38
  OP_SET_INDEX,        // 39
  OP_CLOSE_BLOCK_EXPR, // 40
  OP_CAST,             // 41; operand: target number kind (0 = f64, 1 = u8)
  OP_ARRAY,            // 42; operand: item count. A fixed size array
  OP_TRAIT_METHOD,     // 43; operands: name constant, qualified name constant
  OP_LESS_EQUAL,       // 44
  OP_GREATER_EQUAL,    // 45
  OP_BIND_METHOD, // 46; a value and a built-in type's method become one value
  OP_VARIANT,     // 47; operands: name constant, value count; adds the next
                  // variant to the enum on the stack
  OP_GET_VARIANT, // 48; operand: u16 index; an enum becomes its variant
                  // with no values at that index
  OP_VARIANT_NUMBER, // 49; operand: u16 index; pops a number and gives it to
                     // the variant at that index
  // Sentinel
  OP_TUPLE,             // 50; operand: item count
  OP_GET_TUPLE_ITEM,    // 51; operand: position
  OP_ASSERT_LENGTH,     // 52; operand: length; pops a list or array, which must
                        // have it
  OP_GET_FIXED_INDEX,   // 53; operand: index. Like OP_GET_INDEX, with the index
                        // in the instruction
  OP_ASSERT_MIN_LENGTH, // 54; operand: length; like OP_ASSERT_LENGTH, but at
                        // least that many items is enough
  OP_NO_MATCH,          // 55; a runtime error: no arm of a match fits the value
  OP_TEST_LENGTH, // 56; operand: length; a list or array becomes whether it has
                  // exactly that many items
  OP_TEST_MIN_LENGTH, // 57; operand: length; like OP_TEST_LENGTH, but at least
                      // that many items is enough
  OP_NEW_VARIANT,     // 58; operands: u16 index, value count; an enum and the
                  // values of its variant at that index become a new variant
  OP_TEST_VARIANT, // 59; operand: u16 index; a variant becomes whether it is
                   // the one at that index
  OP_GET_VARIANT_VALUE, // 60; operand: position; a variant becomes the value
                        // it holds there
  OP_ENUM,              // 61; operand: name constant; pushes a new enum
  OP_GET_METHOD,    // 62; operand: name constant. Like OP_GET_PROPERTY, for a
                    // struct with a private field that has the same name
  OP_INVOKE_METHOD, // 63; operands: name constant, argument count. Like
                    // OP_INVOKE, for such a struct
  OP_COUNT,
} OpCode;

/**
 * How an instruction is encoded and how it changes the stack. The compiler
 * follows these to track the stack height as it emits bytecode.
 */
typedef struct {
  /**
   * Is this a known OP code?
   *
   * The other fields in OpInfo are 0 if this if false.
   */
  bool isKnownOp;

  /**
   * How many operand bytes will be present after this OP code? `0` if this OP
   * is an operand.
   *
   * Special Case: `OP_CLOSURE` is also followed by 2 bytes per variable its
   * function captures.
   */
  int operandBytes;

  /**
   * What is the affect this OP has on the stack height? e.g. push = +1, pop =
   * -1
   *
   * `perCount` adds to this.
   */
  int stackEffect;

  /**
   * Which operand byte holds a count, such as OP_CALL's argCount, or -1 when
   * the effect is fixed.
   */
  int countOperand;

  /**
   * Stack change per unit of that count, e.g. -1 per argument for OP_CALL.
   */
  int perCount;
} OpInfo;

const OpInfo *opInfo(OpCode op);

#endif
