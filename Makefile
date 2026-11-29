CC ?= cc
CFLAGS ?= -Wall -Wextra -std=c99
AR ?= ar

all: libterminal_control.a

libterminal_control.a: terminal_control.o
	$(AR) rcs $@ $^

terminal_control.o: terminal_control.c terminal_control.h
	$(CC) $(CFLAGS) -c terminal_control.c -o $@

tests/test_terminal_control: tests/test_terminal_control.c libterminal_control.a
	$(CC) $(CFLAGS) -I. tests/test_terminal_control.c libterminal_control.a -o $@

test: tests/test_terminal_control
	./tests/test_terminal_control

clean:
	rm -f *.o *.a tests/test_terminal_control

.PHONY: all test clean
