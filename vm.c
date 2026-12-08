#ifndef ARDUINT_VM_C
#define ARDUINT_VM_C

#include <Windows.h>
#include <ctype.h>
#include <math.h>
#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "cmdLineFlags.h"
#include "collection.h"
#include "compiler.h"
#include "debug.h"
#include "errorHandling.h"
#include "nativeFunctions.h"
#include "object.h"
#include "parser.h"
#include "serial.h"
#include "value.h"
#include "vm.h"

// Command values of serial commands
typedef enum {
  SERIAL_COMMAND_PINMODE = (uint8_t)0x01,
  SERIAL_COMMAND_DWRITE = (uint8_t)0x02,
  SERIAL_COMMAND_DREAD = (uint8_t)0x03,
  SERIAL_COMMAND_A0READ = (uint8_t)0x04,
  SERIAL_COMMAND_A1READ = (uint8_t)0x05,
  SERIAL_COMMAND_A2READ = (uint8_t)0x06,
  SERIAL_COMMAND_A3READ = (uint8_t)0x07,
  SERIAL_COMMAND_A4READ = (uint8_t)0x08,
  SERIAL_COMMAND_A5READ = (uint8_t)0x09,
  SERIAL_COMMAND_A3WRITE = (uint8_t)0x0A,
  SERIAL_COMMAND_A5WRITE = (uint8_t)0x0B,
  SERIAL_COMMAND_A6WRITE = (uint8_t)0x0C,
  SERIAL_COMMAND_A9WRITE = (uint8_t)0x0D,
  SERIAL_COMMAND_A10WRITE = (uint8_t)0x0E,
  SERIAL_COMMAND_A11WRITE = (uint8_t)0x0F,
  SERIAL_COMMAND_MILLIS = (uint8_t)0x10,
  SERIAL_COMMAND_MICROS = (uint8_t)0x11,
  SERIAL_COMMAND_A3TOGGLEPWM = (uint8_t)0x12,
  SERIAL_COMMAND_A5TOGGLEPWM = (uint8_t)0x13,
  SERIAL_COMMAND_A6TOGGLEPWM = (uint8_t)0x14,
  SERIAL_COMMAND_A9TOGGLEPWM = (uint8_t)0x15,
  SERIAL_COMMAND_A10TOGGLEPWM = (uint8_t)0x16,
  SERIAL_COMMAND_A11TOGGLEPWM = (uint8_t)0x17,
  SERIAL_COMMAND_GET_TIME = (uint8_t)0x18,
} SerialCommand;

// Bitmasks for serial comm. codes
#define SERMASK_DVALUE 7
#define SERMASK_PORT 4
#define SERMASK_INDEX 0

typedef enum { EQ_NOT_EQUAL, EQ_EQUAL, EQ_ERROR } Equality;
typedef enum { CONVRES_OK = 0, CONVRES_ERROR = -1 } ConversionResult;

#define CONVTYPE_COUNT 4 // null, bool, number, string

const ConversionType EQUALITY_PRIORITIES[CONVTYPE_COUNT] = {
    CONV_BOOL, CONV_NUMBER, CONV_STRING, CONV_NULL};
const ConversionType ADDITION_PRIORITIES[CONVTYPE_COUNT] = {
    CONV_STRING, CONV_NUMBER, CONV_BOOL, CONV_NULL};
const ConversionType BINARY_OP_PRIORITIES[CONVTYPE_COUNT] = {
    CONV_NUMBER, CONV_BOOL, CONV_NULL, CONV_NULL};

const char VALUE_TYPE_NAMES[4][8] = {
    [VAL_NULL] = "null",
    [VAL_BOOL] = "bool",
    [VAL_NUMBER] = "number",
    [VAL_OBJECT] = "object",
};

static ValueType convToValueType(ConversionType type) {
  switch (type) {
  case CONV_NULL:     return VAL_NULL;
  case CONV_BOOL:     return VAL_BOOL;
  case CONV_NUMBER:   return VAL_NUMBER;
  case CONV_FUNCTION:
  case CONV_NATIVE:
  case CONV_STRING:   return VAL_OBJECT;
  default:            return VAL_NULL;
  }
}
static ConversionType valToConvType(ValueType type) {
  switch (type) {
  case VAL_NULL:   return CONV_NULL;
  case VAL_BOOL:   return CONV_BOOL;
  case VAL_NUMBER: return CONV_NUMBER;
  case VAL_OBJECT: return CONV_OBJECT;
  default:         return CONV_ERROR;
  }
}
static ConversionType objToConvType(ObjType type) {
  switch (type) {
  case OBJ_STRING:   return CONV_STRING;
  case OBJ_FUNCTION: return CONV_FUNCTION;
  case OBJ_NATIVE:   return CONV_NATIVE;
  default:           return CONV_ERROR;
  }
}

