#define _POSIX_C_SOURCE 200809L
#include "udp.h"
#include <stdlib.h>

#ifdef ROLE_cook
static int id = COOK;
#elif defined ROLE_observer
static int id = WATCH;
#else
static int id = -1;
#endif

static int number(const char *s, int max) {
    char *end;
    long v = strtol(s, &end, 10);
    return *end || v < 1 || v > max ? -1 : (int)v;
}

static int fd;
static unsigned session, count;
static void request(unsigned action) {
    uint32_t w[WORDS] = {htonl(id), htonl(action), htonl(count), htonl(session)};
    send(fd, w, sizeof w, 0);
}

// Таймеры не блокируют обмен во время приготовления или отдыха.
static long due;
static int active, working, done;
static void state(const char *msg) {
    unsigned n, seed;
    long lo, hi;
    int flag, pot;
    if (sscanf(msg, "STATE %u %d %d %ld %ld %u", &n, &flag, &pot, &lo, &hi, &seed) != 6 ||
        n < count || lo < 0 || hi < lo || hi > 100000) return;
    seed ^= (unsigned)id * 2654435761u + n;
    if (!active) ev("Подключение, выполнено %u, в горшке %d", n, pot);
    if (n > count || !active) {
        if (active && id) ev("Дикарь %d получил порцию №%u, осталось %d", id, n, pot);
        if (active && !id) ev("Повар закончил приготовление №%u", n);
        working = 0;
        due = now_ms() + (id && n ? rnd(&seed, lo, hi) : 0);
        count = n;
    }
    active = 1;
    if (id && flag) {
        ev("Дикарь %d завершил питание", id);
        done = 1;
    } else if (!id && flag && !working) {
        working = 1;
        due = now_ms() + rnd(&seed, lo, hi);
        ev("Повар проснулся, готовит");
    }
}

int main(int argc, char **argv) {
    const char *ip = "127.0.0.1", *log = NULL;
    int port = 5555, opt;
    while ((opt = getopt(argc, argv, "a:p:l:i:h")) != -1) {
        switch (opt) {
        case 'a': ip = optarg; break;
        case 'p': port = number(optarg, 65535); break;
        case 'l': log = optarg; break;
#ifdef ROLE_savage
        case 'i': id = number(optarg, MAX_SAVAGES); break;
#endif
        default:
            out("%s [-a IPv4] [-p порт] [-l файл] %s\n", argv[0], id < 0 ? "-i ID" : "");
            return opt != 'h';
        }
    }
    if (port < 0 || id < 0 || optind != argc) { out("Ошибка аргументов, см. -h\n"); return 1; }
    fd = udp_open(ip, port, 0);
    if (fd < 0) return 1;
    log_open(log);
    signals_install();
    time_set_base(mono_ns());
    session = ((unsigned)mono_ns() ^ (unsigned)getpid()) | 1u;
    struct pollfd sock = {fd, POLLIN, 0};
    long next = 0, deadline = 10000;
    int result = 0;
    while (!done && !g_sig) {
        long now = now_ms();
        if (now >= deadline) { ev("Нет ответа сервера или роль занята"); result = 1; break; }
        if (now >= next) {
            unsigned action = active ? PING : HELLO;
            if (active && id != WATCH && now >= due) {
                if (!id && working) action = FILL;
                if (id) {
                    if (!working) ev("Дикарь %d просит порцию", id);
                    working = 1;
                    action = TAKE;
                }
            }
            request(action);
            next = now + (id == WATCH ? 500 : 40);
        }
        if (poll(&sock, 1, (int)(next - now)) <= 0) continue;
        char msg[512];
        ssize_t size = recv(fd, msg, sizeof msg - 1, 0);
        if (size <= 0) continue;
        msg[size] = 0;
        if (!strncmp(msg, "STOP ", 5)) { ev("%s", msg); break; }
        if (!strncmp(msg, "ERROR", 5)) { ev("%s", msg); result = 1; break; }
        if (!strcmp(msg, "BUSY")) continue;
        if (!strcmp(msg, "RESET")) { active = 0; continue; }
        deadline = now_ms() + 4000;
        if (id == WATCH) { active = 1; ev("%s", msg); }
        else state(msg);
    }
    if (active) request(LEAVE);
    close(fd);
    log_close();
    return result;
}
