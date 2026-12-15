CC ?= gcc
CFLAGS ?= -Wall -Wextra -O2 -std=c11 -I../../common

COMMON_SRCS = ../../common/sg_proto.c ../../common/sg_conf.c ../../common/sg_core.c ../../common/sg_journal.c

all: alertd

alertd: alertd.c $(COMMON_SRCS)
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -f alertd
