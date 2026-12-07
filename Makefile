SOURCE = chunk.c cmdLineFlags.c collection.c common.c compiler.c debug.c errorHandling.c memory.c nativeFunctions.c object.c parser.c scanner.c serial.c uploader.c vm.c
OBJS = $(SOURCE:.c=.o) assets.o
CODE_OBJS = $(SOURCE:.c=.o) main.o
TARGET = arduint

GCCFLAGS = -lwinmm
DEPFLAGS = -MMD -MP
FLAGS = -ds -dp -dv
PORT = COM4

INPUTFILE = test.ardt

.PHONY: all safe clean run lex repl debug_lex debug_run debug_repl updateVM

all: $(TARGET).exe


safe: assets.o
	gcc $(SOURCE) assets.o main.c $(GCCFLAGS) -o $(TARGET).exe

# Compile each C file separately
%.o: %.c
	gcc $(DEPFLAGS) -c $< -o $@

# Compile resources
assets.o: assets.rc main.hex
	windres assets.rc -O coff -o assets.o

# Link everything together
$(TARGET).exe: $(OBJS) main.o
	gcc $(OBJS) main.o $(GCCFLAGS) -o $(TARGET).exe

# Run executables
main.o: main.c
	gcc $(DEPFLAGS) -c main.c -o main.o

# Rebuild existing objects when the dependency rules are first introduced or updated.
$(CODE_OBJS): Makefile

-include $(CODE_OBJS:.o=.d)

clean:
	del $(TARGET).exe $(OBJS) main.o $(CODE_OBJS:.o=.d)

run: $(TARGET).exe
	./$(TARGET).exe $(INPUTFILE) -mr -p $(PORT)

repl: $(TARGET).exe
	./$(TARGET).exe -mr -p $(PORT)

lex: $(TARGET).exe
	./$(TARGET).exe $(INPUTFILE) -ml

debug_lex: $(TARGET).exe
	./$(TARGET).exe $(INPUTFILE) -ml -ds -dp 

debug_run: $(TARGET).exe
	./$(TARGET).exe $(INPUTFILE) -mr -ds -dp -dv -p $(PORT)
	
debug_repl: $(TARGET).exe
	./$(TARGET).exe -mr -ds -dp -dv -p $(PORT)

updateVM: all