static PinPosition pinNumToPos(PinNumber pin) {
  if (pin <= 7) {
    PinPosition pos = {2, pin};
    return pos;
  } else if (pin <= 13) {
    PinPosition pos = {0, pin - 8};
    return pos;
  } else if (pin <= 19) {
    PinPosition pos = {1, pin - 14};
    return pos;
  }
}

static uint8_t makeVPI(bool value, uint8_t port, uint8_t index) {
  return ((index & 0b111) << SERMASK_INDEX) | ((port & 0b11) << SERMASK_PORT) |
         (value << SERMASK_DVALUE);
}

static void resetStack(VM *vm) {
  vm->stackTop = vm->stack;
  vm->frameCount = 0;
}

/// @brief Initialise the VM. Frees the parser after it's done.
void initVM(VM *vm) {
  vm->objects = NULL;
  vm->strings = initTable();
  vm->definitions = initGenericTable(sizeof(Vector));
  vm->globals = initTable();
  vm->localCount = 0;
  resetStack(vm);

  vm->needsArduino = false;
  for (PinNumber p = PIN_D0; p < PIN_COUNT; p++) {
    vm->pinModes[p] = PINMODE_INPUT;
  }

  defineAllNatives(vm);

  printf("Program running. Press ctrl+C to safely quit.\n\n");
}

void freeVM(VM *vm) {
  for (int i = 0; i < vm->definitions.capacity; i++) {
    GenericEntry *entry = &vm->definitions.entries[i];
    if (entry->key != NULL) freeVector(entry->value);
  }
  freeGenericTable(&vm->definitions);

  freeObjects(vm->objects);
  freeTable(&vm->strings);
  freeTable(&vm->globals);

  // Close down Arduino
  if (vm->needsArduino) exitCommController();
}

void push(VM *vm, Value value) { *vm->stackTop++ = value; }
Value pop(VM *vm) { return *(--vm->stackTop); }
Value peek(VM *vm, int offset) { return *(vm->stackTop - 1 - offset); }

void defineNative(VM *vm, const char *name, NativeFn function, int arity) {
  push(vm, OBJECT_VAL(copyStringVal(&vm->objects, name, (int)strlen(name),
                                    &vm->strings)));
  push(vm, OBJECT_VAL(newNative(vm, function, arity)));
  tableSet(&vm->globals, AS_OBJ_STRING(vm->stack[0]), vm->stack[1]);
  pop(vm);
  pop(vm);
}

static bool call(VM *vm, ObjFunction *function, int argCount) {
  if (argCount != function->arity) {
    runtimeError(vm, "Expected %d arguments but got %d.", function->arity,
                 argCount);
    return false;
  }

  if (vm->frameCount == FRAMES_MAX) {
    runtimeError(vm, "Stack overflow. Cannot recurse more than %d times.",
                 FRAMES_MAX);
    return false;
  }

  CallFrame *frame = &vm->frames[vm->frameCount++];
  frame->function = function;
  frame->ip = function->chunk->byteCode.arr;
  frame->slots = vm->stackTop - argCount - 1;
  return true;
}

static bool callValue(VM *vm, Value callee, int argCount) {
  if (callee.type == VAL_OBJECT) {
    switch (OBJ_TYPE(callee)) {
    case OBJ_FUNCTION: return call(vm, AS_OBJ_FUNCTION(callee), argCount);
    case OBJ_NATIVE:   {
      ObjNative *native = AS_OBJ_NATIVE(callee);

      if (native->arity != argCount) {
        runtimeError(vm, "Expected %d arguments but got %d.", native->arity,
                     argCount);
        return false;
      }

      NativeFn function = native->function;
      NativeRet result = function(vm, argCount, vm->stackTop - argCount);
      if (result.hadError) return false;
      Value resultValue = result.retVal;

      vm->stackTop -= argCount + 1;
      push(vm, resultValue);
      return true;
    }
    default: break; // Non-callable object type
    }
  }
  runtimeError(vm, "Can only call functions and classes.");
  return false;
}

