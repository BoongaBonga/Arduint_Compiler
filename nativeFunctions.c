#ifndef ARDUINT_NATIVE_FUNCTIONS_C
#define ARDUINT_NATIVE_FUNCTIONS_C

#include <stdio.h>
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
  if (argCount < 1) {
    runtimeError(vm, "prompt() expects at least 1 argument.");
    return RET_NATIVE_ERROR;
  }
  Value arg = convertValue(vm, args[0], CONV_STRING);
  if (arg.type == VAL_NULL) {
    runtimeError(vm, "Cannot prompt the user with this prompt.");
    return RET_NATIVE_ERROR;
  }

  ObjString *question = AS_OBJ_STRING(arg);
  printf("%s", question->chars);
  fflush(stdout);
  char response[1024];
  if (scanf(" %1023[^\n]", response) != 1) {
    // Clear the newline left in the input buffer
    int c;
    while ((c = getchar()) != '\n' && c != EOF);
    runtimeError(vm, "Failed to read input or input was EOF.");
    return RET_NATIVE_ERROR;
  }
  // Remove trailing newline if present
  size_t len = strlen(response);
  if (len > 0 && response[len - 1] == '\n') {
    response[len - 1] = '\0';
    len--;
  }
  // Handle empty input
  if (len == 0) {
    return RET_NATIVE_OK(NULL_VAL);
  }

  Value returnValue =
      OBJECT_VAL(copyStringVal(&vm->objects, response, len, &vm->strings));
  return RET_NATIVE_OK(returnValue);
}

void defineAllNatives(VM *vm) {
  defineNative(vm, "clock", clockNative, 0);
  defineNative(vm, "prompt", promptNative, 1);
}

#endif