CC      = clang
CFLAGS  = -Wall -Wextra -O2 -std=c11 $(shell pkg-config --cflags sdl2)
LDFLAGS = $(shell pkg-config --libs sdl2) -lm

SRCS    = src/main.c src/sid.c src/cli.c src/gui.c src/script.c
OBJS    = $(SRCS:.c=.o)
TARGET  = retro-sound-lab

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(OBJS) -o $@ $(LDFLAGS)

src/%.o: src/%.c
	$(CC) $(CFLAGS) -c $< -o $@

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean
