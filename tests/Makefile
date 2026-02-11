CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
INCLUDES = -I./fake_freertos -I../time_triggered -I../scheduler-log -I.


BIN = tt_tests
OBJS = tt_tests.o \
       fake_freertos/freertos_stubs.o

SRC_LIB = ../time_triggered/tt_scheduler.c \
          ../time_triggered/tt_hooks.c \
		  ../time_triggered/tt_error_handling.c \
          ../scheduler-log/tt_trace.c

all: $(BIN)

$(BIN): $(OBJS)
	$(CC) $(CFLAGS) $(INCLUDES) -o $@ $^ $(SRC_LIB)

%.o: %.c
	$(CC) $(CFLAGS) $(INCLUDES) -c $< -o $@

clean:
	rm -f $(OBJS) $(BIN)

.PHONY: all clean
