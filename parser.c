#ifndef ARDUINT_PARSER_C
#define ARDUINT_PARSER_C

#include <stdint.h>
#include <stdio.h>
#include <string.h>

#include "chunk.h"
#include "cmdLineFlags.h"
#include "collection.h"
#include "compiler.h"
#include "debug.h"
#include "errorHandling.h"
#include "object.h"
#include "parser.h"
#include "scanner.h"
#include "value.h"
#include "vm.h"

typedef enum {
  PREC_NONE,
  PREC_PROGRAM,    // S -> E
  PREC_EXPRESSION, // E -> A
  PREC_ASSIGN,     // A -> O | NAME = E
  PREC_L_OR,       // O -> N | O or N
  PREC_L_AND,      // N -> C | N and C
  PREC_COMPARISON, // C -> R | C == R
  PREC_B_OR,       // R -> X | R '|' X
  PREC_B_XOR,      // X -> D | X xor D
  PREC_B_AND,      // D -> M | D '&' M
  PREC_SUM,        // M -> F | M + F
  PREC_FACTOR,     // F -> U | F * U
  PREC_UNARY,      // U -> P | -U | !U
  PREC_POWER,      // P -> T | G ^ P
  PREC_POSTFIX,    // T -> G | T++
  PREC_GROUPING,   // G -> L | ( E )
  PREC_CALL,       // L -> A | L() | L.L
  PREC_ATOM,       // A -> V | NAME
} Precedence;

typedef enum { ATOM_NAME, ATOM_VALUE } AtomType;

typedef enum { PREFIX, INFIX, POSTFIX } Position;
typedef enum { LHS, RHS } ReturnSide;

typedef struct {
  OpCode prefix;
  OpCode infix;
  OpCode postfix;
} ParseRule;

extern const char *lexemes;

Chunk *currentChunk(Parser *parser) {
  return parser->currentCompiler->function->chunk;
}

static Token *peek(Parser *parser) {
  return vecGet(parser->tokens, parser->currentIndex);
}

static Token *previous(Parser *parser) {
  if (parser->currentIndex == 0) return NULL;
  return vecGet(parser->tokens, parser->currentIndex - 1);
}

static Token *previousNonNewline(Parser *parser) {
  for (int i = parser->currentIndex - 1; i >= 0; i--) {
    Token *token = vecGet(parser->tokens, i);
    if (token->type != TOKEN_NEWLINE) return token;
  }
  return peek(parser);
}

static void emitOp(Parser *parser, OpCode op) {
  writeOperation(currentChunk(parser), (uint8_t)op);
  pushLine(currentChunk(parser), previousNonNewline(parser)->line);
}
static void emitOps(Parser *parser, OpCode op1, OpCode op2) {
  writeOperation(currentChunk(parser), op1);
  writeOperation(currentChunk(parser), op2);
  int line = previousNonNewline(parser)->line;
  pushLine(currentChunk(parser), line);
  pushLine(currentChunk(parser), line);
}

static void emitReturn(Parser *parser) { emitOps(parser, OP_NULL, OP_RETURN); }

static Token *peekBehind(Parser *parser, int offset) {
  if (parser->currentIndex - offset < 0) return NULL;
  return vecGet(parser->tokens, parser->currentIndex - offset);
}

// FIXME: This is broken. it checks the bytecode and returns a token :/
static Token *peekAhead(Parser *parser, int offset) {
  if (parser->currentIndex + offset > currentChunk(parser)->byteCode.count)
    return NULL;
  Token *tok = vecGet(parser->tokens, parser->currentIndex - offset);
  return tok;
}

static Token *next(Parser *parser) {
  if (peek(parser)->type == TOKEN_EOF) return peek(parser);
  return vecGet(parser->tokens, parser->currentIndex++);
}

static void skipWhiteSpace(Parser *parser) {
  while (peek(parser)->type == TOKEN_NEWLINE) next(parser);
}

static void parserErrorState(Parser *parser) {
  parser->isValidProgram = false;
  parser->hadError = true;
}

static void errorAtCurrent(Parser *parser, const char *message) {
  parserErrorState(parser);
  errorFromToken(peek(parser), message);
}

static bool consume(Parser *parser, TokenKind expected, Token *errorStart,
                    const char *message) {
  // Skip newlines
  skipWhiteSpace(parser);

  Token *current = peek(parser);
  if (current->type == expected) {
    next(parser);
    return true;
  }

  customError(errorStart->line, errorStart->offset, current->line,
              current->offset, message);

  parserErrorState(parser);
  next(parser);
  return false;
}

static bool check(Parser *parser, TokenKind type) {
  return peek(parser)->type == type;
}

static bool match(Parser *parser, TokenKind expected) {
  if (!check(parser, expected)) return false;
  next(parser);
  return true;
}

static void skipToNewline(Parser *parser) {
  while (peek(parser)->type != TOKEN_NEWLINE && peek(parser)->type != TOKEN_EOF)
    next(parser);
}

static void initCompiler(Parser *parser, Compiler *compiler,
                         FunctionType type) {
  compiler->enclosing = parser->currentCompiler;

  compiler->function = NULL;
  compiler->type = type;
  compiler->localCount = 0;
  compiler->scopeDepth = 0;
  compiler->function = newFunction(&parser->objects);

  parser->currentCompiler = compiler;
  if (type != TYPE_SCRIPT) {
    parser->currentCompiler->function->name =
        copyStringVal(&parser->objects, previous(parser)->start,
                      previous(parser)->length, parser->stringPool);
  }

  Local *local = &compiler->locals[compiler->localCount++];
  local->depth = 0;
  local->name.start = "";
  local->name.length = 0;
}

static ObjFunction *endCompiler(Parser *parser) {
  emitReturn(parser);

  Compiler *current = parser->currentCompiler;
  ObjFunction *function = current->function;

  if (cmdFlags.debugParser && parser->isValidProgram) {
    printChunk(currentChunk(parser),
               function->name != NULL ? function->name->chars : "<script>");
  }

  parser->currentCompiler = current->enclosing;
  return function;
}

void initParser(VM *vm, Parser *parser, Vector *tokens) {
  parser->currentIndex = 0;
  parser->tokens = tokens;

  parser->isValidProgram = true;
  parser->hadError = false;
  parser->isInLoop = false;
  parser->needsArduino = false;

  parser->stringPool = &vm->strings;
  parser->globals = &vm->globals;
  parser->declaredGlobals = initTable();

  parser->objects = vm->objects;

  parser->currentCompiler = NULL;
  initCompiler(parser, &parser->rootCompiler, TYPE_SCRIPT);

  parser->breaksToPatch = initVector(sizeof(Vector));
  parser->continueIndices = initVector(sizeof(int));
}

