CC ?= gcc
CFLAGS ?= -O2 -Wall -Wextra -std=c11
LDFLAGS ?=
SRCS = main.c util.c config.c devices.c serial.c ppp.c net.c modem.c sound.c ui.c

.PHONY: all check clean

all: carrier

carrier: $(SRCS) carrier.h
	$(CC) $(CFLAGS) -o carrier $(SRCS) $(LDFLAGS)

check: carrier
	./carrier self-test
	./carrier config >/dev/null
	./carrier dry-run >/dev/null
	./carrier setup >/dev/null
	./carrier devices >/dev/null

clean:
	rm -f carrier