static int isTruthy(Value value) {
  switch (value.type) {
  case VAL_BOOL:   return value.as.boolean;
  case VAL_NUMBER: return value.as.number != 0.0f;
  case VAL_NULL:   return false;
  case VAL_OBJECT: {
    switch (value.as.object->type) {
    case OBJ_STRING:   return AS_OBJ_STRING(value)->length > 0;
    case OBJ_FUNCTION: return true;
    }
  }
  }
  return false;
}

static bool canConvert(Value value, ConversionType desiredType) {
  if ((desiredType == valToConvType(value.type)) ||
      (valToConvType(value.type) == CONV_OBJECT &&
       objToConvType(value.as.object->type) == desiredType))
    return true;
  if (value.type == VAL_NULL) return desiredType == CONV_STRING;

  switch (value.type) {
  case VAL_BOOL:
    return (desiredType == CONV_NUMBER || desiredType == CONV_STRING);
  case VAL_NUMBER:
    return (desiredType == CONV_BOOL || desiredType == CONV_STRING);
  case VAL_OBJECT: {
    switch (value.as.object->type) {
    case OBJ_NATIVE:
    case OBJ_FUNCTION: return desiredType == CONV_STRING;
    case OBJ_STRING:   {
      if (desiredType == CONV_NUMBER) {
        char *endPtr;
        ObjString *str = AS_OBJ_STRING(value);
        strtod(str->chars, &endPtr);
        return endPtr == str->chars + str->length;
      }
      return desiredType == CONV_BOOL;
    }
    }
  }
  }
  return false;
}

/// @brief returns VAL_NULL if invalid conversion.
Value convertValue(VM *vm, Value value, ConversionType desiredType) {
  // Check if input is already at the desired type
  if (desiredType == valToConvType(value.type)) return value;
  if (desiredType == CONV_NULL) return NULL_VAL;
  if (valToConvType(value.type) == CONV_OBJECT) {
    if (objToConvType(value.as.object->type) == desiredType) return value;
  }

  // If not, try converting it.
  switch (value.type) {
  case VAL_NULL: {
    if (desiredType == CONV_STRING)
      return OBJECT_VAL(copyStringVal(&vm->objects, "null", 4, &vm->strings));
    break;
  }
  case VAL_BOOL: {
    bool boolVal = value.as.boolean;
    if (desiredType == CONV_NUMBER) return NUMBER_VAL((double)boolVal);
    if (desiredType == CONV_STRING)
      return OBJECT_VAL(copyStringVal(&vm->objects, boolVal ? "true" : "false",
                                      boolVal ? 4 : 5, &vm->strings));

    break;
  }
  case VAL_NUMBER: {
    double numVal = value.as.number;
    if (desiredType == CONV_BOOL) return BOOL_VAL(isTruthy(value));
    if (desiredType == CONV_STRING) {
      char buffer[50];
      int written = snprintf(buffer, 49, "%.17g", numVal);
      return OBJECT_VAL(
          copyStringVal(&vm->objects, buffer, written, &vm->strings));
    }
    break;
  }
  case VAL_OBJECT: {
    // Try converting function to string
    if (!IS_STRING(value)) {
      if (desiredType != CONV_STRING) break;
      switch (value.as.object->type) {
      case OBJ_FUNCTION: {
        ObjString *functionName = AS_OBJ_FUNCTION(value)->name;
        return OBJECT_VAL(copyStringVal(&vm->objects, functionName->chars,
                                        functionName->length, &vm->strings));
      }
      case OBJ_NATIVE: {
        return OBJECT_VAL(
            copyStringVal(&vm->objects, "<native fn>", 11, &vm->strings));
      }
      }
    }

    // Convert string
    ObjString *string = AS_OBJ_STRING(value);

    if (desiredType == CONV_BOOL) return BOOL_VAL(isTruthy(value));
    if (desiredType == CONV_NUMBER) {
      if (string->length == 0) return NUMBER_VAL(0.0);
      char *endptr = NULL;
      double num = strtod(string->chars, &endptr);
      if (endptr != string->chars + string->length) {
        runtimeError(vm, "Failed to completely convert string to number.");
        return NULL_VAL;
      }
      return NUMBER_VAL(num);
    }
    break;
  }
  }

  runtimeError(vm, "Cannot convert '%s' to '%s'.", VALUE_TYPE_NAMES[value.type],
               VALUE_TYPE_NAMES[convToValueType(desiredType)]);
  return NULL_VAL;
}

