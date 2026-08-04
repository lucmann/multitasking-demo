# Build: make
# Deps: sudo apt install libgtk-4-dev libadwaita-1-dev libepoxy-dev librsvg2-dev

CFLAGS  = $(shell pkg-config --cflags gtk4 epoxy librsvg-2.0) -O2
LDFLAGS = $(shell pkg-config --libs   gtk4 epoxy librsvg-2.0) -lm

all: multitasking-demo

multitasking-demo: multitasking-demo.c
	gcc $(CFLAGS) -o $@ $< $(LDFLAGS)

clean:
	rm -f multitasking-demo

run: multitasking-demo
	./multitasking-demo

.PHONY: all clean run
