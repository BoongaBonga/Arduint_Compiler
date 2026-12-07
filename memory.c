#ifndef ARDUINT_MEMORY_C
#define ARDUINT_MEMORY_C

#include <stdio.h>

#include "chunk.h"
#include "memory.h"
#include "object.h"

void *reallocate(void *pointer, size_t oldSize, size_t newSize) {
  if (newSize == 0) {
    free(pointer);
    return NULL;
  }

  void *result = realloc(pointer, newSize);
  if (result == NULL) exit(1);
  return result;
}

void freeObject(Object *object) {
  switch (object->type) {
  case OBJ_STRING: {
    ObjString *string = (ObjString *)object;
    FREE_ARRAY(char, string->chars, string->length + 1);
    FREE(ObjString, object);
    break;
  }
  case OBJ_FUNCTION: {
    ObjFunction *fun = (ObjFunction *)object;
    freeChunk(fun->chunk);
    FREE(Chunk, fun->chunk);
    FREE(ObjFunction, object);
    break;
  }
  case OBJ_NATIVE: {
    FREE(ObjNative, object);
    break;
  }
  }
}

void freeObjects(Object *object) {
  Object *last = object;
  Object *current = NULL;
  for (;;) {
    if (last == NULL) return;
    current = last->next;
    freeObject(last);
    last = current;
  }
}

#endif