CFLAGS = -std=c11 -Wall -Wextra -Wpedantic -O2
PROGRAMS = cannibals_server cannibals_cook cannibals_savage cannibals_observer
.PHONY: all clean test
all: $(PROGRAMS)
cannibals_server: server.c common.c common.h udp.h
	$(CC) $(CFLAGS) server.c common.c -o $@
cannibals_cook cannibals_savage cannibals_observer: cannibals_%: client.c common.c common.h udp.h
	$(CC) $(CFLAGS) -DROLE_$* client.c common.c -o $@
test: all
	timeout 35 bash tests/run_tests.sh
clean:
	rm -f $(PROGRAMS)