void freeParser(Parser *parser) {
  freeTable(&parser->declaredGlobals);

  for (int i = 0; i < parser->breaksToPatch.count; i++) {
    Vector *vec = (Vector *)vecGet(&parser->breaksToPatch, i);
    freeVector(vec);
  }
  freeVector(&parser->breaksToPatch);
  freeVector(&parser->continueIndices);
}

static void emitLoop(Parser *parser, int loopStart, Token *loopToken) {
  emitOp(parser, OP_LOOP);

  int offset = currentChunk(parser)->byteCode.count - loopStart + 2;
  if (offset > UINT16_MAX) {
    errorFromToken(loopToken, "Loop body too large.");
    parserErrorState(parser);
  }

  emitOps(parser, ((offset >> 8) & 0xff), (offset & 0xff));
}

static int emitJump(Parser *parser, OpCode instruction) {
  emitOp(parser, instruction);
  emitOps(parser, 0xff, 0xff);
  return currentChunk(parser)->byteCode.count - 2;
}

static void patchJump(Parser *parser, int offset) {
  // -2 to adjust for the bytecode for the jump offset itself.
  int jump = currentChunk(parser)->byteCode.count - offset - 2;

  if (jump > UINT16_MAX) {
    errorAtCurrent(parser, "Too much code to jump over.");
  }

  *(uint8_t *)vecGet(&currentChunk(parser)->byteCode, offset) =
      (jump >> 8) & 0xff;
  *(uint8_t *)vecGet(&currentChunk(parser)->byteCode, offset + 1) = jump & 0xff;
}

static void errorUnexpectedToken(Parser *parser, Token *token) {
  // The error already got reported by the scanner
  if (token->type == TOKEN_ERROR) return;
  char *src = copySourceStr(token->start, token->length);
  errorFromToken(token, "Unexpected token '%s'", src);
  parserErrorState(parser);
  free(src);
}

static void emit8or16bytes(Parser *parser, uint16_t bytes, OpCode op8,
                           OpCode op16) {
  if (bytes > UINT8_MAX) {
    emitOp(parser, op16);
    emitOps(parser, (uint8_t)(bytes >> 8), (uint8_t)bytes);
  } else {
    emitOps(parser, op8, (uint8_t)bytes);
  }
}

static bool isAssignmentToken(Token *token) {
  return token->type >= TOKEN_EQUALS && token->type <= TOKEN_PERCENT_EQUALS;
}
static bool matchAssignmentToken(Parser *parser) {
  bool isAssignment = isAssignmentToken(peek(parser));
  if (isAssignment) next(parser);
  return isAssignment;
}

static bool isStatementToken(TokenKind type) {
  switch (type) {
  case TOKEN_IF:
  case TOKEN_ELSE:
  case TOKEN_SWITCH:
  case TOKEN_CASE:
  case TOKEN_DEFAULT:
  case TOKEN_DO:
  case TOKEN_WHILE:
  case TOKEN_FOR:
  case TOKEN_LOOP:
  case TOKEN_RETURN:
  case TOKEN_BREAK:
  case TOKEN_CONTINUE:
  case TOKEN_FUNCTION:
  case TOKEN_SETPIN:
  case TOKEN_READPIN:
  case TOKEN_DELAY:
  case TOKEN_PRINT:
  case TOKEN_DEFINE:

  case TOKEN_EOF:         // Perhaps
  case TOKEN_POINT_COMMA:
  case TOKEN_NEWLINE:     return true;
  default:                return false;
  }
}

static bool isAtEnd(Parser *parser) { return peek(parser)->type == TOKEN_EOF; }

static bool expressionBp(Parser *parser, int minBp, bool canDeclareVar);
static bool expression(Parser *parser, bool canDeclareVar);
static void statement(Parser *parser, bool canDeclareVar);
static void declaration(Parser *parser);

const OpCode tokenOps[79][3] = {
    // Operators
    [TOKEN_PLUS] = {OP_ERROR, OP_ADD, OP_ERROR},
    [TOKEN_MINUS] = {OP_NEGATE, OP_SUBTRACT, OP_ERROR},
    [TOKEN_SLASH] = {OP_ERROR, OP_DIVIDE, OP_ERROR},
    [TOKEN_STAR] = {OP_ERROR, OP_MULTIPLY, OP_ERROR},
    [TOKEN_POWER] = {OP_ERROR, OP_POWER, OP_ERROR},
    [TOKEN_AND] = {OP_ERROR, OP_AND, OP_ERROR},
    [TOKEN_NOT] = {OP_NOT, OP_ERROR, OP_ERROR},
    [TOKEN_OR] = {OP_ERROR, OP_OR, OP_ERROR},
    [TOKEN_XOR] = {OP_ERROR, OP_XOR, OP_ERROR},

    // One-character tokens
    [TOKEN_EQUALS] = {OP_ERROR, OP_ASSIGN, OP_ERROR},
    [TOKEN_PERCENT] = {OP_ERROR, OP_MODULO,
                       OP_ERROR}, // TODO: maybe also postfix

    [TOKEN_LESS] = {OP_ERROR, OP_LESS, OP_ERROR},
    [TOKEN_GREATER] = {OP_ERROR, OP_GREATER, OP_ERROR},

    // Two-character tokens
    [TOKEN_EQUALS_EQUALS] = {OP_ERROR, OP_EQUALS, OP_ERROR},
    [TOKEN_GREATER_EQUALS] = {OP_ERROR, OP_GREATER_OR_EQUAL, OP_ERROR},
    [TOKEN_LESS_EQUALS] = {OP_ERROR, OP_LESS_OR_EQUAL, OP_ERROR},
    [TOKEN_NOT_EQUALS] = {OP_ERROR, OP_NOT_EQUALS, OP_ERROR},

    // Special case, here the infix means what operation has to be done in the
    // middle
    [TOKEN_MINUS_EQUALS] = {OP_ERROR, OP_SUBTRACT, OP_ERROR},
    [TOKEN_PLUS_EQUALS] = {OP_ERROR, OP_ADD, OP_ERROR},
    [TOKEN_SLASH_EQUALS] = {OP_ERROR, OP_DIVIDE, OP_ERROR},
    [TOKEN_STAR_EQUALS] = {OP_ERROR, OP_MULTIPLY, OP_ERROR},
    [TOKEN_POWER_EQUALS] = {OP_ERROR, OP_POWER, OP_ERROR},
    [TOKEN_AND_EQUALS] = {OP_ERROR, OP_AND, OP_ERROR},
    [TOKEN_OR_EQUALS] = {OP_ERROR, OP_OR, OP_ERROR},
    [TOKEN_PERCENT_EQUALS] = {OP_ERROR, OP_MODULO, OP_ERROR},

    [TOKEN_PLUS_PLUS] = {OP_ADD, OP_ERROR, OP_ADD},
    [TOKEN_MINUS_MINUS] = {OP_SUBTRACT, OP_ERROR, OP_SUBTRACT},

    [TOKEN_AND_AND] = {OP_ERROR, OP_AND_AND, OP_ERROR},
    [TOKEN_OR_OR] = {OP_ERROR, OP_OR_OR, OP_ERROR},
};

