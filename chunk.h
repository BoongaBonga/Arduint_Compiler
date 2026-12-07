#ifndef ARDUINT_CHUNK_H
#define ARDUINT_CHUNK_H

#include <stdint.h>

#include "collection.h"
#include "value.h"

typedef enum {
  OP_ERROR = UINT8_MAX, // Skip

  OP_RETURN = 0, // Return from current function
  OP_CALL,       // Call a function
  OP_NO_OP,      // Do nothing

  OP_CONSTANT_8,    // Push a constant on the stack (u8)
  OP_CONSTANT_16,   // Push a constant on the stack (u16)
  OP_PUSH_1,        // Pushes 1 on the stack
  OP_NULL,          // Pushes null on the stack
  OP_CLONE,         // Duplicates the value on top of the stack
  OP_DEFINE_GLOBAL, // Define a global (constant index u8)
  OP_GET_GLOBAL,    // Push global val on stack (u8)
  OP_SET_GLOBAL,    // Set a global (u8)
  OP_GET_LOCAL,     // Push a local value (offset u8) on the stack
  OP_SET_LOCAL,     // Set a value to a local with index u8 (nopop)
  OP_PRINT,         // Print stacktop wo popping to console

  OP_JUMP_IF_FALSE, // Jump if stackTop = false without popping (u16, fw)
  OP_JUMP,          // Jump forward u16 offset
  OP_LOOP,          // Jump backward u16 offset

  OP_ASSIGN, // Unused i think

  OP_POP,          // Pop value off of stack
  OP_CONVERT_TYPE, // Convert stacktop to given type (u8: ConversionType)

  OP_ADD,      // Add top two stack slots and push to stack
  OP_SUBTRACT, // Same but sub
  OP_MULTIPLY, // "
  OP_DIVIDE,   // "
  OP_MODULO,   // "
  OP_NEGATE,   // Negate top of stack
  OP_POWER,    // do lowest stackslot to the power of stacktop and push
  OP_AND,      // Bitwise and
  OP_NOT,      // Not stacktop
  OP_OR,       // Bitwise or
  OP_XOR,      // xor

  OP_EQUALS, // pushes true if top two slots are equal (pops both)
  OP_CASE,   // pushes true if top two slots are equal (pops only one)
  OP_NOT_EQUALS,
  OP_GREATER,
  OP_GREATER_OR_EQUAL,
  OP_LESS,
  OP_LESS_OR_EQUAL,
  OP_AND_AND,
  OP_OR_OR,

  // Arduino functions
  OP_SETPIN,       // Sets pin (a) to value (b) on the stack
  OP_DELAY_MICROS, // Delays execution for (a) µs
  OP_DELAY_MS,     // Delays execution for (a) ms
  OP_DELAY_S,      // Delays execution for (a) s
  OP_DELAY_M,      // Delays execution for (a) m
  OP_DELAY_H,      // Delays execution for (a) h
} OpCode;

/// @brief Bytecode chunk of uint8_t's
struct Chunk {
  Vector constants; // Values
  Vector byteCode;  // uint8_ts
  Vector lines;     // int's for line information
};
typedef struct Chunk Chunk;

void initChunk(Chunk *chunk);
void freeChunk(Chunk *chunk);

static inline void writeOperation(Chunk *chunk, uint8_t opCode) {
  vecPush(&chunk->byteCode, &opCode);
}

static inline uint8_t getOperation(Chunk *chunk, int index) {
  return *(uint8_t *)vecGet(&chunk->byteCode, index);
}

static inline uint16_t writeConstant(Chunk *chunk, Value constant) {
  vecPush(&chunk->constants, &constant);
  return chunk->constants.count - 1;
}

static inline Value *getConstant(Chunk *chunk, int index) {
  return (Value *)vecGet(&chunk->constants, index);
}

static inline void pushLine(Chunk *chunk, int line) {
  vecPush(&chunk->lines, &line);
}

static inline int getLine(Chunk *chunk, int index) {
  return *(int *)vecGet(&chunk->lines, index);
}

#endif