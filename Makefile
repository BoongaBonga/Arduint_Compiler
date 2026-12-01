SOURCE = chunk.c cmdLineFlags.c collection.c common.c debug.c errorHandling.c memory.c object.c parser.c scanner.c serial.c uploader.c vm.c
OBJS = assets.o
TARGET = arduint
GCCFLAGS = -lwinmm
FLAGS = -ds -dp -dv
PORT = COM4

INPUTFILE = test.ardt

.PHONY: all clean run lex debug_lex debug_run updateVM

all: ${TARGET}.exe

assets.o: assets.rc main.hex
	windres assets.rc -O coff -o assets.o

${TARGET}.exe: ${SOURCE} ${OBJS} main.c
	gcc ${SOURCE} ${OBJS} main.c ${GCCFLAGS} -o ${TARGET}.exe

tests.exe: ${SOURCE} ${OBJS} tests.c
	gcc ${SOURCE} ${OBJS} tests.c ${GCCFLAGS} -o tests.exe

clean:
	del ${TARGET}.exe assets.o

run: ${TARGET}.exe
	./${TARGET}.exe ${INPUTFILE} -mr -p ${PORT}

lex: ${TARGET}.exe
	./${TARGET}.exe ${INPUTFILE} -ml

debug_lex: ${TARGET}.exe
	./${TARGET}.exe ${INPUTFILE} -ml -ds -dp 

debug_run: ${TARGET}.exe
	./${TARGET}.exe ${INPUTFILE} -mr -ds -dp -dv -p ${PORT}

updateVM: all
