CC      ?= gcc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra
SRCS    := $(wildcard src/*.c)
HDRS    := $(wildcard src/*.h)

ambar: $(SRCS) $(HDRS)
	$(CC) $(CFLAGS) $(SRCS) -o $@

.PHONY: test clean
test: ambar
	bash tests/run_tests.sh ./ambar

clean:
	rm -f ambar ambar.exe *.db
