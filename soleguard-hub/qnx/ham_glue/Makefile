CC ?= gcc
CFLAGS ?= -Wall -Wextra -O2 -std=c11 -c
# On QNX with HAM enabled: make CFLAGS="-DUSE_HAM -Wall -Wextra -O2 -c" LDFLAGS="-lham"

all: ham_glue.o

ham_glue.o: ham_glue.c
	$(CC) $(CFLAGS) -o $@ $<

clean:
	rm -f ham_glue.o