static uint8_t getOp(TokenKind type, Position pos) {
  return tokenOps[type][pos];
}

static void beginScope(Parser *parser) {
  parser->currentCompiler->scopeDepth++;
}
static void endScope(Parser *parser) {
  parser->currentCompiler->scopeDepth--;

  while (
      parser->currentCompiler->localCount > 0 &&
      parser->currentCompiler->locals[parser->currentCompiler->localCount - 1]
              .depth > parser->currentCompiler->scopeDepth) {
    emitOp(parser, OP_POP);
    parser->currentCompiler->localCount--;
  }
}

static void enterLoop(Parser *parser, int continueIndex) {
  Vector breakVec = initVector(sizeof(int));
  vecPush(&parser->breaksToPatch, &breakVec);
  vecPush(&parser->continueIndices, &continueIndex);
}

static void exitLoop(Parser *parser, int breakIndex) {
  Vector breakVec;
  vecPop(&parser->breaksToPatch, &breakVec);
  vecPop(&parser->continueIndices, NULL);

  for (int i = 0; i < breakVec.count; i++) {
    // Pop an offset, and at that offset we replace the jump target
    int index;
    vecPop(&breakVec, &index);

    // Calculate offset (We can safely assume jump < u16MAX since loops can't be
    // that big)
    uint16_t offset = breakIndex - index - 2;

    uint8_t *breakStmt =
        (uint8_t *)vecGet(&currentChunk(parser)->byteCode, index);

    *(breakStmt + 1) = (uint8_t)(offset >> 8);
    *(breakStmt + 2) = (uint8_t)offset;
  }

  freeVector(&breakVec);
}

static bool identifiersEqual(Token *a, Token *b) {
  if (a->length != b->length) return false;
  return memcmp(a->start, b->start, a->length) == 0;
}

static int resolveLocal(Parser *parser, Compiler *compiler, Token *name) {
  for (int i = compiler->localCount - 1; i >= 0; i--) {
    Local *local = &compiler->locals[i];
    if (identifiersEqual(name, &local->name)) {
      if (local->depth == -1) {
        errorFromToken(name,
                       "Can't read local variable in it's own initialiser.");
        parserErrorState(parser);
      }
      return i;
    }
  }

  return -1;
}

static bool globalExists(Parser *parser, Token *name) {
  ObjString *identifierName = copyStringVal(&parser->objects, name->start,
                                            name->length, parser->stringPool);
  return tableGet(parser->globals, identifierName, NULL) ||
         tableGet(&parser->declaredGlobals, identifierName, NULL);
}

static uint16_t identifierConstant(Parser *parser, Token *name) {
  ObjString *identifierName = copyStringVal(&parser->objects, name->start,
                                            name->length, parser->stringPool);

  Chunk *chunk = currentChunk(parser);
  for (int i = 0; i < chunk->constants.count; i++) {
    Value *constant = vecGet(&chunk->constants, i);
    if (IS_STRING(*constant) && AS_OBJ_STRING(*constant) == identifierName)
      return (uint16_t)i;
  }

  return writeConstant(chunk, OBJECT_VAL(identifierName));
}

static void addLocal(Parser *parser, Token name) {
  if (parser->currentCompiler->localCount == UINT8_COUNT) {
    errorFromToken(previous(parser), "Too many local variables in one block.");
    parserErrorState(parser);
    return;
  }

  Local *local =
      &parser->currentCompiler->locals[parser->currentCompiler->localCount++];
  local->name = name;
  local->depth = -1;
}

static void declareVariable(Parser *parser) {
  if (parser->currentCompiler->scopeDepth == 0) return;

  Token *name = previous(parser);

  for (int i = parser->currentCompiler->localCount - 1; i >= 0; i--) {
    Local *local = &parser->currentCompiler->locals[i];
    if (local->depth != -1 &&
        local->depth < parser->currentCompiler->scopeDepth) {
      break;
    }

    if (identifiersEqual(name, &local->name)) {
      errorFromToken(name, "Already a variable with this name in this scope.");
      parserErrorState(parser);
    }
  }

  addLocal(parser, *name);
}

/// @brief Parses a variable (identifier should have been consumed before this)
/// @param parser
/// @return constant index of the variable
static uint16_t parseVariable(Parser *parser) {
  declareVariable(parser);
  if (parser->currentCompiler->scopeDepth > 0)
    return (uint16_t)(parser->currentCompiler->localCount - 1);
  return identifierConstant(parser, previous(parser));
}

static void markLocalInitialised(Parser *parser, uint16_t slot) {
  // Globals can be accessed without being initialised
  if (parser->currentCompiler->scopeDepth == 0) return;
  parser->currentCompiler->locals[slot].depth =
      parser->currentCompiler->scopeDepth;
}

static void markInitialised(Parser *parser) {
  markLocalInitialised(parser,
                       (uint16_t)(parser->currentCompiler->localCount - 1));
}

static void defineVariable(Parser *parser, uint16_t global) {
  if (parser->currentCompiler->scopeDepth > 0) {
    markInitialised(parser);
    return;
  }

  emitOps(parser, OP_DEFINE_GLOBAL, (uint8_t)global);
}

/**
 * Handles variable access and assignment, supporting both local and global
 * variables.
 *
 * Logic:
 *   - If a local variable with the given name exists, use it for get/set
 * operations.
 *   - If not, and the variable is being assigned (e.g., via '='), declare a new
 * local or global variable depending on scope and permissions.
 *   - If not assigned and the variable does not exist, assume it's a global and
 * register it.
 *   - Handles prefix and postfix increment/decrement, as well as compound
 * assignments (e.g., +=, -=).
 *
 * Parameters:
 *   - parser: The parser context.
 *   - name: The token representing the variable name.
 *   - canAssign: Whether assignment is allowed in this context.
 *   - canDeclareVar: Whether new variable declarations are allowed in this
 * context.
 * Returns: whether the result can be popped
 */
