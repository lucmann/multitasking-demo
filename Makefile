# Build: make
# Deps: sudo apt install libgtk-4-dev libepoxy-dev
CFLAGS  = $(shell pkg-config --cflags gtk4 epoxy) -O2
LDFLAGS = $(shell pkg-config --libs   gtk4 epoxy) -lGL -lm

all: multitasking-demo

multitasking-demo: multitasking-demo.c
	gcc $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f multitasking-demo

run: multitasking-demo
	./multitasking-demo

.PHONY: all clean run
