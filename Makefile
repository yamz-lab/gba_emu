CC := gcc
CFLAGS := -Wall -Wextra -O2 -Iinclude

SRC := src/main.c
OUT := gba-emu.exe

all: $(OUT)

$(OUT): $(SRC)
	$(CC) $(CFLAGS) -o $@ $^

clean:
	del /Q $(OUT) 2>NUL

run: $(OUT)
	.\$(OUT)

.PHONY: all clean run
