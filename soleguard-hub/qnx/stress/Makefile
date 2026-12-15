CC ?= cc
CFLAGS ?= -O2 -Wall -Wextra -std=c11

TARGET := stress

.PHONY: all clean

all: $(TARGET)

$(TARGET): stress.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f $(TARGET) $(TARGET).exe
