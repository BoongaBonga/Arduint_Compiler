#ifndef ARDUINT_COMPILER_C
#define ARDUINT_COMPILER_C

#include "object.h"
#include "parser.h"
#include "scanner.h"
#include "vm.h"

ObjFunction *compile(VM *vm, const char *source) {
  // First scan the tokens
  Scanner scanner;
  initScanner(vm, &scanner, source);
  scanTokens(&scanner);
  vm->objects = scanner.objects;

  // Then parse the tokens
  Parser parser;
  initParser(vm, &parser, &scanner.tokens);
  ObjFunction *program = parse(&parser);
  vm->objects = parser.objects;

  // Update the vm's fields
  bool needsArduino = parser.needsArduino;
  bool hadError = !parser.isValidProgram || scanner.hadError;

  freeScanner(&scanner);
  freeParser(&parser);

  if (hadError) return NULL;
  vm->needsArduino = needsArduino;
  return program;
}

#endif