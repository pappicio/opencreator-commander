CC := $(CROSS_COMPILE)gcc
STRIP := $(CROSS_COMPILE)strip
CFLAGS ?= -O2 -Wall -Wextra -Werror -std=c11 -D_GNU_SOURCE
LDFLAGS ?=
TARGET := ../bin/commander
SRC := commander.c

.PHONY: all clean
all: $(TARGET)

$(TARGET): $(SRC)
	$(CC) $(CFLAGS) -o $@ $< $(LDFLAGS) -lcrypt -lpthread -lutil -lm
	$(STRIP) $@ 2>/dev/null || true

clean:
	rm -f $(TARGET)
