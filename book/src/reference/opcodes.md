# Opcodes

| Index | Opcode                 | Operand(s)                         |      Stack | Notes                                                                                                          |
| ----: | ---------------------- | ---------------------------------- | ---------: | -------------------------------------------------------------------------------------------------------------- |
|   `0` | `OP_CONSTANT`          | `index`                            |         +1 |                                                                                                                |
|   `1` | `OP_UNIT`              |                                    |         +1 |                                                                                                                |
|   `2` | `OP_TRUE`              |                                    |         +1 |                                                                                                                |
|   `3` | `OP_FALSE`             |                                    |         +1 |                                                                                                                |
|   `4` | `OP_ADD`               |                                    |      -2 +1 |                                                                                                                |
|   `5` | `OP_SUBTRACT`          |                                    |      -2 +1 |                                                                                                                |
|   `6` | `OP_MULTIPLY`          |                                    |      -2 +1 |                                                                                                                |
|   `7` | `OP_DIVIDE`            |                                    |      -2 +1 |                                                                                                                |
|   `8` | `OP_MODULO`            |                                    |      -2 +1 |                                                                                                                |
|   `9` | `OP_NEGATE`            |                                    |      -1 +1 |                                                                                                                |
|  `10` | `OP_PRINT`             |                                    |         -1 |                                                                                                                |
|  `11` | `OP_RETURN`            |                                    |         -1 | Discards the call's frame, then pushes the value for the caller.                                               |
|  `12` | `OP_EQUAL`             |                                    |      -2 +1 | Built-in equality. `==` on structs and generic parameters is compiled to `OP_INVOKE` of `equals` instead.      |
|  `13` | `OP_NOT`               |                                    |      -1 +1 |                                                                                                                |
|  `14` | `OP_POP`               |                                    |         -1 |                                                                                                                |
|  `15` | `OP_CLOSE_UPVALUE`     |                                    |         -1 | Moves the captured value off the stack first.                                                                  |
|  `16` | `OP_DEFINE_GLOBAL`     | `index`                            |         -1 |                                                                                                                |
|  `17` | `OP_GET_GLOBAL`        | `index`                            |         +1 |                                                                                                                |
|  `18` | `OP_SET_GLOBAL`        | `index`                            |          0 | Leaves the assigned value on the stack.                                                                        |
|  `19` | `OP_GET_UPVALUE`       | `slot`                             |         +1 |                                                                                                                |
|  `20` | `OP_SET_UPVALUE`       | `slot`                             |          0 | Leaves the assigned value on the stack.                                                                        |
|  `21` | `OP_GET_LOCAL`         | `slot`                             |         +1 |                                                                                                                |
|  `22` | `OP_SET_LOCAL`         | `slot`                             |          0 | Leaves the assigned value on the stack.                                                                        |
|  `23` | `OP_JUMP_IF_FALSE`     | `jumpOffset`                       |          0 | Reads the condition without popping it.                                                                        |
|  `24` | `OP_JUMP`              | `jumpOffset`                       |          0 |                                                                                                                |
|  `25` | `OP_LOOP`              | `jumpOffset`                       |          0 |                                                                                                                |
|  `26` | `OP_GREATER`           |                                    |      -2 +1 |                                                                                                                |
|  `27` | `OP_LESS`              |                                    |      -2 +1 |                                                                                                                |
|  `28` | `OP_CALL`              | `argCount`                         |  -(n+1) +1 | Pops the callee and its n arguments.                                                                           |
|  `29` | `OP_CLOSURE`           | `index`, `isLocal`, `upvalueIndex` |         +1 | See [below](#op_closure).                                                                                      |
|  `30` | `OP_STRUCT`            | `name`                             |         +1 | Pushes a new struct with no fields. The constant at `name` is its name.                                        |
|  `31` | `OP_STRUCT_INIT`       | `initFieldCount`                   | -(2n+1) +1 | Pops the struct and a name and value per field.                                                                |
|  `32` | `OP_FIELD`             | `index`, `isPublic`, `isMutable`   |          0 |                                                                                                                |
|  `33` | `OP_GET_PROPERTY`      | `index`                            |      -1 +1 |                                                                                                                |
|  `34` | `OP_SET_PROPERTY`      | `index`                            |      -2 +1 | Pops the object and value, then pushes the value.                                                              |
|  `35` | `OP_METHOD`            | `index`                            |         -1 | Pops the method; the struct stays.                                                                             |
|  `36` | `OP_INVOKE`            | `index`, `argCount`                |  -(n+1) +1 | Pops the receiver and its n arguments, and calls the method named by the constant at `index`.                  |
|  `37` | `OP_LIST`              | `itemCount`                        |      -n +1 | Makes a list from the top n values.                                                                            |
|  `38` | `OP_GET_INDEX`         |                                    |      -2 +1 |                                                                                                                |
|  `39` | `OP_SET_INDEX`         |                                    |      -3 +1 |                                                                                                                |
|  `40` | `OP_CLOSE_BLOCK_EXPR`  | `localCount`                       |  -(n+1) +1 | Pops the block's value and its n locals, closing any captured ones, then pushes the value back.                |
|  `41` | `OP_CAST`              | `targetType`                       |          0 | Converts the value to the target number kind; the result takes its place on the stack.                         |
|  `42` | `OP_ARRAY`             | `itemCount`                        |      -n +1 | Makes an array from the top n values.                                                                          |
|  `43` | `OP_TRAIT_METHOD`      | `index`, `index`                   |         -1 | Pops the method, like `OP_METHOD`, and binds it under a second name, the trait's, such as `Display.to_string`. |
|  `44` | `OP_LESS_EQUAL`        |                                    |      -2 +1 | False when either float is `NaN`.                                                                              |
|  `45` | `OP_GREATER_EQUAL`     |                                    |      -2 +1 | False when either float is `NaN`.                                                                              |
|  `46` | `OP_BIND_METHOD`       |                                    |      -2 +1 | Makes one value of a built-in type's method and the value it runs on.                                          |
|  `47` | `OP_VARIANT`           | `name`, `valueCount`               |          0 | Adds the next variant to the enum on top of the stack. The constant at `name` is its name, and `valueCount` is how many values it holds. Its position is the number of variants the enum already has. |
|  `48` | `OP_GET_VARIANT`       | `index` (2 bytes), `name`          |          0 | The enum on top of the stack becomes its variant at `index`, counting from 0 in declared order. The variant holds no values. The constant at `name` is the variant's name, shown in listings and ignored when running. |
|  `49` | `OP_VARIANT_NUMBER`    | `index` (2 bytes), `name`          |         -1 | Pops a number and gives it to the variant at `index` of the enum below it. `name` is as in `OP_GET_VARIANT`.   |
|  `50` | `OP_TUPLE`             | `itemCount`                        |      -n +1 | Makes a tuple from the top n values.                                                                           |
|  `51` | `OP_GET_TUPLE_ITEM`    | `position`                         |          0 | The tuple on top of the stack becomes its item at the position.                                                |
|  `52` | `OP_ASSERT_LENGTH`     | `length`                           |         -1 | Pops a list or an array. It is a runtime error if it doesn't have exactly that many items.                     |
|  `53` | `OP_GET_FIXED_INDEX`   | `index`                            |          0 | Like `OP_GET_INDEX`, with the index in the instruction. Replaces a list or array with its item.                |
|  `54` | `OP_ASSERT_MIN_LENGTH` | `length`                           |         -1 | Like `OP_ASSERT_LENGTH`, but a list or an array with more items is fine.                                        |
|  `55` | `OP_NO_MATCH`          |                                    |          0 | A runtime error, placed after the last arm of a `match`. The checker makes sure an arm fits every value.       |
|  `56` | `OP_TEST_LENGTH`       | `length`                           |          0 | The list or array on top of the stack becomes `true` when it has exactly that many items, otherwise `false`.   |
|  `57` | `OP_TEST_MIN_LENGTH`   | `length`                           |          0 | Like `OP_TEST_LENGTH`, but a list or an array with more items is fine.                                         |
|  `58` | `OP_NEW_VARIANT`       | `index` (2 bytes), `name`, `valueCount` | -(n+1) +1  | Pops an enum and the n values of its variant at `index`, and pushes a new variant that holds them. `name` is as in `OP_GET_VARIANT`. |
|  `59` | `OP_TEST_VARIANT`      | `index` (2 bytes), `name`          |          0 | The variant on top of the stack becomes `true` when it is the variant at `index`, otherwise `false`. `name` is as in `OP_GET_VARIANT`. |
|  `60` | `OP_GET_VARIANT_VALUE` | `position`                         |          0 | The variant on top of the stack becomes the value it holds at `position`, counting from 0 in declared order.   |
|  `61` | `OP_ENUM`              | `name`                             |         +1 | Pushes a new enum with no variants. The constant at `name` is its name. `OP_VARIANT` adds them.                |
|  `62` | `OP_GET_METHOD`        | `index`                            |      -1 +1 | Like `OP_GET_PROPERTY`, for a method of a struct that also has a private field with the name.                  |
|  `63` | `OP_INVOKE_METHOD`     | `index`, `argCount`                |  -(n+1) +1 | Like `OP_INVOKE`, for a method of a struct that also has a private field with the name.                        |

**Stack** shows what an instruction pops and then pushes: `-2 +1` pops two values and pushes one, and `0` leaves the stack as it was. `n` is the instruction's count operand. The compiler tracks the stack height from the same information in `opInfos` in `src/opcode.c`, so the two must match.

### OP_CLOSURE

Wraps the ObjFunction at constant index in a new closure, capturing N upvalues.

```
OP_CLOSURE  index  [isLocal upvalueIndex] × N
```

N is not encoded in the bytecode. It is read from the ObjFunction itself (function->upvalueCount) after loading the constant. Any code that walks the instruction stream — the VM, the disassembler, a GC that scans code — must resolve the constant before it can know where this instruction ends. Total length is 2 + 2N bytes.

Each pair describes one captured variable:

#### `isLocal` Meaning

- `1` Capture a local of the immediately enclosing function; upvalueIndex is its stack slot in that frame.
- `0` Capture an upvalue of the enclosing function; upvalueIndex indexes that function's upvalue array.

Pairs are emitted in the order the compiler resolved them, so pair i becomes upvalue i of the new closure — that's the index OP_GET_UPVALUE and OP_SET_UPVALUE later use.

Stack: +1 (the closure). The function itself comes from the constant table, not the stack.

### Operand Encodings

| Operand type       | Size                   | Description                                                                                                                                                                                                                                                                                                                                                   |
| ------------------ | ---------------------- | ------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------------- |
| **index**          | `uint8_t`              | Index into the chunk’s constant table.                                                                                                                                                                                                                                                                                                                        |
| **slot**           | `uint8_t`              | Slot number in the current call frame (local or upvalue).                                                                                                                                                                                                                                                                                                     |
| **argCount**       | `uint8_t`              | Number of arguments pushed on the stack for a call. Used by `OP_CALL` (sole operand) and `OP_INVOKE` (second operand, after the method-name constant index). The arguments sit on top of the stack, above the callee/receiver.                                                                                                                                |
| **itemCount**      | `uint8_t`              | For `OP_LIST` and `OP_ARRAY` only: determines how many values on the stack go into the list or array                                                                                                                                                                                                                                                          |
| **localCount**     | `uint8_t`              | For `OP_CLOSE_BLOCK_EXPR` only: how many locals the block declared, which are removed from under its value                                                                                                                                                                                                                                                    |
| **isLocal**        | `uint8_t`              | (0 or 1) For `OP_CLOSURE` only: tells whether the captured variable lives in the immediate surrounding function (`1`) or is itself an upvalue (`0`).                                                                                                                                                                                                          |
| **upvalueIndex**   | `uint8_t`              | Index of the local or upvalue being captured (used together with the byte above).                                                                                                                                                                                                                                                                             |
| **jumpOffset**     | `uint16_t`             | Unsigned relative jump distance, big-endian (high byte first). Measured from the start of the instruction following the operand — i.e. from `offset + 3`. `OP_JUMP` and `OP_JUMP_IF_FALSE` add it (forward); `OP_LOOP` subtracts it (backward). Because the value is unsigned, direction is determined by the opcode, not the operand. |
| **isPublic**       | `uint8_t`              | A flag operand. 0 = false, 1 = true                                                                                                                                                                                                                                                                                                                           |
| **isMutable**      | `uint8_t`              | For `OP_FIELD` only: whether the field can be reassigned. 0 = false, 1 = true                                                                                                                                                                                                                                                                                 |
| **initFieldCount** | `uint8_t`              | The number of fields passed to `OP_STRUCT_INIT`                                                                                                                                                                                                                                                                                                               |
| **targetType**     | `uint8_t`              | For `OP_CAST` only: the number kind to cast to:<br><br>`0` = `i64`<br>`1` = `i32`<br>`2` = `i16`<br>`3` = `i8`<br>`4` = `u64`<br>`5` = `u32`<br>`6` = `u16`<br>`7` = `u8`<br>`8` = `f64`<br>`9` = `f32`                                                                                                                                                       |

---

## Usage Examples

### Variable Declaration

Code

```
var foo = "bar";

fun main(): unit {}
```

Bytecode

The first listing is the file loading. The second is the body of `main`.

```
0000    3 OP_CLOSURE          1 <fn main>
0002    | OP_DEFINE_GLOBAL    0 'main'
0004    1 OP_CONSTANT         3 'bar'
0006    | OP_DEFINE_GLOBAL    2 'foo'
0008    4 OP_UNIT
0009    | OP_RETURN

0000    3 OP_UNIT
0001    | OP_RETURN
```

## Addition

Code

```
fun main(): unit {
    @println(1 + 2);
}
```

Bytecode

The first listing is the file loading. The second is the body of `main`.

```
0000    3 OP_CLOSURE          1 <fn main>
0002    | OP_DEFINE_GLOBAL    0 'main'
0004    4 OP_UNIT
0005    | OP_RETURN

0000    2 OP_GET_GLOBAL       0 '@println'
0002    | OP_CONSTANT         1 '1'
0004    | OP_CONSTANT         2 '2'
0006    | OP_ADD
0007    | OP_CALL             1
0009    | OP_POP
0010    3 OP_UNIT
0011    | OP_RETURN
```