static bool namedVariable(Parser *parser, Token *name, bool canAssign,
                          bool canDeclareVar) {
  uint16_t getOperation, setOperation;
  int arg = resolveLocal(parser, parser->currentCompiler, name);
  Token *prefixOperator = peekBehind(parser, 2);
  bool isLocalInitialization = false;
  bool canPopResult = true;

  // 1) Local exists -> that local
  // 2) assignment -> new local / global
  // 3) else -> Assume it's a global
  if (arg != -1) {
    // If a local exists with that name then use that one
    getOperation = OP_GET_LOCAL;
    setOperation = OP_SET_LOCAL;
  } else {
    bool isAssignment = peek(parser)->type == TOKEN_EQUALS;
    bool exists = globalExists(parser, name);
    int scope = parser->currentCompiler->scopeDepth;

    // If a global already exists with that name, use that one
    if (exists) {
      arg = identifierConstant(parser, name);
      getOperation = OP_GET_GLOBAL;
      setOperation = OP_SET_GLOBAL;
    } else if (!isAssignment) {
      // If the variable doesn't exist & if we're not assigning, assume it's a
      // global and register it
      arg = identifierConstant(parser, name);
      getOperation = OP_GET_GLOBAL;
      setOperation = OP_DEFINE_GLOBAL;
    } else if (!canDeclareVar) {
      // If it's an assignment to an unknown variable and we can't do that
      errorFromToken(peek(parser), "Cannot make a new variable here.");
      parserErrorState(parser);
    } else if (scope == 0) {
      // Declare a new global if it's an assignment to an unknown variable in
      // global scope
      arg = identifierConstant(parser, name);
      getOperation = OP_GET_GLOBAL;
      setOperation = OP_DEFINE_GLOBAL;
    } else {
      // And if we're in local scope, try declaring a local variable
      arg = parseVariable(parser);
      setOperation = OP_SET_LOCAL;
      // It's safe to assign OP_ERROR here because getOperation is not used for
      // local initialization.
      getOperation = OP_ERROR;
      isLocalInitialization = true;
    }
  }

  // Parse the get/set operations
  if (canAssign && match(parser, TOKEN_EQUALS)) {
    // SETTING WITH '=' ------------------------------------
    if (setOperation == OP_DEFINE_GLOBAL &&
        parser->currentCompiler->scopeDepth == 0) {
      ObjString *identifierName = copyStringVal(
          &parser->objects, name->start, name->length, parser->stringPool);

      tableSet(&parser->declaredGlobals, identifierName, NULL_VAL);
    }

    bool canPopExpr = expression(parser, canDeclareVar);
    // Global definitions consume their value; preserve it for an enclosing
    // assignment or expression statement.
    if (setOperation == OP_DEFINE_GLOBAL || !canPopExpr)
      emitOp(parser, OP_CLONE);

    if (isLocalInitialization) markLocalInitialised(parser, (uint16_t)arg);
    // Definitions consume the assigned value (locals keep it in their stack
    // slot), so callers must not pop it.
    if (isLocalInitialization) canPopResult = false;
    emitOps(parser, setOperation, (uint8_t)arg);
  } else if (canAssign && isAssignmentToken(peek(parser))) {
    // SETTING WITH 'x=' ------------------------------------
    TokenKind op = next(parser)->type;

    // Get var -> add expr -> set global
    emitOps(parser, getOperation, (uint8_t)arg);
    expression(parser, canDeclareVar);

    emitOp(parser, getOp(op, INFIX));
    emitOps(parser, setOperation, (uint8_t)arg);
  } else if (prefixOperator != NULL &&
             (prefixOperator->type == TOKEN_PLUS_PLUS ||
              prefixOperator->type == TOKEN_MINUS_MINUS)) {
    // SETTING WITH '++/-- a' ------------------------------------
    // Get var -> add 1 -> set var
    TokenKind op = prefixOperator->type;
    emitOps(parser, getOperation, (uint8_t)arg);
    emitOps(parser, OP_PUSH_1, getOp(op, PREFIX));
    emitOps(parser, setOperation, (uint8_t)arg);
  } else if (peek(parser)->type == TOKEN_PLUS_PLUS ||
             peek(parser)->type == TOKEN_MINUS_MINUS) {
    // SETTING WITH 'a ++/--' ------------------------------------
    // Get var -> add 1 -> set var
    TokenKind op = peek(parser)->type;
    emitOps(parser, getOperation, (uint8_t)arg);
    emitOp(parser, OP_CLONE);
    emitOps(parser, OP_PUSH_1, getOp(op, PREFIX));
    emitOps(parser, setOperation, (uint8_t)arg);
    emitOp(parser, OP_POP);
  } else {
    // GETTING --------------------------------------------------
    if (getOperation == OP_ERROR) {
      errorFromToken(
          name, "Variable used before initialization or in invalid context.");
      parserErrorState(parser);
    } else {
      emitOps(parser, getOperation, (uint8_t)arg);
    }
  }
  // Return false if we just initialised a local, meaning we can't pop it
  return canPopResult;
}

/// @brief Parses an identifier (and any ++/+=/= exprs next to it)
/// @param parser parser
/// @param name name of the identifier
/// @param canAssign whether assignment is allowed in the current context
/// @param canDeclareVar whether a new variable can be made in the current
/// context
/// @return whether the result can be popped
static bool identifier(Parser *parser, Token *name, bool canAssign,
                       bool canDeclareVar) {
  if (name->type != TOKEN_IDENTIFIER) {
    errorFromToken(name, "Expect variable.");
    parserErrorState(parser);
    return false;
  }
  return namedVariable(parser, name, canAssign, canDeclareVar);
}

static Value number(const char *start, int length) {
  char *numStr = copySourceStr(start, length);
  char *endPtr;

  double value = strtod(numStr, &endPtr);
  free(numStr);

  return NUMBER_VAL(value);
}

static void value(Parser *parser, Token *val) {
  Value value;
  switch (val->type) {
  case TOKEN_NUMBER: {
    value = number(val->start, val->length);
    break;
  }
  case TOKEN_TRUE: {
    value = BOOL_VAL(true);
    break;
  }
  case TOKEN_FALSE: {
    value = BOOL_VAL(false);
    break;
  }
  case TOKEN_NULL: {
    value = NULL_VAL;
    break;
  }
  case TOKEN_STRING: {
    ObjString *string = copyStringVal(&parser->objects, val->start + 1,
                                      val->length - 2, parser->stringPool);

    // Check for \n, \t, \r,...
    for (char *c = string->chars; *c != '\0'; c++) {
      if (*c == '\n') *c = ' ';
      else if (*c == '\\') {
        // Can't be something usefull
        if (*(c + 1) == '\0') continue;
        // Is something (mayb)
        switch (*(c + 1)) {
        case 'n': {
          *c = '\n';
          *(++c) = ' '; // Skip extra char
          break;
        }
        case 'r': {
          *c = ' ';
          *(++c) = '\r';
          break;
        }
        case '"': {
          *c = ' ';
          *(++c) = '\"';
          break;
        }
        default: continue;
        }
      }
    }

    value = OBJECT_VAL(string);
    break;
  }
  default: {
    char *source = copySourceStr(val->start, val->length);
    errorFromToken(val, "Cannot parse a value from '%s'", source);
    free(source);
    parserErrorState(parser);
    return;
  }
  }

  // If the constant offset is bigger than 255, switch to 2-byte adresses
  if (currentChunk(parser)->constants.count < 256) {
    emitOps(parser, OP_CONSTANT_8, currentChunk(parser)->constants.count);
  } else if (currentChunk(parser)->constants.count < UINT16_MAX) {
    emitOp(parser, OP_CONSTANT_16);
    uint16_t index = currentChunk(parser)->constants.count;
    emitOps(parser, (uint8_t)(index >> 8), (uint8_t)index);
  } else {
    errorFromToken(val, "Too many constants.");
    parserErrorState(parser);
  }

  writeConstant(currentChunk(parser), value);
}

