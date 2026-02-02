CC ?= gcc
CFLAGS ?= -O2 -fPIC -Wall -Wextra -std=c11
INCLUDES = -I. -I../time_triggered -I..

LIB = libtttrace.so
OBJS = tt_trace.o

all: $(LIB)

$(LIB): $(OBJS)
	$(CC) -shared -o $@ $^

tt_trace.o: tt_trace.c tt_trace.h
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -f $(OBJS) $(LIB)

.PHONY: all clean
