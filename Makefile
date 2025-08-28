
CC = gcc
CFLAGS = -O2 -std=c11 -Wall -Wextra
TARGET = huffman
SRCS = huffman.c
OBJS = $(SRCS:.c=.o)

all: $(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -f $(OBJS) $(TARGET)

.PHONY: all clean
