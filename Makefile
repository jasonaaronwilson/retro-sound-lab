CC      = clang
CFLAGS  = -Wall -Wextra -O2 -std=c11 -MMD -MP $(shell pkg-config --cflags sdl2)
LDFLAGS = $(shell pkg-config --libs sdl2) -lm

SRCS    = src/main.c src/sid.c src/ym.c src/rack.c src/cli.c src/gui.c src/script.c src/cpu6502.c src/sidfile.c
OBJS    = $(SRCS:.c=.o)
DEPS    = $(OBJS:.o=.d)
TARGET  = retro-sound-lab

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

-include $(DEPS)

run: $(TARGET)
	./$(TARGET)

clean:
	rm -f $(OBJS) $(DEPS) $(TARGET)

.PHONY: all run clean
