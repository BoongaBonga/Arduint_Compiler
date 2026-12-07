#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "cmdLineFlags.h"
#include "collection.h"
#include "debug.h"
#include "errorHandling.h"
#include "object.h"
#include "parser.h"
#include "scanner.h"
#include "vm.h"

char *source = NULL;

static char *readFile(const char *path) {
  FILE *filePtr = fopen(path, "rb");

  if (filePtr == NULL) {
    defaultError("Could not open file \"%s\".", path);
    exit(74);
  }

  // Move ptr to end of file
  fseek(filePtr, 0L, SEEK_END);
  // Get it's current offset
  long int len = ftell(filePtr);
  // Rewind to start of file pos
  rewind(filePtr);

  // Allocate an array to store this file temporarily
  char *sourceBuf = (char *)malloc(len + 1);

  if (sourceBuf == NULL) {
    defaultError("Not enough memory to read file.");
    exit(74);
  }

  size_t bytesRead = fread(sourceBuf, sizeof(char), len, filePtr);
  if (bytesRead < len || ferror(filePtr)) {
    defaultError("Failed to read file.");
    exit(74);
  }

  sourceBuf[bytesRead] = '\0';
  fclose(filePtr);

  return sourceBuf;
}

static void setCmdFlags(int argc, char *argv[]) {
  for (int i = 1; i < argc; i++) {
    if (argv[i][0] != '-') {
      // Set path
      cmdFlags.path = argv[i];
      continue;
    }

    // Determine flag
    switch (argv[i][1]) {
    case 'd': {
      switch (argv[i][2]) {
      case 's': cmdFlags.debugScanner = true; continue;
      case 'p': cmdFlags.debugParser = true; continue;
      case 'v': cmdFlags.debugVM = true; continue;
      default:  break;
      }
      continue;
    }
    case 'm': {
      if (cmdFlags.mode != MODE_UNSET) {
        defaultError("Cannot set two modes at once.");
        exit(2);
      }
      switch (argv[i][2]) {
      case 'l': cmdFlags.mode = MODE_LEX; continue;
      case 'r': cmdFlags.mode = MODE_RUN; continue;
      default:  break;
      }
      continue;
    }
    case 'p': {
      // Get comPort
      if (i == argc - 1) {
        fprintf(
            stderr,
            "(0-0:0-0) %s[Error]: Expect COM port name after '-p' flag.%s\n",
            COL_RED, AC_NORMAL);
        exit(2);
      }
      snprintf(cmdFlags.comPort, sizeof(cmdFlags.comPort), "\\\\.\\%s",
               argv[++i]);
      continue;
    }
    default: {
      // Unknown flag
      defaultError("Unknown flag '%s'", argv[i]);
      exit(2);
    }
    }
  }

  if (cmdFlags.mode == MODE_UNSET) {
    defaultError(
        "Please enter a program mode. Either '-mr' (run) or '-ml' (lex).");
    exit(2);
  }
}

static void exitHandler() {
  printf("Exiting...%s\n", AC_NORMAL);
  if (cmdFlags.path != NULL) free(source);
}

static void runFromFile() {
  source = readFile(cmdFlags.path);

  VM vm;
  initVM(&vm);

  InterpretResult result = interpret(&vm, source);

  freeVM(&vm);
}

static void runREPL() {
  VM vm;
  initVM(&vm);

  char line[1024];
  for (;;) {
    printf("> ");
    fflush(stdout);

    if (!fgets(line, sizeof(line), stdin)) {
      printf("\n");
      break;
    }

    InterpretResult result = interpret(&vm, line);
    fflush(stdout);
  }

  freeVM(&vm);
}

int main(int argc, char *argv[]) {
  // Expect at least one argument, source.ardi and at most source, -ds and -dp
  if (argc < 2) {
    defaultError("Too little arguments. Please include [source].ardi and the "
                 "compiler mode.");
    return -1;
  }

  // Set flags
  initCmdFlags();
  setCmdFlags(argc, argv);

  if (atexit(exitHandler) != 0) {
    defaultError("Failed to register cleanup\n");
    return -1;
  }

  // Try running program
  if (cmdFlags.path == NULL) runREPL();
  else
    runFromFile();

  return 0;
}