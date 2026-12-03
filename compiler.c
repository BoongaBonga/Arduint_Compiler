#ifndef ARDUINT_COMPILER_C
#define ARDUINT_COMPILER_C

#include "object.h"
#include "parser.h"
#include "scanner.h"
#include "vm.h"

ObjFunction *compile(VM *vm, const char *source) {
  // First scan the tokens
  Scanner scanner;
  initScanner(&scanner, source);
  scanTokens(&scanner);

  // Then parse the tokens
  Parser parser;
  initParser(vm, &parser, &scanner.tokens);
  ObjFunction *program = parse(&parser);

  // Update the vm's fields
  if (parser.needsArduino) vm->needsArduino = true;

  freeScanner(&scanner);
  freeParser(&parser);

  return program;
}

#endif