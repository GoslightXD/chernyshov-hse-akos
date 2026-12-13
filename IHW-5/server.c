#include "udp.h"
#include <stdarg.h>
#include <errno.h>

#define LIMIT (WATCH + 128)
typedef struct {
    struct sockaddr_in addr;
    long seen;
    unsigned session, count;
    long long ticket; // 0 — нет заявки
} Peer;
static Peer peers[LIMIT]; // повар, дикари по ID, наблюдатели
static int fd, pot, cooking, finished;
static long long total, next_ticket, event_no;
static const char *stop;

static void reply(Peer *p, const char *s) {
    sendto(fd, s, strlen(s), 0, (struct sockaddr *)&p->addr, sizeof p->addr);
}

static void event(const char *fmt, ...) {
    char body[400], line[512];
    va_list ap;
    va_start(ap, fmt);
    vsnprintf(body, sizeof body, fmt, ap);
    va_end(ap);
    snprintf(line, sizeof line, "#%lld %s", ++event_no, body);
    ev("%s", line);
    for (int i = WATCH; i < LIMIT; ++i)
        if (peers[i].session) reply(&peers[i], line);
}

static void snapshot(Peer *p) {
    char msg[256];
    snprintf(msg, sizeof msg, "Состояние #%lld: горшок %d/%d, съедено %lld, завершили %d/%d, готовка %d",
             event_no, pot, cfg.cap, total, finished, cfg.n, cooking);
    if (p) reply(p, msg);
    else ev("%s", msg);
}

static const char *role(int i) {
    return i >= WATCH ? "наблюдатель" : i ? "дикарь" : "повар";
}

static void drop_peer(int i) {
    peers[i].session = 0;
    peers[i].ticket = 0;
    event("Отключён %s %d", role(i), i);
}

static void send_state(int id) {
    Peer *p = &peers[id];
    char msg[128];
    snprintf(msg, sizeof msg, "STATE %u %d %d %ld %ld %u", p->count,
             id ? (cfg.meals && p->count == (unsigned)cfg.meals) : cooking == 2,
             pot, id ? cfg.tmin : cfg.cmin, id ? cfg.tmax : cfg.cmax, cfg.seed);
    reply(p, msg);
}

// Только сервер меняет горшок. Выбираем самую раннюю заявку.
static void serve_queue(int caller) {
    while (!stop) {
        int id = 0;
        for (int i = 1; i <= cfg.n; ++i)
            if (peers[i].ticket && (!id || peers[i].ticket < peers[id].ticket)) id = i;
        if (!id) return;
        if (!pot) {
            if (!cooking) {
                cooking = 1;
                event("Дикарь %d обнаружил пустой горшок и будит повара", id);
            }
            return;
        }
        Peer *p = &peers[id];
        p->ticket = 0;
        ++total;
        ++p->count;
        --pot;
        event("Дикарь %d получил порцию №%u, осталось %d", id, p->count, pot);
        if (cfg.meals && p->count == (unsigned)cfg.meals) {
            event("Дикарь %d завершил питание", id);
            if (++finished == cfg.n) stop = "все сыты";
        }
        if (id != caller) send_state(id);
        if (!stop && cfg.supply && total == cfg.supply) stop = "запас исчерпан";
    }
}

// Повтор с прежним номером возвращает состояние без второй выдачи.
static void handle(int id, unsigned action, unsigned serial) {
    Peer *p = &peers[id];
    if (!id && cooking == 1) {
        cooking = 2;
        event("Повар проснулся и начал приготовление");
    } else if (!id && action == FILL && serial == p->count && cooking == 2 && !pot) {
        pot = cfg.cap;
        if (cfg.supply && cfg.supply - total < pot) pot = (int)(cfg.supply - total);
        ++p->count;
        cooking = 0;
        event("Повар закончил приготовление, наполнил горшок на %d и уснул", pot);
    } else if (id && action == TAKE && serial == p->count && !p->ticket &&
               (!cfg.meals || p->count < (unsigned)cfg.meals)) {
        p->ticket = ++next_ticket;
        event("Дикарь %d пытается взять порцию, в горшке %d", id, pot);
    }
    serve_queue(id);
    send_state(id);
}

static void receive_one(void) {
    struct sockaddr_in from;
    socklen_t len = sizeof from;
    uint32_t w[WORDS];
    if (recvfrom(fd, w, sizeof w, MSG_TRUNC, (struct sockaddr *)&from, &len) != sizeof w) return;
    for (int i = 0; i < WORDS; ++i) w[i] = ntohl(w[i]);
    Peer sender = {.addr = from};
    if (!w[SESSION] || w[ACTION] > LEAVE) return;
    if (w[ID] > (unsigned)cfg.n && w[ID] != WATCH) { reply(&sender, "ERROR ID"); return; }
    int id = (int)w[ID];
    if (id == WATCH) {
        int slot = -1;
        for (; id < LIMIT; ++id) {
            if (peers[id].session == w[SESSION]) break;
            if (!peers[id].session) slot = id;
        }
        if (id == LIMIT) id = slot;
        if (id < 0) { reply(&sender, "ERROR LIMIT"); return; }
    }
    Peer *p = &peers[id];
    if (!p->session) {
        if (w[ACTION] != HELLO) { reply(&sender, "RESET"); return; }
        p->addr = from;
        p->session = w[SESSION];
        event("Подключён %s %d", role(id), id);
    }
    if (p->session != w[SESSION] || p->addr.sin_port != from.sin_port ||
        p->addr.sin_addr.s_addr != from.sin_addr.s_addr) { reply(&sender, "BUSY"); return; }
    if (w[ACTION] == LEAVE) { drop_peer(id); return; }
    p->seen = now_ms();
    if (id >= WATCH) snapshot(p);
    else handle(id, w[ACTION], w[SERIAL]);
}

int main(int argc, char **argv) {
    int result = config_init(argc, argv);
    if (result >= 0) return result;
    fd = udp_open(cfg.addr, cfg.port, 1);
    if (fd < 0) return 1;
    signals_install();
    time_set_base(mono_ns());
    log_open(cfg.log_path);
    event("UDP %s:%d, дикарей %d, вместимость %d, seed %u", cfg.addr, cfg.port, cfg.n, cfg.cap, cfg.seed);
    struct pollfd sock = {fd, POLLIN, 0};
    while (!stop && !g_sig) {
        int n = poll(&sock, 1, 100);
        if (n < 0 && errno != EINTR) { perror("poll"); stop = "ошибка сети"; result = 1; break; }
        long now = now_ms();
        for (int i = 0; i < LIMIT; ++i)
            if (peers[i].session && now - peers[i].seen >= LEASE) drop_peer(i);
        if (g_usr1) { g_usr1 = 0; snapshot(NULL); }
        if (n > 0) receive_one();
    }
    char end[256];
    snprintf(end, sizeof end, "STOP %s, съедено %lld, наполнений %u, осталось %d",
             stop ? stop : "сигнал", total, peers[0].count, pot);
    event("%s", end);
    for (int r = 0; r < 4; ++r) {
        for (int i = 0; i < LIMIT; ++i)
            if (peers[i].session) reply(&peers[i], end);
        poll(NULL, 0, 50);
    }
    close(fd);
    log_close();
    return result == 1;
}
