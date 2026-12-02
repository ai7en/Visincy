# Host (PC) unit tests for the platform-independent core. No VitaSDK needed.
CC ?= gcc
CFLAGS ?= -std=gnu11 -Wall -Wextra -g -fsanitize=address,undefined

test: test_core
	./test_core $${TMPDIR:-/tmp}/visincy_test

test_core: test_core.c mock_backend.c ../src/core/*.c
	$(CC) $(CFLAGS) -o $@ $^

clean:
	rm -f test_core
