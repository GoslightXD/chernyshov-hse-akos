#pragma once
#include <arpa/inet.h>
#include <poll.h>
#include <unistd.h>
#include <stdio.h>
#include <string.h>
#include "common.h"

enum { COOK = 0, WATCH = MAX_SAVAGES + 1, LEASE = 2000 };
enum { HELLO, PING, TAKE, FILL, LEAVE };
// Четыре слова в сетевом порядке. SERIAL — число выполненных действий роли.
enum { ID, ACTION, SERIAL, SESSION, WORDS };

static inline int udp_open(const char *ip, int port, int server) {
    struct sockaddr_in a = {.sin_family = AF_INET, .sin_port = htons(port)};
    if (inet_pton(AF_INET, ip, &a.sin_addr) != 1) {
        out("Некорректный IPv4 адрес\n");
        return -1;
    }
    int fd = socket(AF_INET, SOCK_DGRAM, 0);
    if (fd < 0) { perror("socket"); return -1; }
    struct sockaddr *addr = (struct sockaddr *)&a;
    if ((server ? bind(fd, addr, sizeof a) : connect(fd, addr, sizeof a)) < 0) {
        perror(server ? "bind" : "connect");
        close(fd);
        return -1;
    }
    return fd;
}
