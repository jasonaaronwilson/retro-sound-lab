CC      = clang
CFLAGS  = -Wall -Wextra -O2 -std=c11 -MMD -MP $(shell pkg-config --cflags sdl2)
LDFLAGS = $(shell pkg-config --libs sdl2) -lm -lz -lasound

SRCS    = src/main.c src/sid.c src/ym.c src/rack.c src/cli.c src/gui.c src/script.c src/cpu6502.c src/fileio.c src/midi.c src/instrument.c
OBJS    = $(SRCS:.c=.o)
CORE_OBJS = src/sid.o src/ym.o src/rack.o src/script.o src/cpu6502.o src/fileio.o src/instrument.o
DEPS    = $(OBJS:.o=.d)
TARGET  = retro-sound-lab
TEST_BIN = test_suite

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

-include $(DEPS)

run: $(TARGET)
	./$(TARGET)

test: $(CORE_OBJS) tests/test_suite.c
	$(CC) $(CFLAGS) -Isrc tests/test_suite.c $(CORE_OBJS) -lm -lz -o $(TEST_BIN)
	./$(TEST_BIN)

clean:
	rm -f $(OBJS) $(DEPS) $(TARGET) $(TEST_BIN)

.PHONY: all run test clean
