#ifndef ARDUINT_COMPILER_H
#define ARDUINT_COMPILER_H

#include "object.h"
#include "vm.h"

ObjFunction *compile(VM *vm, const char *source);

#endif