static uint8_t argumentList(Parser *parser) {
  uint8_t argCount = 0;
  skipWhiteSpace(parser);
  if (!check(parser, TOKEN_RIGHT_ROUND_BRACKET)) {
    do {
      expression(parser, false);
      skipWhiteSpace(parser);

      if (argCount == 255) {
        errorFromToken(peek(parser), "Can't have more than 255 arguments.");
        parserErrorState(parser);
      }

      argCount++;
    } while (match(parser, TOKEN_COMMA));
  }
  consume(parser, TOKEN_RIGHT_ROUND_BRACKET, peek(parser),
          "Expect ')' after arguments.");
  return argCount;
}

static void call(Parser *parser) {
  uint8_t argCount = argumentList(parser);
  emitOps(parser, OP_CALL, argCount);
}

static int infixBindingPower(TokenKind op, ReturnSide retRhs) {
  switch (op) {
  case TOKEN_AND_AND:        return PREC_L_AND * 2 + retRhs;
  case TOKEN_OR_OR:          return PREC_L_OR * 2 + retRhs;

  case TOKEN_GREATER:
  case TOKEN_GREATER_EQUALS:
  case TOKEN_LESS:
  case TOKEN_LESS_EQUALS:
  case TOKEN_EQUALS_EQUALS:
  case TOKEN_NOT_EQUALS:
    return PREC_COMPARISON * 2 + retRhs;
    /*
      case TOKEN_EQUALS:
      case TOKEN_PLUS_EQUALS:
      case TOKEN_OR_EQUALS:
      case TOKEN_AND_EQUALS:
      case TOKEN_STAR_EQUALS:
      case TOKEN_MINUS_EQUALS:
      case TOKEN_POWER_EQUALS:
      case TOKEN_SLASH_EQUALS:
      case TOKEN_PERCENT_EQUALS: return PREC_ASSIGN * 2 + !retRhs;
    */
  case TOKEN_OR:      return PREC_B_OR * 2 + retRhs;
  case TOKEN_XOR:     return PREC_B_XOR * 2 + retRhs;
  case TOKEN_AND:     return PREC_B_AND * 2 + retRhs;

  case TOKEN_PLUS:
  case TOKEN_MINUS:   return PREC_SUM * 2 + retRhs;
  case TOKEN_STAR:
  case TOKEN_PERCENT:
  case TOKEN_SLASH:   return PREC_FACTOR * 2 + retRhs;
  case TOKEN_POWER:   return PREC_POWER * 2 + !retRhs;

  default:            return -1;
  }
}

static int prefixBindingPower(TokenKind op) {
  switch (op) {
  case TOKEN_MINUS:
  case TOKEN_NOT:
  case TOKEN_PLUS:               return PREC_UNARY * 2;
  case TOKEN_LEFT_ROUND_BRACKET: return PREC_GROUPING * 2;
  case TOKEN_PLUS_PLUS:
  case TOKEN_MINUS_MINUS:        return PREC_POSTFIX * 2;
  default:                       return -1;
  }
}

static int postfixBindingPower(TokenKind op) {
  switch (op) {
  case TOKEN_PLUS_PLUS:
  case TOKEN_MINUS_MINUS: return PREC_POSTFIX * 2 + 1;
  default:                return -1;
  }
}

static int prefix(Parser *parser, Token *current, int minBp,
                  bool canDeclareVar) {
  switch (current->type) {

    // Values
  case TOKEN_NUMBER:
  case TOKEN_STRING:
  case TOKEN_FALSE:
  case TOKEN_TRUE:
  case TOKEN_NULL:
    value(parser, current);
    return 0;

    // Assignment & variables
  case TOKEN_IDENTIFIER: {
    bool canAssign = minBp <= PREC_ASSIGN;
    // Return 1 when we can't pop the result
    return !identifier(parser, current, canAssign, canDeclareVar);
  }

  // Prefix
  case TOKEN_PLUS: {
    warningFromToken(
        current, "Putting a '+' in front of a value is unneccesary and will be "
                 "ignored.");
    int rightBindingPower = prefixBindingPower(current->type);
    prefix(parser, next(parser), rightBindingPower, canDeclareVar);
    return 0;
  }
  case TOKEN_PLUS_PLUS:
  case TOKEN_MINUS_MINUS: {
    // try parsing a variable
    identifier(parser, next(parser), false, canDeclareVar);
    return 0;
  }
  case TOKEN_MINUS:
  case TOKEN_NOT:   {
    int rightBindingPower = prefixBindingPower(current->type);
    prefix(parser, next(parser), rightBindingPower, canDeclareVar);

    emitOp(parser, getOp(current->type, PREFIX));
    return 0;
  }

  // Brackets
  case TOKEN_LEFT_ROUND_BRACKET: {
    expressionBp(parser, PREC_EXPRESSION, canDeclareVar);
    consume(parser, TOKEN_RIGHT_ROUND_BRACKET, current,
            "Found no closing parentheses after '('.");
    return 0;
  }

  default: {
    // Report error and try parsing the next token
    errorUnexpectedToken(parser, current);
    return -1;
  }
  }
}

