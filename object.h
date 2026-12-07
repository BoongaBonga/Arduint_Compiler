#ifndef ARDUINT_OBJECT_H
#define ARDUINT_OBJECT_H

#include <stdint.h>

#include "value.h"

typedef struct Table Table;
typedef struct Chunk Chunk;
typedef struct VM VM;

typedef struct Object Object;
typedef struct ObjString ObjString;

#define OBJ_TYPE(value) ((value).as.object->type)

#define IS_STRING(value) isObjType(value, OBJ_STRING)
#define IS_FUNCTION(value) isObjType(value, OBJ_FUNCTION)
#define IS_NATIVE(value) isObjType(value, OBJ_NATIVE)

#define AS_OBJ(value) ((value).as.object)

#define AS_OBJ_STRING(value) ((ObjString *)AS_OBJ(value))
#define AS_OBJ_FUNCTION(value) ((ObjFunction *)AS_OBJ(value))
#define AS_NATIVE(value) (((ObjNative *)AS_OBJ(value))->function)
#define AS_OBJ_NATIVE(value) ((ObjNative *)AS_OBJ(value))

typedef enum ObjType {
  OBJ_STRING,
  OBJ_FUNCTION,
  OBJ_NATIVE,
} ObjType;

struct Object {
  ObjType type;
  struct Object *next;
};

static inline bool isObjType(Value value, ObjType objType) {
  return value.type == VAL_OBJECT && value.as.object->type == objType;
}

typedef struct {
  Object object;
  int arity;
  Chunk *chunk;
  ObjString *name;
} ObjFunction;

typedef struct {
  Value retVal;
  bool hadError;
} NativeRet;

typedef NativeRet (*NativeFn)(VM *vm, int argCount, Value *args);

typedef struct {
  Object object;
  NativeFn function;
  int arity;
} ObjNative;

struct ObjString {
  Object object;
  int length;
  char *chars;
  uint32_t hash;
};

ObjFunction *newFunction(Object **objs);
ObjNative *newNative(VM *vm, NativeFn function, int arity);

/// @brief copies a string as a value, will be garbage-collected
ObjString *copyStringVal(Object **objs, const char *chars, int length,
                         Table *stringPool);

ObjString *takeString(Object **objs, char *chars, int length,
                      Table *stringPool);

#endif