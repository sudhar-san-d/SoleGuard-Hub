CC ?= gcc
CFLAGS ?= -Wall -Wextra -O2 -std=c11 -I../../common

COMMON_SRCS = ../../common/sg_conf.c

all: supervisor

supervisor: supervisor.c $(COMMON_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -f supervisor
