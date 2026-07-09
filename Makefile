CC      ?= gcc
CFLAGS  ?= -std=c11 -O2 -Wall -Wextra
ENGINE  := $(wildcard src/*.c)
HDRS    := $(wildcard src/*.h)

ambar: $(ENGINE) cli/main.c $(HDRS)
	$(CC) $(CFLAGS) $(ENGINE) cli/main.c -o $@

# GUI front-end; Windows (MinGW) only
studio: $(ENGINE) gui/main.c $(HDRS)
	windres gui/ambar.rc -O coff -o gui/ambar_res.o
	$(CC) $(CFLAGS) $(ENGINE) gui/main.c gui/ambar_res.o -o ambar-studio.exe \
		-lcomctl32 -lcomdlg32 -lgdi32 -mwindows

.PHONY: test clean
test: ambar
	bash tests/run_tests.sh ./ambar

clean:
	rm -f ambar ambar.exe ambar-studio.exe gui/ambar_res.o *.db
