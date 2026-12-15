CC ?= gcc
CFLAGS ?= -Wall -Wextra -O2 -std=c11 -I../../common
LDFLAGS ?= -lpthread

COMMON_SRCS = ../../common/sg_proto.c ../../common/sg_conf.c

all: sgradio

sgradio: sgradio.c $(COMMON_SRCS)
	$(CC) $(CFLAGS) -o $@ $^ $(LDFLAGS)

clean:
	rm -f sgradio
