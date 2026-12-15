CC ?= qcc
CFLAGS ?= -std=c11 -Wall -Wextra -O2 -I../../common
LDFLAGS ?=

COMMON_SRCS = ../../common/sg_conf.c
TARGET = ward-ui

.PHONY: all clean

all: $(TARGET)

$(TARGET): ward_ui.c $(COMMON_SRCS)
	$(CC) $(CFLAGS) -o $@ ward_ui.c $(COMMON_SRCS) $(LDFLAGS)

clean:
	rm -f $(TARGET)
