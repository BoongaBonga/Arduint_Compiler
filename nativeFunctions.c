#ifndef ARDUINT_NATIVE_FUNCTIONS_C
#define ARDUINT_NATIVE_FUNCTIONS_C

#include <math.h>
#include <stdio.h>
#include <stdlib.h>
#include <time.h>

#include "errorHandling.h"
#include "value.h"
#include "vm.h"

#define RET_NATIVE_ERROR                                                       \
  (NativeRet) { NULL_VAL, true }
#define RET_NATIVE_OK(value)                                                   \
  (NativeRet) { value, false }

static NativeRet clockNative(VM *vm, int argCount, Value *args) {
  return RET_NATIVE_OK(NUMBER_VAL((double)clock() / CLOCKS_PER_SEC));
}

static NativeRet promptNative(VM *vm, int argCount, Value *args) {
  Value arg = convertValue(vm, args[0], CONV_STRING);
  if (arg.type != VAL_OBJECT || arg.as.object->type != OBJ_STRING) {
    runtimeError(vm, "Cannot prompt the user with this prompt.");
    return RET_NATIVE_ERROR;
  }

  ObjString *question = AS_OBJ_STRING(arg);
  printf("%s", question->chars);
  fflush(stdout);
  char response[1024];
  if (fgets(response, sizeof(response), stdin) == NULL) {
    runtimeError(vm, "Failed to read input or input was EOF.");
    return RET_NATIVE_ERROR;
  }
  size_t len = strlen(response);
  if (len > 0 && response[len - 1] == '\n') {
    response[len - 1] = '\0';
    len--;
  }

  Value returnValue =
      OBJECT_VAL(copyStringVal(&vm->objects, response, len, &vm->strings));
  return RET_NATIVE_OK(returnValue);
}

static NativeRet floorNative(VM *vm, int argCount, Value *args) {
  Value arg = convertValue(vm, args[0], CONV_NUMBER);
  if (arg.type != VAL_NUMBER) {
    runtimeError(vm, "Can only floor numbers.");
    return RET_NATIVE_ERROR;
  }
  return RET_NATIVE_OK(NUMBER_VAL((double)(int)arg.as.number));
}
static NativeRet roundNative(VM *vm, int argCount, Value *args) {
  Value arg = convertValue(vm, args[0], CONV_NUMBER);
  if (arg.type != VAL_NUMBER) {
    runtimeError(vm, "Can only round numbers.");
    return RET_NATIVE_ERROR;
  }
  return RET_NATIVE_OK(NUMBER_VAL(round(arg.as.number)));
}
static NativeRet clampNative(VM *vm, int argCount, Value *args) {
  Value value = convertValue(vm, args[0], CONV_NUMBER);
  Value lower = convertValue(vm, args[1], CONV_NUMBER);
  Value upper = convertValue(vm, args[2], CONV_NUMBER);
  if (value.type != VAL_NUMBER || lower.type != VAL_NUMBER ||
      upper.type != VAL_NUMBER) {
    runtimeError(vm, "Can only clamp numbers.");
    return RET_NATIVE_ERROR;
  }

  double valueN = value.as.number;
  if (valueN < lower.as.number) return RET_NATIVE_OK(lower);
  if (valueN > upper.as.number) return RET_NATIVE_OK(upper);
  return RET_NATIVE_OK(value);
}
static NativeRet mapNative(VM *vm, int argCount, Value *args) {
  Value value = convertValue(vm, args[0], CONV_NUMBER);
  Value lower0 = convertValue(vm, args[1], CONV_NUMBER);
  Value upper0 = convertValue(vm, args[2], CONV_NUMBER);
  Value lower1 = convertValue(vm, args[3], CONV_NUMBER);
  Value upper1 = convertValue(vm, args[4], CONV_NUMBER);
  if (value.type != VAL_NUMBER || lower0.type != VAL_NUMBER ||
      upper0.type != VAL_NUMBER || lower1.type != VAL_NUMBER ||
      upper1.type != VAL_NUMBER) {
    runtimeError(vm, "Can only map numbers.");
    return RET_NATIVE_ERROR;
  }
  if (upper0.as.number == lower0.as.number) {
    runtimeError(
        vm,
        "Please enter a valid range. At least one digit must be different.");
    return RET_NATIVE_ERROR;
  }

  double fraction = value.as.number / (upper0.as.number - lower0.as.number);
  double mapped =
      lower1.as.number + fraction * (upper1.as.number - lower1.as.number);
  return RET_NATIVE_OK(NUMBER_VAL(mapped));
}
static NativeRet maxNative(VM *vm, int argCount, Value *args) {
  Value a = convertValue(vm, args[0], CONV_NUMBER);
  Value b = convertValue(vm, args[1], CONV_NUMBER);
  if (a.type != VAL_NUMBER || b.type != VAL_NUMBER) {
    runtimeError(vm, "Can only get the maximum of two numbers.");
    return RET_NATIVE_ERROR;
  }
  if (a.as.number > b.as.number) return RET_NATIVE_OK(a);
  return RET_NATIVE_OK(b);
}
static NativeRet minNative(VM *vm, int argCount, Value *args) {
  Value a = convertValue(vm, args[0], CONV_NUMBER);
  Value b = convertValue(vm, args[1], CONV_NUMBER);
  if (a.type != VAL_NUMBER || b.type != VAL_NUMBER) {
    runtimeError(vm, "Can only get the minimum of two numbers.");
    return RET_NATIVE_ERROR;
  }
  if (a.as.number > b.as.number) return RET_NATIVE_OK(b);
  return RET_NATIVE_OK(a);
}

