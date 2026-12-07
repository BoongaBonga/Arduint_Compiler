#ifndef ARDUINT_VALUE_H
#define ARDUINT_VALUE_H

#include <stdbool.h>

typedef struct Object Object;
typedef struct ObjString ObjString;
typedef struct Value Value;

#define NUMBER_VAL(num) ((Value){VAL_NUMBER, {.number = (num)}})
#define BOOL_VAL(bool) ((Value){VAL_BOOL, {.boolean = (bool)}})
#define NULL_VAL ((Value){VAL_NULL, {0}})
#define OBJECT_VAL(obj) ((Value){VAL_OBJECT, {.object = (Object *)(obj)}})

typedef enum { VAL_NULL, VAL_BOOL, VAL_NUMBER, VAL_OBJECT } ValueType;

struct Value {
  ValueType type;
  union {
    bool boolean;
    double number;
    Object *object;
  } as;
};

#endif