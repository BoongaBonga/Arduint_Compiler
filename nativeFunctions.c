#ifndef ARDUINT_NATIVE_FUNCTIONS_C
#define ARDUINT_NATIVE_FUNCTIONS_C

#include <time.h>

#include "errorHandling.h"
#include "value.h"
#include "vm.h"

static Value clockNative(VM *vm, int argCount, Value *args) {
  return NUMBER_VAL((double)clock() / CLOCKS_PER_SEC);
}

void defineAllNatives(VM *vm) { defineNative(vm, "clock", clockNative, 0); }

#endif