static unsigned int makeSeed(void) {
  uint64_t seed = (uint64_t)time(NULL);
  seed = (seed << 32) ^ (uint64_t)clock();
  seed ^= (uint64_t)(uintptr_t)&seed;

  seed = (seed ^ (seed >> 30)) * 0xbf58476d1ce4e5b9ULL;
  seed = (seed ^ (seed >> 27)) * 0x94d049bb133111ebULL;
  seed ^= (seed >> 31);
  return (unsigned int)seed;
}
static NativeRet randomNative(VM *vm, int argCount, Value *args) {
  Value lower = convertValue(vm, args[0], CONV_NUMBER);
  Value upper = convertValue(vm, args[1], CONV_NUMBER);
  if (lower.type != VAL_NUMBER || upper.type != VAL_NUMBER) {
    runtimeError(vm, "Please enter a lower- and an upper bound number for the "
                     "random number.");
    return RET_NATIVE_ERROR;
  }

  double fraction = (double)rand() / ((double)RAND_MAX + 1.0);
  double randomDouble =
      lower.as.number + (upper.as.number - lower.as.number) * fraction;
  return RET_NATIVE_OK(NUMBER_VAL(randomDouble));
}

static NativeRet numberNative(VM *vm, int argCount, Value *args) {
  Value value = convertValue(vm, args[0], CONV_NUMBER);
  if (value.type != VAL_NUMBER) {
    runtimeError(vm, "Cannot convert this value to a number.");
    return RET_NATIVE_ERROR;
  }
  return RET_NATIVE_OK(value);
}
static NativeRet stringNative(VM *vm, int argCount, Value *args) {
  Value value = convertValue(vm, args[0], CONV_STRING);
  if (value.type != VAL_OBJECT || value.as.object->type != OBJ_STRING) {
    runtimeError(vm, "Cannot convert this value to a string.");
    return RET_NATIVE_ERROR;
  }
  return RET_NATIVE_OK(value);
}
static NativeRet booleanNative(VM *vm, int argCount, Value *args) {
  Value value = convertValue(vm, args[0], CONV_BOOL);
  if (value.type != VAL_BOOL) {
    runtimeError(vm, "Cannot convert this value to a boolean.");
    return RET_NATIVE_ERROR;
  }
  return RET_NATIVE_OK(value);
}

static NativeRet errorNative(VM *vm, int argCount, Value *args) {
  Value errorMsg = convertValue(vm, args[0], CONV_STRING);
  if (errorMsg.type != VAL_OBJECT || errorMsg.as.object->type != OBJ_STRING) {
    runtimeError(vm, "Error message must be a string.");
    return RET_NATIVE_ERROR;
  }
  ObjString *msg = AS_OBJ_STRING(errorMsg);
  runtimeError(vm, msg->chars);
  return RET_NATIVE_ERROR;
}

void defineAllNatives(VM *vm) {
  srand(makeSeed());
  defineNative(vm, "clock", clockNative, 0);
  defineNative(vm, "prompt", promptNative, 1);
  defineNative(vm, "floor", floorNative, 1);
  defineNative(vm, "round", roundNative, 1);
  defineNative(vm, "clamp", clampNative, 3);
  defineNative(vm, "map", mapNative, 5);
  defineNative(vm, "max", maxNative, 2);
  defineNative(vm, "min", minNative, 2);
  defineNative(vm, "random", randomNative, 2);
  defineNative(vm, "number", numberNative, 1);
  defineNative(vm, "string", stringNative, 1);
  defineNative(vm, "boolean", booleanNative, 1);
  defineNative(vm, "error", errorNative, 1);
}

#endif