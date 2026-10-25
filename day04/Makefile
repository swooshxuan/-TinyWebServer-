CC := gcc
CFLAGS := -Wall -Wextra -g -O0
TARGET := fork_demo
SRCS := fork_demo.c
OBJS := $(SRCS:.c=.o)


all:$(TARGET)

$(TARGET): $(OBJS)
	$(CC) $(CFLAGS) -o $@ $^

%.o: %.c
	$(CC) $(CFLAGS) -c -o $@ $<
clean:
	rm -f $(OBJS) $(TARGET)
.PHONY:all clean