static int infix(Parser *parser, Token *current, int minBp,
                 bool canDeclareVar) {
  TokenKind op = current->type;
  switch (op) {
  case TOKEN_AND_AND: {
    int lBindingPower = infixBindingPower(TOKEN_AND_AND, LHS);
    int rBindingPower = infixBindingPower(TOKEN_AND_AND, RHS);
    if (lBindingPower < minBp || lBindingPower == -1) return 1;

    next(parser);
    int endJump = emitJump(parser, OP_JUMP_IF_FALSE);

    emitOp(parser, OP_POP);
    expressionBp(parser, rBindingPower, canDeclareVar);

    patchJump(parser, endJump);
    emitOps(parser, OP_CONVERT_TYPE, CONV_BOOL);
    return 0;
  }
  case TOKEN_OR_OR: {
    int lBindingPower = infixBindingPower(TOKEN_OR_OR, LHS);
    int rBindingPower = infixBindingPower(TOKEN_OR_OR, RHS);
    if (lBindingPower < minBp || lBindingPower == -1) return 1;

    next(parser);
    int elseJump = emitJump(parser, OP_JUMP_IF_FALSE);
    int endJump = emitJump(parser, OP_JUMP);

    patchJump(parser, elseJump);
    emitOp(parser, OP_POP);

    expressionBp(parser, rBindingPower, canDeclareVar);
    patchJump(parser, endJump);
    emitOps(parser, OP_CONVERT_TYPE, CONV_BOOL);
    return 0;
  }
  case TOKEN_LEFT_ROUND_BRACKET: {
    next(parser);
    call(parser);
    return 0;
  }
  default: {
    int lBindingPower = infixBindingPower(op, LHS);
    int rBindingPower = infixBindingPower(op, RHS);

    if (lBindingPower < minBp || lBindingPower == -1) return 1;

    next(parser);

    expressionBp(parser, rBindingPower, canDeclareVar);

    emitOp(parser, getOp(current->type, INFIX));
    return 0;
  }
  }
}

static int postfix(Parser *parser, Token *current, int minBp) {
  int lBindingPower = postfixBindingPower(current->type);
  if (lBindingPower < minBp) return 1;

  switch (current->type) {
  case TOKEN_PLUS_PLUS:
  case TOKEN_MINUS_MINUS: {
    next(parser);
    return 0;
  }
  default: return 0;
  }
}

static bool expressionBp(Parser *parser, int minBp, bool canDeclareVar) {
  skipWhiteSpace(parser);
  Token *current = next(parser);

  if (current->type == TOKEN_EOF) return false;

  bool canPopResult = true;

  int prefixResult = prefix(parser, current, minBp, canDeclareVar);
  if (prefixResult == -1) return false;
  if (prefixResult == 1) canPopResult = false;

  for (;;) {
    skipWhiteSpace(parser);
    Token *current = peek(parser);
    if (current->type == TOKEN_EOF) break;
    if (postfixBindingPower(current->type) != -1) {
      if (postfix(parser, current, minBp) == 1) break;
      continue;
    }

    if (infix(parser, current, minBp, canDeclareVar) == 1) break;
  }

  // Catch equality silently returning
  bool canAssign = minBp <= PREC_ASSIGN;
  if (!canAssign && isAssignmentToken(peek(parser))) {
    // Reuse the current token at the start of the expression
    errorAtCurrent(parser, "Invalid assignment target.");
    next(parser);
  }
  return canPopResult;
}

/// @brief Parses an expression and leaves it's value on the stack. Returns true
/// if you are allowed to pop the value later, false if you can't.
/// @param parser parser to parse with
static bool expression(Parser *parser, bool canDeclareVar) {
  int localCount = parser->currentCompiler->localCount;
  return expressionBp(parser, 0, canDeclareVar);
}

//____________________________________________
//                STATEMENTS
//____________________________________________

static void expressionStatement(Parser *parser, bool canDeclareVar) {
  bool canPop = expression(parser, canDeclareVar);
  if (canPop) emitOp(parser, OP_POP);
}

static void block(Parser *parser) {
  consume(parser, TOKEN_LEFT_SQUIGGLY_BRACKET, peek(parser),
          "Cannot start a block without a '{'.");

  for (;;) {
    skipWhiteSpace(parser);
    if (check(parser, TOKEN_RIGHT_SQUIGGLY_BRACKET) || check(parser, TOKEN_EOF))
      break;

    declaration(parser);
  }

  consume(parser, TOKEN_RIGHT_SQUIGGLY_BRACKET, peek(parser),
          "Excpect '}' after a block.");
}

static void function(Parser *parser, FunctionType type) {
  Compiler compiler;
  initCompiler(parser, &compiler, type);
  beginScope(parser); // No need for endScope(), compiler exits once fn is done

  skipWhiteSpace(parser);
  consume(parser, TOKEN_LEFT_ROUND_BRACKET, peek(parser),
          "Expect '(' after function name.");

  skipWhiteSpace(parser);
  if (!check(parser, TOKEN_RIGHT_ROUND_BRACKET)) {
    Compiler *current = parser->currentCompiler;
    do {
      current->function->arity++;
      if (current->function->arity > 255) {
        errorAtCurrent(parser, "Can't have more than 255 parameters.");
      }

      skipWhiteSpace(parser);
      consume(parser, TOKEN_IDENTIFIER, peek(parser), "Expect parameter name.");
      uint16_t constant = parseVariable(parser);
      defineVariable(parser, constant);

      skipWhiteSpace(parser);
    } while (match(parser, TOKEN_COMMA));
  }

  skipWhiteSpace(parser);
  consume(parser, TOKEN_RIGHT_ROUND_BRACKET, peek(parser),
          "Expect ')' after function parameters.");
  block(parser); // Consumes the '{'

  // Get the compiled function and revert to old function
  ObjFunction *function = endCompiler(parser);

  uint16_t constant = writeConstant(currentChunk(parser), OBJECT_VAL(function));
  emit8or16bytes(parser, constant, OP_CONSTANT_8, OP_CONSTANT_16);
}

static void functionDeclaration(Parser *parser) {
  consume(parser, TOKEN_IDENTIFIER, peek(parser), "Expect function name.");
  uint16_t global = parseVariable(parser); // Parse name

  if (parser->currentCompiler->scopeDepth == 0) {
    Token *name = previous(parser);
    ObjString *identifierName = copyStringVal(&parser->objects, name->start,
                                              name->length, parser->stringPool);
    tableSet(&parser->declaredGlobals, identifierName, NULL_VAL);
  }

  // Initialise function so that even local functions can be recursive
  markInitialised(parser);

  // Leaves function object on top of the stack
  function(parser, TYPE_FUNCTION);
  // Store the function (stacktop) inside of our global
  defineVariable(parser, global);
}

static void setPinStatement(Parser *parser) {
  next(parser);

  // Parse expression for pin (digital for now)
  expression(parser, false); // Will be consumed by setPin

  consume(parser, TOKEN_TO, peek(parser), "Expect 'to' after pin number.");

  // Get value to set it to
  expression(parser, false); // Will be consumed by setPin

  emitOp(parser, OP_SETPIN);
  parser->needsArduino = true;
}

