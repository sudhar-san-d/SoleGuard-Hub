CC ?= gcc
CFLAGS ?= -std=c11 -Wall -Wextra -O2 -Icommon
PYTHON ?= python3

COMMON_SRCS = common/sg_proto.c common/sg_core.c common/sg_journal.c common/sg_conf.c

.PHONY: all host test qnx sim bench clean

all: host

host: build/test_common

build/test_common: $(COMMON_SRCS) tests/unit/test_common.c
	mkdir -p build
	$(CC) $(CFLAGS) -o $@ $(COMMON_SRCS) tests/unit/test_common.c

test: host
	./build/test_common

qnx:
	@echo "QNX build: run with qcc when QNX SDP is sourced"

sim:
	$(PYTHON) sim/fleet_sim.py --help

bench:
	$(PYTHON) bench/report.py

clean:
	rm -rf build