static ConversionResult
convertValues(VM *vm, Value *a, Value *b,
              const ConversionType priorities[CONVTYPE_COUNT]) {
  if ((a->type == b->type) &&
      (a->type != VAL_OBJECT || AS_OBJ(*a)->type == AS_OBJ(*b)->type))
    return CONVRES_OK;

  for (int i = 0; i < CONVTYPE_COUNT; i++) {
    switch (priorities[i]) {
    case CONV_NULL: {
      if (a->type == VAL_NULL || b->type == VAL_NULL) {
        runtimeError(vm, "Cannot operate on 'null' values.");
        return CONVRES_ERROR;
      }
      continue;
    }
    case CONV_BOOL: {
      if (a->type == VAL_BOOL || b->type == VAL_BOOL) {
        Value *toConvert = a->type == VAL_BOOL ? b : a;
        if (!canConvert(*toConvert, CONV_BOOL)) {
          runtimeError(vm, "Cannot convert '%s' to 'bool'.",
                       VALUE_TYPE_NAMES[toConvert->type]);
          return CONVRES_ERROR;
        }
        *toConvert = convertValue(vm, *toConvert, CONV_BOOL);
        return CONVRES_OK;
      }
      continue;
    }
    case CONV_NUMBER: {
      if (a->type == VAL_NUMBER || b->type == VAL_NUMBER) {
        Value *toConvert = a->type == VAL_NUMBER ? b : a;
        if (!canConvert(*toConvert, CONV_NUMBER)) {
          runtimeError(vm, "Cannot convert '%s' to a number.",
                       VALUE_TYPE_NAMES[toConvert->type]);
          return CONVRES_ERROR;
        }
        *toConvert = convertValue(vm, *toConvert, CONV_NUMBER);
        return CONVRES_OK;
      }
      continue;
    }
    case CONV_STRING: {
      if (IS_STRING(*a) || IS_STRING(*b)) {
        Value *toConvert = IS_STRING(*a) ? b : a;
        if (!canConvert(*toConvert, CONV_STRING)) {
          runtimeError(vm, "Cannot convert '%s' to a string.",
                       VALUE_TYPE_NAMES[toConvert->type]);
          return CONVRES_ERROR;
        }
        *toConvert = convertValue(vm, *toConvert, CONV_STRING);
        return CONVRES_OK;
      }
      continue;
    }
    }
  }
  // If we have neither two of the same type, a string and something else or a
  // number and a num/bool, we cannot convert them.
  return CONVRES_ERROR;
}

static Equality isEqual(VM *vm, Value a, Value b) {
  if (CONVRES_ERROR == convertValues(vm, &a, &b, EQUALITY_PRIORITIES)) {
    return EQ_ERROR;
  }
  switch (a.type) {
  case VAL_NULL: return a.type == b.type;
  case VAL_BOOL: return a.as.boolean == b.as.boolean ? EQ_EQUAL : EQ_NOT_EQUAL;
  case VAL_NUMBER: return a.as.number == b.as.number ? EQ_EQUAL : EQ_NOT_EQUAL;
  case VAL_OBJECT: {
    if (!IS_STRING(a) || !IS_STRING(b)) {
      runtimeError(vm, "Can only compare two string objects with eachother.");
      return EQ_ERROR;
    }
    ObjString *bStr = AS_OBJ_STRING(b);
    ObjString *aStr = AS_OBJ_STRING(a);
    return (aStr->hash == bStr->hash && aStr->length == bStr->length &&
            0 == memcmp(aStr->chars, bStr->chars, aStr->length))
               ? EQ_EQUAL
               : EQ_NOT_EQUAL;
  }
  }
}

static int concatenate(VM *vm, Value aVal, Value bVal) {
  ObjString *b = AS_OBJ_STRING(bVal);
  ObjString *a = AS_OBJ_STRING(aVal);

  int length = a->length + b->length;
  char *chars = ALLOCATE(char, length + 1);
  memcpy(chars, a->chars, a->length);
  memcpy(chars + a->length, b->chars, b->length);
  chars[length] = '\0';

  ObjString *result = takeString(&vm->objects, chars, length, &vm->strings);
  push(vm, OBJECT_VAL(result));
}

