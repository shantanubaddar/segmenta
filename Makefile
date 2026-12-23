CC      ?= cc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra -Wpedantic -D_POSIX_C_SOURCE=200809L
TARGET   = segmenta
SRCS     = src/main.c \
           src/util.c \
           src/project.c \
           src/sgm_io.c \
           src/parse_c.c \
           src/parse_rust.c \
           src/parse_seacount.c \
           src/deps.c \
           src/commands.c
OBJS     = $(SRCS:.c=.o)
PREFIX  ?= $(HOME)/.local

.PHONY: all clean install test

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $(OBJS)

src/%.o: src/%.c src/segmenta.h
	$(CC) $(CFLAGS) -c -o $@ $<

test: $(TARGET)
	python3 tests/run_tests.py ./$(TARGET)

install: $(TARGET)
	mkdir -p $(PREFIX)/bin
	cp $(TARGET) $(PREFIX)/bin/$(TARGET)

clean:
	rm -f $(OBJS) $(TARGET)