static void delayStatement(Parser *parser) {
  next(parser);

  // parse the delay amount
  expression(parser, false);

  // parse the time unit
  OpCode delayOp;
  switch (next(parser)->type) {
  case TOKEN_HOURS:        delayOp = OP_DELAY_H; break;
  case TOKEN_MINUTES:      delayOp = OP_DELAY_M; break;
  case TOKEN_SECONDS:      delayOp = OP_DELAY_S; break;
  case TOKEN_MILLISECONDS: delayOp = OP_DELAY_MS; break;
  case TOKEN_MICROSECONDS: delayOp = OP_DELAY_MICROS; break;
  default:
    errorFromToken(previous(parser),
                   "Expect time unit after delay amount. (h, m, s, ms, µs)");
    return;
  }
  emitOp(parser, delayOp);
}

static void printStatement(Parser *parser) {
  // Consume 'print'
  consume(parser, TOKEN_PRINT, peek(parser),
          "Tried parsing a print statement without a print token.");
  skipWhiteSpace(parser);

  expression(parser, false);
  emitOp(parser, OP_PRINT);
}

static void ifStatement(Parser *parser) {
  next(parser);

  bool canPopCond = expression(parser, true);

  skipWhiteSpace(parser);
  consume(parser, TOKEN_THEN, peek(parser),
          "Expect a 'then' after if condition.");

  int thenJump = emitJump(parser, OP_JUMP_IF_FALSE);
  if (canPopCond) emitOp(parser, OP_POP);

  statement(parser, false);

  int elseJump = emitJump(parser, OP_JUMP);

  patchJump(parser, thenJump);
  if (canPopCond) emitOp(parser, OP_POP);

  skipWhiteSpace(parser);
  if (match(parser, TOKEN_ELSE)) statement(parser, false);
  patchJump(parser, elseJump);
}

// This can be optimised WAY more if wanted
static void switchStatement(Parser *parser) {
  next(parser);

  skipWhiteSpace(parser);
  bool canPopSwitch = expression(parser, true);

  skipWhiteSpace(parser);
  if (!consume(parser, TOKEN_LEFT_SQUIGGLY_BRACKET, peek(parser),
               "Expect '{' after switch operand."))
    return;

  // Consume cases and emit if / else statements
  Vector exitJumps = initVector(sizeof(int));
  do {
    skipWhiteSpace(parser);
    if (peek(parser)->type == TOKEN_DEFAULT) break;

    if (!consume(parser, TOKEN_CASE, peek(parser),
                 "Expect 'case' inside switch statement."))
      return;

    // The value to match to gets compared to the switch value
    expression(parser, false);
    emitOp(parser, OP_CASE);
    // If this is not it, jump to the next case.
    int elseJump = emitJump(parser, OP_JUMP_IF_FALSE);
    emitOp(parser, OP_POP);

    skipWhiteSpace(parser);
    if (!consume(parser, TOKEN_COLON, peek(parser),
                 "Expect ':' after switch case."))
      return;

    statement(parser, false);

    // Register exitJump offset to be patched
    int exitJump = emitJump(parser, OP_JUMP);
    vecPush(&exitJumps, &exitJump);

    patchJump(parser, elseJump);
    emitOp(parser, OP_POP);

    skipWhiteSpace(parser);
    if (check(parser, TOKEN_EOF)) {
      errorFromToken(previous(parser), "Expect '}' after switch statement.");
      parserErrorState(parser);
      return;
    }
  } while (!match(parser, TOKEN_RIGHT_SQUIGGLY_BRACKET));

  // Potentially parse a default statement
  if (peek(parser)->type == TOKEN_DEFAULT) {
    next(parser);
    if (!consume(parser, TOKEN_COLON, peek(parser),
                 "Expect ':' after default."))
      return;

    // Parse default statement
    statement(parser, false);

    skipWhiteSpace(parser);
    if (!consume(parser, TOKEN_RIGHT_SQUIGGLY_BRACKET, peek(parser),
                 "Expect end of switch statement after default case."))
      return;
  }

  // Patch exit jumps before default case, so they automatically go to default
  for (int i = exitJumps.count; i > 0; i--) {
    int exitJump;
    vecPop(&exitJumps, &exitJump);
    patchJump(parser, exitJump);
  }

  // Pop switch value
  if (canPopSwitch) emitOp(parser, OP_POP);
}

static void loopStatement(Parser *parser) {
  Token *loopToken = next(parser);
  int loopStart = currentChunk(parser)->byteCode.count;

  enterLoop(parser, loopStart);

  // Will always run, but is kindof very weird if someone tries to
  statement(parser, true);
  emitLoop(parser, loopStart, loopToken);

  exitLoop(parser, currentChunk(parser)->byteCode.count - 1);
}

static void whileStatement(Parser *parser) {
  Token *whileToken = next(parser);
  int loopStart = currentChunk(parser)->byteCode.count;

  enterLoop(parser, loopStart);

  // While cond will always run & define glob-/local can be run repeatedly
  bool canPop = expression(parser, true);

  int exitJump = emitJump(parser, OP_JUMP_IF_FALSE);
  if (canPop) emitOp(parser, OP_POP);
  statement(parser, false); // While loop might not run
  emitLoop(parser, loopStart, whileToken);

  patchJump(parser, exitJump);
  if (canPop) emitOp(parser, OP_POP);

  exitLoop(parser, currentChunk(parser)->byteCode.count - 1);
}

static void doWhileStatement(Parser *parser) {
  // Do
  Token *doToken = next(parser);
  int loopStart = currentChunk(parser)->byteCode.count;

  enterLoop(parser, loopStart);

  // Something (will always run)
  statement(parser, true);

  // while
  skipWhiteSpace(parser);
  consume(parser, TOKEN_WHILE, peek(parser),
          "Expect a 'while (condition)' after statement.");

  // Condition (also always runs x1+)
  bool canPopCond = expression(parser, true);
  int exitJump = emitJump(parser, OP_JUMP_IF_FALSE);
  if (canPopCond) emitOp(parser, OP_POP);
  emitLoop(parser, loopStart, doToken);

  patchJump(parser, exitJump);
  if (canPopCond) emitOp(parser, OP_POP);

  exitLoop(parser, currentChunk(parser)->byteCode.count - 1);
}

static void forStatement(Parser *parser) {
  beginScope(parser);

  Token *forToken = next(parser);
  skipWhiteSpace(parser);
  consume(parser, TOKEN_LEFT_ROUND_BRACKET, peek(parser),
          "Expect a '(' after 'for'.");

  // Initialiser // for (<-here
  skipWhiteSpace(parser);
  if (match(parser, TOKEN_POINT_COMMA)) {
    // No initialiser
  } else {
    // Initialiser can make a variable obviously
    expressionStatement(parser, true);

    skipWhiteSpace(parser);
    consume(parser, TOKEN_POINT_COMMA, peek(parser),
            "Expect a ';' after initialiser.");
  }

  skipWhiteSpace(parser);

  // Loop condition // for ( a = 0 ; <-here
  int loopStart = currentChunk(parser)->byteCode.count;

  int exitJump = -1;
  bool canPopIncrementExpr = true;
  if (!match(parser, TOKEN_POINT_COMMA)) {
    // This can make a var, since it's a new scope and always runs
    canPopIncrementExpr = expression(parser, true);

    skipWhiteSpace(parser);
    consume(parser, TOKEN_POINT_COMMA, peek(parser),
            "Expect ';' after loop condition.");

    // Jump out of the loop if the condition is false.
    exitJump = emitJump(parser, OP_JUMP_IF_FALSE);
    if (canPopIncrementExpr) emitOp(parser, OP_POP); // Condition.
  }

  // Increment // for ( a = 0; a < 10 ; <-here
  skipWhiteSpace(parser);
  if (!match(parser, TOKEN_RIGHT_ROUND_BRACKET)) {
    int bodyJump = emitJump(parser, OP_JUMP);
    int incrementStart = currentChunk(parser)->byteCode.count;

    // This might not always run
    expression(parser, false);
    emitOp(parser, OP_POP);

    skipWhiteSpace(parser);
    consume(parser, TOKEN_RIGHT_ROUND_BRACKET, peek(parser),
            "Expect ')' after for clauses.");

    emitLoop(parser, loopStart, forToken);
    loopStart = incrementStart;
    patchJump(parser, bodyJump);
  }

  enterLoop(parser, loopStart);

  // Might not always run
  statement(parser, false);

  emitLoop(parser, loopStart, forToken);

  if (exitJump != -1) {
    patchJump(parser, exitJump);
    if (canPopIncrementExpr) emitOp(parser, OP_POP); // Condition
  }

  exitLoop(parser, currentChunk(parser)->byteCode.count - 1);

  endScope(parser);
}

static void breakStatement(Parser *parser) {
  if (parser->breaksToPatch.count <= 0) {
    errorFromToken(next(parser), "Cannot break out of program.");
    parserErrorState(parser);
    return;
  }
  next(parser);

  // push a jump instruction to the breaksToPatch vector
  // for any loop to deal with
  int offset = currentChunk(parser)->byteCode.count;

  Vector *breakOffsets =
      vecGet(&parser->breaksToPatch, parser->breaksToPatch.count - 1);
  vecPush(breakOffsets, &offset);

  // push the jump instruction with dummy values
  emitOp(parser, OP_JUMP);
  emitOps(parser, 0xff, 0xff);
}

static void continueStatement(Parser *parser) {
  if (parser->continueIndices.count <= 0) {
    errorFromToken(next(parser), "Cannot continue inside of program.");
    parserErrorState(parser);
    return;
  }
  next(parser);

  emitOp(parser, OP_LOOP);

  int loopStart = *(int *)vecGet(&parser->continueIndices,
                                 parser->continueIndices.count - 1);

  int offset = currentChunk(parser)->byteCode.count - loopStart + 2;

  emitOps(parser, (uint8_t)(offset >> 8), (uint8_t)offset);
}

static void returnStatement(Parser *parser) {
  next(parser); // Consume return token
  if (isAtEnd(parser) || isStatementToken(peek(parser)->type)) {
    emitReturn(parser);
  } else {
    expression(parser, false);
    emitOp(parser, OP_RETURN);
  }
}

static void synchronize(Parser *parser) {
  parser->hadError = false;
  while (peek(parser)->type != TOKEN_EOF) {
    if (match(parser, TOKEN_POINT_COMMA) || peek(parser)->type == TOKEN_NEWLINE)
      break; // break out of loop & skip whitespace

    switch (peek(parser)->type) {
    case TOKEN_FUNCTION:
    case TOKEN_PRINT:
    case TOKEN_DEFINE:
    case TOKEN_FOR:
    case TOKEN_IF:
    case TOKEN_WHILE:
    case TOKEN_DO:
    case TOKEN_BREAK:
    case TOKEN_CONTINUE:
    case TOKEN_SWITCH:
    case TOKEN_LOOP:
    case TOKEN_RETURN:
    case TOKEN_SETPIN:
    case TOKEN_READPIN:
    case TOKEN_DELAY:
    case TOKEN_LEFT_SQUIGGLY_BRACKET:
    case TOKEN_RIGHT_ROUND_BRACKET:
    case TOKEN_RIGHT_SQUIGGLY_BRACKET: return; // Found new statement start
    default:                           next(parser); continue;
    }
  }
  skipWhiteSpace(parser);
}

static void statement(Parser *parser, bool canDeclareVar) {
  skipWhiteSpace(parser);
  Token *current = peek(parser);

  switch (current->type) {
  case TOKEN_SETPIN:                setPinStatement(parser); break;
  case TOKEN_DELAY:                 delayStatement(parser); break;
  case TOKEN_PRINT:                 printStatement(parser); break;
  case TOKEN_IF:                    ifStatement(parser); break;
  case TOKEN_SWITCH:                switchStatement(parser); break;
  case TOKEN_LOOP:                  loopStatement(parser); break;
  case TOKEN_WHILE:                 whileStatement(parser); break;
  case TOKEN_DO:                    doWhileStatement(parser); break;
  case TOKEN_FOR:                   forStatement(parser); break;
  case TOKEN_BREAK:                 breakStatement(parser); break;
  case TOKEN_CONTINUE:              continueStatement(parser); break;
  case TOKEN_RETURN:                returnStatement(parser); break;
  case TOKEN_LEFT_SQUIGGLY_BRACKET: {
    beginScope(parser);
    block(parser);
    endScope(parser);
    break;
  }
  case TOKEN_POINT_COMMA:
    // Report error, logic underneath will deal with cleanup
    errorFromToken(current, "Expected statement, but got ';'.");
    parserErrorState(parser);
    break;
  default: expressionStatement(parser, canDeclareVar); break;
  }

  // Possibly skip ';'
  match(parser, TOKEN_POINT_COMMA);
}

static void declaration(Parser *parser) {
  skipWhiteSpace(parser);
  if (match(parser, TOKEN_FUNCTION)) {
    functionDeclaration(parser);
  } else {
    statement(parser, true);
  }
  if (parser->hadError) {
    synchronize(parser);
  }
}

static void program(Parser *parser) {
  while (peek(parser)->type != TOKEN_EOF) {
    if (peek(parser)->type == TOKEN_EOF) break;
    declaration(parser);
  }
}

ObjFunction *parse(Parser *parser) {
  program(parser);

  ObjFunction *function = endCompiler(parser);

  return function;
}

#endif