static void sleepMicros(uint64_t microseconds) {
  LARGE_INTEGER frequency, start, current;
  QueryPerformanceFrequency(&frequency);
  QueryPerformanceCounter(&start);

  uint64_t target_ticks = (microseconds * frequency.QuadPart) / 1e6;

  // Only yield the CPU if the delay is longer than 2 milliseconds (2000 us)
  if (microseconds > 2000) {
    // Request 1ms scheduler precision from Windows
    timeBeginPeriod(1);

    // Sleep for the bulk of the time, leaving a 2ms buffer for spin-waiting
    DWORD sleep_ms = (DWORD)((microseconds - 2000) / 1000);
    Sleep(sleep_ms);

    // Restore default Windows scheduler precision
    timeEndPeriod(1);
  }

  // Spin-wait for the remaining microseconds to hit the exact target
  do {
    QueryPerformanceCounter(&current);
  } while ((uint64_t)(current.QuadPart - start.QuadPart) < target_ticks);
}

static InterpretResult run(VM *vm) {
  CallFrame *frame = &vm->frames[vm->frameCount - 1];

#define READ_BYTE() (*frame->ip++)
#define READ_SHORT() ((uint16_t)READ_BYTE() << 8 | READ_BYTE())
#define READ_CONSTANT_8()                                                      \
  (*(Value *)vecGet(&frame->function->chunk->constants, READ_BYTE()))
#define READ_CONSTANT_16()                                                     \
  (*(Value *)vecGet(&frame->function->chunk->constants, READ_SHORT()))
#define BINARY_OP(op, resultMacro, errorMsg)                                   \
  do {                                                                         \
    Value b = convertValue(vm, pop(vm), CONV_NUMBER);                          \
    Value a = convertValue(vm, pop(vm), CONV_NUMBER);                          \
    if (a.type == VAL_NULL || b.type == VAL_NULL) {                            \
      runtimeError(vm, errorMsg);                                              \
      return INTERPRET_RUNTIME_ERROR;                                          \
    }                                                                          \
    push(vm, resultMacro(a.as.number op b.as.number));                         \
  } while (false)
#define UNARY_OP(op, desiredType, valueMacro, valueField, errorMsg)            \
  do {                                                                         \
    Value a = convertValue(vm, *(vm->stackTop - 1), desiredType);              \
    if (a.type != convToValueType(desiredType)) {                              \
      runtimeError(vm, errorMsg);                                              \
      return INTERPRET_RUNTIME_ERROR;                                          \
    }                                                                          \
    *(vm->stackTop - 1) = valueMacro(op(a.as.valueField));                     \
  } while (false)
#define LOGIC_BINARY_OP(op, resultMacro, errorMsg)                             \
  do {                                                                         \
    Value b = convertValue(vm, pop(vm), CONV_NUMBER);                          \
    Value a = convertValue(vm, pop(vm), CONV_NUMBER);                          \
    if (a.type == VAL_NULL || b.type == VAL_NULL) {                            \
      runtimeError(vm, errorMsg);                                              \
      return INTERPRET_RUNTIME_ERROR;                                          \
    }                                                                          \
    push(vm, resultMacro((double)(((long)a.as.number)op((long)b.as.number)))); \
  } while (false)

#define CHECK_TYPE(value, valueType, errorMsg)                                 \
  do {                                                                         \
    if (value.type != valueType) {                                             \
      runtimeError(vm, errorMsg);                                              \
      return INTERPRET_RUNTIME_ERROR;                                          \
    }                                                                          \
  } while (false)
#define POP_NUMBER() convertValue(vm, pop(vm), CONV_NUMBER)
#define CHECK_NUMBER(value, errorMsg)                                          \
  do {                                                                         \
    if (value.type == VAL_NULL) {                                              \
      runtimeError(vm, errorMsg);                                              \
      return INTERPRET_RUNTIME_ERROR;                                          \
    }                                                                          \
  } while (false)

  if (cmdFlags.debugVM) {
    printf("\n== Execution ==\n");
  }

  for (;;) {
    if (cmdFlags.debugVM) {
      printf("          ");
      for (Value *slot = vm->stack; slot < vm->stackTop; slot++) {
        printf("[ ");
        printValue(slot);
        printf(" ]");
      }
      printf("\n");
      printInstruction(
          frame->function->chunk,
          (int)(frame->ip - (uint8_t *)frame->function->chunk->byteCode.arr));
      fflush(stdout);
    }

    uint8_t instruction;
    switch (instruction = READ_BYTE()) {
    case OP_RETURN: {
      Value retVal = pop(vm);
      vm->frameCount--;
      if (vm->frameCount == 0) {
        pop(vm); // Pop script
        if (!IS_TERMINAL_MODE) printf("\nProgram exited with code ");
        printValue(&retVal);
        printf("\n");
        return INTERPRET_OK;
      }

      vm->stackTop = frame->slots;
      push(vm, retVal);
      frame = &vm->frames[vm->frameCount - 1];
      break;
    }
    case OP_CALL: {
      int argCount = READ_BYTE();
      if (!callValue(vm, peek(vm, argCount), argCount))
        return INTERPRET_RUNTIME_ERROR;
      // If callValue() succeeds, there'll be a new callFrame on top
      frame = &vm->frames[vm->frameCount - 1];
      break;
    }
    case OP_NO_OP:      break;

    case OP_CONSTANT_8: {
      Value constant = READ_CONSTANT_8();
      push(vm, constant);
      break;
    }
    case OP_CONSTANT_16: {
      Value constant = READ_CONSTANT_16();
      push(vm, constant);
      break;
    }
    case OP_GET_GLOBAL: {
      Value identifierName = READ_CONSTANT_8();
      Value val;
      if (!tableGet(&vm->globals, AS_OBJ_STRING(identifierName), &val)) {
        runtimeError(vm, "Cannot access an undeclared variable.");
        return INTERPRET_RUNTIME_ERROR;
      }
      push(vm, val);
      break;
    }
    case OP_DEFINE_GLOBAL: {
      ObjString *name = AS_OBJ_STRING(READ_CONSTANT_8());
      tableSet(&vm->globals, name, peek(vm, 0));
      pop(vm);
      break;
    }
    case OP_SET_GLOBAL: {
      ObjString *name = AS_OBJ_STRING(READ_CONSTANT_8());
      tableSet(&vm->globals, name, peek(vm, 0));
      // If i wanted, i could check whether tha variale already exists, but
      // that's unneccesary since the user can't decide variable declaration and
      // it is always done.
      break;
    }
    case OP_GET_LOCAL: {
      uint8_t slot = READ_BYTE();
      push(vm, frame->slots[slot]);
      break;
    }
    case OP_SET_LOCAL: {
      uint8_t slot = READ_BYTE();
      frame->slots[slot] = peek(vm, 0);
      break;
    }
    case OP_PUSH_1: push(vm, NUMBER_VAL(1)); break;
    case OP_NULL:   push(vm, NULL_VAL); break;
    case OP_CLONE:  push(vm, peek(vm, 0)); break;
    case OP_PRINT:  {
      Value val = pop(vm);
      printValue(&val);
      printf("\n");
      fflush(stdout);
      break;
    }
    case OP_JUMP_IF_FALSE: {
      uint16_t offset = READ_SHORT();
      if (!isTruthy(peek(vm, 0))) frame->ip += offset;
      break;
    }
    case OP_JUMP:         frame->ip += READ_SHORT(); break;
    case OP_LOOP:         frame->ip -= READ_SHORT(); break;

    case OP_POP:          pop(vm); break;
    case OP_CONVERT_TYPE: {
      push(vm, convertValue(vm, pop(vm), READ_BYTE()));
      break;
    }

    case OP_ADD: {
      Value b = pop(vm);
      Value a = pop(vm);
      if (CONVRES_ERROR == convertValues(vm, &a, &b, ADDITION_PRIORITIES))
        return INTERPRET_RUNTIME_ERROR;
      if (IS_STRING(a)) {
        concatenate(vm, a, b);
      } else if (a.type == VAL_NUMBER) {
        push(vm, NUMBER_VAL(a.as.number + b.as.number));
      } else if (a.type == VAL_BOOL) {
        push(vm, NUMBER_VAL((double)(a.as.boolean + b.as.boolean)));
      } else {
        runtimeError(vm, "Operands must be two numbers or two strings.");
        return INTERPRET_RUNTIME_ERROR;
      }
      break;
    }
    case OP_SUBTRACT:
      BINARY_OP(-, NUMBER_VAL, "Can only subtract two numbers.");
      break;
    case OP_MULTIPLY:
      BINARY_OP(*, NUMBER_VAL, "Can only multiply two numbers.");
      break;
    case OP_DIVIDE: {
      Value b = POP_NUMBER();
      CHECK_NUMBER(b, "The divisor of a division must be a number.");
      Value a = POP_NUMBER();
      CHECK_NUMBER(a, "The dividend of a division must be a number.");
      if (b.as.number == 0.0) {
        runtimeError(vm, "Cannot divide by zero.");
        return INTERPRET_RUNTIME_ERROR;
      }
      push(vm, NUMBER_VAL(a.as.number / b.as.number));
      break;
    }
    case OP_MODULO: {
      Value b = POP_NUMBER();
      CHECK_NUMBER(b, "The divisor of a modulo must be a number.");
      Value a = POP_NUMBER();
      CHECK_NUMBER(a, "The dividend of a modulo must be a number.");
      push(vm, NUMBER_VAL(fmod(a.as.number, b.as.number)));
      break;
    }
    case OP_NEGATE:
      UNARY_OP(-, CONV_NUMBER, NUMBER_VAL, number, "Can only negate numbers.");
      break;
    case OP_POWER: {
      Value b = POP_NUMBER();
      CHECK_NUMBER(b, "The exponent of an exponentiation must be a number.");
      Value a = POP_NUMBER();
      CHECK_NUMBER(a, "The base of an exponentiation must be a number.");
      push(vm, NUMBER_VAL(pow(a.as.number, b.as.number)));
      break;
    }
    case OP_AND:
      LOGIC_BINARY_OP(&, NUMBER_VAL, "Can only and numbers or booleans.");
      break;
    case OP_NOT:
      UNARY_OP(!, CONV_BOOL, BOOL_VAL, boolean, "Can only not booleans.");
      break;
    case OP_OR:
      LOGIC_BINARY_OP(|, NUMBER_VAL, "Can only or numbers or booleans.");
      break;
    case OP_XOR:
      LOGIC_BINARY_OP(^, NUMBER_VAL, "Can only xor numbers or booleans.");
      break;

    case OP_EQUALS: {
      Value b = pop(vm);
      Value a = pop(vm);
      Equality equal = isEqual(vm, a, b);
      if (equal == EQ_ERROR) return INTERPRET_RUNTIME_ERROR;
      push(vm, BOOL_VAL(equal));
      break;
    }
    case OP_CASE: {
      Value b = pop(vm);
      Value a = peek(vm, 0);
      Equality equal = isEqual(vm, a, b);
      if (equal == EQ_ERROR) return INTERPRET_RUNTIME_ERROR;
      push(vm, BOOL_VAL(equal));
      break;
    }
    case OP_NOT_EQUALS: {
      Value b = pop(vm);
      Value a = pop(vm);
      Equality equal = isEqual(vm, a, b);
      if (equal == EQ_ERROR) return INTERPRET_RUNTIME_ERROR;
      push(vm, BOOL_VAL(!(bool)equal));
      break;
    }
    case OP_LESS:
      BINARY_OP(<, BOOL_VAL, "Can only compare two numbers.");
      break;
    case OP_LESS_OR_EQUAL:
      BINARY_OP(<=, BOOL_VAL, "Can only compare two numbers.");
      break;
    case OP_GREATER:
      BINARY_OP(>, BOOL_VAL, "Can only compare two numbers.");
      break;
    case OP_GREATER_OR_EQUAL:
      BINARY_OP(>=, BOOL_VAL, "Can only compare two numbers.");
      break;
    case OP_AND_AND: {
      bool b = isTruthy(pop(vm));
      bool a = isTruthy(pop(vm));
      push(vm, BOOL_VAL(a & b));
      break;
    }
    case OP_OR_OR: {
      bool b = isTruthy(pop(vm));
      bool a = isTruthy(pop(vm));
      push(vm, BOOL_VAL(a | b));
    }

    // Arduino operations
    case OP_SETPIN: {
      Value valueVal = convertValue(vm, pop(vm), CONV_BOOL);
      Value pinVal = convertValue(vm, pop(vm), CONV_NUMBER);

      CHECK_TYPE(valueVal, VAL_BOOL,
                 "Can only set pin to HIGH/LOW (true/false).");
      CHECK_NUMBER(pinVal, "A pin must be a number between (0-13) / A(0-5).");

      if ((int)pinVal.as.number >= PIN_COUNT || (int)pinVal.as.number < 0) {
        runtimeError(vm, "Invalid pin number '%d'.", (int)pinVal.as.number);
        return INTERPRET_RUNTIME_ERROR;
      }
      if ((int)pinVal.as.number <= 1) {
        runtimeError(vm, "Cannot write to pins 0/1 since they are used to "
                         "communicate with this device.");
        break;
      }

      PinNumber pinNum = (PinNumber)pinVal.as.number;
      PinPosition pin = pinNumToPos(pinNum);
      bool value = valueVal.as.boolean;

      // Set the pin actually
      // Pinmode
      //  Check if the pin to be set is already output
      if (vm->pinModes[pinNum] == PINMODE_INPUT) {
        vm->pinModes[pinNum] = PINMODE_OUTPUT;

        const uint8_t commands[2] = {
            SERIAL_COMMAND_PINMODE,
            makeVPI(PINMODE_OUTPUT, pin.port, pin.index)};
        pushSerialCommands(2, commands);
      }

      const uint8_t commands[2] = {SERIAL_COMMAND_DWRITE,
                                   makeVPI(value, pin.port, pin.index)};
      pushSerialCommands(2, commands);

      break;
    }
    case OP_DELAY_H:
    case OP_DELAY_M:
    case OP_DELAY_S:
    case OP_DELAY_MS:
    case OP_DELAY_MICROS: {
      // Get sleep value
      Value time = convertValue(vm, pop(vm), CONV_NUMBER);
      if (time.type != VAL_NUMBER) {
        runtimeError(vm, "Can only delay for a numerical duration.");
        return INTERPRET_RUNTIME_ERROR;
      }

      if (time.as.number < 0) {
        runtimeError(vm, "Cannot delay for a negative time period.");
        return INTERPRET_RUNTIME_ERROR;
      }

      // delay using window's sleep() function with ms
      if (instruction != OP_DELAY_MICROS) {
        unsigned int sleepTime;
        switch (instruction) {
        case OP_DELAY_MS: {
          if (time.as.number > (double)UINT32_MAX) goto TOO_LARGE_DELAY;
          sleepTime = (unsigned int)time.as.number;
          break;
        }
        case OP_DELAY_S: {
          if (time.as.number * 1e3 > (double)UINT32_MAX) goto TOO_LARGE_DELAY;
          sleepTime = (unsigned int)time.as.number * 1e3;
          break;
        }
        case OP_DELAY_M: {
          if (time.as.number * 60e3 > (double)UINT32_MAX) goto TOO_LARGE_DELAY;
          sleepTime = (unsigned int)time.as.number * 60e3;
          break;
        }
        case OP_DELAY_H: {
          if (time.as.number * 36e5 > (double)UINT32_MAX) goto TOO_LARGE_DELAY;
          sleepTime = (unsigned int)time.as.number * 36e5;
          break;
        }
        }

        goto END_TOO_LARGE_DELAY; // Too large delay
                                  // errors--------------------
      TOO_LARGE_DELAY:
        runtimeError(vm, "Too long of a delay. Can delay for at most %u hours.",
                     (double)UINT32_MAX / 36e5);
        return INTERPRET_RUNTIME_ERROR;
      END_TOO_LARGE_DELAY: //--------------------------------------------------

        if (vm->needsArduino) {
          uint8_t opArr[5] = {
              SERIAL_COMMAND_MILLIS,    (sleepTime >> 24) & 0xff,
              (sleepTime >> 16) & 0xff, (sleepTime >> 8) & 0xff,
              (sleepTime) & 0xff,
          };
          pushSerialCommands(5, opArr);
        }
        Sleep(sleepTime);
      } else {
        // delay microseconds
        if (vm->needsArduino) {
          uint32_t sleepTime = (uint32_t)time.as.number;
          uint8_t opArr[5] = {
              SERIAL_COMMAND_MICROS,    (sleepTime >> 24) & 0xff,
              (sleepTime >> 16) & 0xff, (sleepTime >> 8) & 0xff,
              (sleepTime) & 0xff,
          };
          pushSerialCommands(5, opArr);
        }
        sleepMicros((uint64_t)time.as.number);
      }
      // continue execution
      break;
    }

    case OP_ERROR: continue;
    default:       runtimeError(vm, "Unknown opcode."); break;
    }
  }

#undef READ_BYTE
#undef READ_SHORT
#undef READ_CONSTANT_8
#undef READ_CONSTANT_16
#undef BINARY_OP
#undef LOGIC_BINARY_OP
#undef UNARY_OP
#undef POP_NUMBER
#undef CHECK_NUMBER
}

InterpretResult interpret(VM *vm, const char *source) {
  ObjFunction *function = compile(vm, source);

  if (function == NULL) return INTERPRET_COMPILE_ERROR;

  if (cmdFlags.mode != MODE_RUN) return INTERPRET_OK;

  // Setup Arduino (if not already done)
  if (vm->needsArduino) {
    startupCommController(cmdFlags.comPort);
  }

  push(vm, OBJECT_VAL(function));
  call(vm, function, 0);

  InterpretResult result = run(vm);

  resetStack(vm);

  return result;
}

#endif