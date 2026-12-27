#define _POSIX_C_SOURCE 200809L
#include "server/server.h"
#include "server/banlist.h"
#include "net/cthreads.h"
#include "net/protocol.h"

#include <stdatomic.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stddef.h>
#include <time.h>
#include <sys/stat.h>

#define STEP_NS     (1000000000ull / SIM_HZ)
#define MAX_CATCHUP 5
#define LOG_MAX     8192 /* level events kept for clients that join during a level */
/* Each client's inputs wait in a jitter buffer. Its target is how many inputs stay queued
 * after a step: raised by one after a window in which the server ran out of the client's
 * inputs INPUT_SHORT times or more (the path delivers them unevenly; a run of empty steps, as
 * in a stall, counts once), lowered by one after INPUT_CALM windows without running out.
 * Running out now and then is cheap: the last input is held, which is usually right (a
 * direction is held for many steps), and the late input is used a step later.
 * Only a standing queue is trimmed (the least left over in a window beyond the target and one
 * more: trimming to the exact target would make a steady path run out after every trim), one
 * input per step, preferring inputs identical to the next one, so bunched arrivals are kept
 * and a turn or shot is lost only when there is no repeat to drop instead. A queue far beyond
 * the target (after a stall) holds stale inputs: it is cut at once, again dropping repeats first
 * (after a stall they are mostly the same held direction, so nothing is lost). Tuned on the
 * lag scenarios (tests/test_lag.c) over several seeds; see PLAN.md, phase 11. */
#define INPUT_QUEUE      32 /* inputs received ahead of the steps that use them */
#define INPUT_TARGET_MAX 8  /* 133 ms */
#define INPUT_WINDOW     60 /* steps over which the standing queue is measured */
#define INPUT_SHORT      2  /* times run out in a window that raise the target */
#define INPUT_CALM       5  /* windows without running out before the target comes down */
#define INPUT_STALE      4  /* inputs beyond the target that are cut at once */
#define SENT_KEEP        32 /* snapshots kept per client as bases for the next ones (~0.5 s) */
#define EVENT_KEEP       4096 /* recent events, numbered, for the snapshots that carry them; a
                                 client further behind gets the level again (a resync) */

typedef struct Client {
    bool used;
    bool welcomed;
    int host, peer;
    uint32_t addr; /* IPv4, host byte order; 0 over the loopback */
    int n;                          /* local players */
    uint8_t slots[NET_MAX_LOCAL];   /* their player indices */
    uint8_t input[NET_MAX_LOCAL];   /* the input of the current step */
    uint8_t idle_input[NET_MAX_LOCAL]; /* kick_idle_s: the input that has not changed */
    uint32_t idle;                  /* steps of play it has been unchanged */
    uint32_t seq;                   /* its seq: acknowledged in snapshots */
    uint8_t queue[INPUT_QUEUE][NET_MAX_LOCAL];
    uint32_t queue_seq[INPUT_QUEUE];
    int queue_head, queue_count;
    uint32_t last_queued;           /* newest seq received */
    int target;                     /* the jitter buffer (see INPUT_TARGET_MAX) */
    int window_steps, window_min, window_short, calm, to_drop;
    bool short_now;                 /* the last step found no input */
    bool is_host;                   /* the game host (see Roster) */
    ServerClientStats stats;
    uint32_t snapshot_ack;          /* the newest snapshot the client has received */
    uint32_t event_ack;             /* the last event it applied */
    View sent[SENT_KEEP];           /* the snapshots sent to it, by frame % SENT_KEEP */
} Client;

struct Server {
    ServerConfig cfg;
    NetHost *hosts[SERVER_MAX_HOSTS];
    int host_count;
    Client clients[SERVER_MAX_CLIENTS];
    Roster roster;

    Game game;
    bool playing;   /* a game is in progress (at least one client) */
    bool paused;
    bool won;       /* co-op: the last level is complete (cfg.win_screen) */
    int level_no;
    uint32_t games; /* games started, varies the seed */
    BanList bans;   /* cfg.ban_file */
    time_t ban_mtime;
    long long ban_size;
    bool ban_read;  /* bans holds the file as it was at ban_mtime, ban_size */
    uint64_t ban_check_ns;
    uint64_t now_ns;           /* of this server_update */
    struct {                   /* refusals logged once a minute an address, so one cannot flood the log */
        uint32_t addr;
        uint64_t logged_ns;
        int unlogged;
    } refused[8];
    uint32_t waited; /* steps the game has waited for the host's confirmation (auto_continue_s) */
    uint32_t frame;
    uint64_t next_ns;

    ViewLevel level; /* the level as it started */
    GameEvent log[LOG_MAX];
    int log_count;
    GameEvent events[EVENT_KEEP];   /* by sequence number % EVENT_KEEP */
    uint32_t event_seq;             /* the last event's number */
    uint16_t level_id;              /* LevelSync.level_id of the current level */
    uint32_t remote_period;         /* frame / NET_SNAPSHOT_EVERY of the last snapshots to remote clients */

    View view;
    uint8_t buf[NET_PACKET_MAX];

    Discovery *discovery;

    thrd_t thread;
    atomic_bool stop;
    bool thread_running;
};

uint64_t server_clock_ns(void)
{
    struct timespec ts;
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000000000ull + (uint64_t)ts.tv_nsec;
}

Server *server_create(const ServerConfig *cfg)
{
    Server *s = calloc(1, sizeof *s);
    if (!s) return NULL;
    s->cfg = *cfg;
    if (s->cfg.first_level < 1) s->cfg.first_level = 1;
    if (s->cfg.last_level < s->cfg.first_level) s->cfg.last_level = s->cfg.first_level;
    if (s->cfg.discoverable) {
        char err[128];
        s->discovery = discovery_responder(err, sizeof err);
        if (!s->discovery) fprintf(stderr, "server: LAN discovery off: %s\n", err);
    }
    return s;
}

void server_destroy(Server *s)
{
    if (!s) return;
    server_thread_stop(s);
    for (int i = 0; i < s->host_count; i++) net_destroy(s->hosts[i]);
    discovery_close(s->discovery);
    free(s);
}

bool server_add_host(Server *s, NetHost *h)
{
    if (s->host_count >= SERVER_MAX_HOSTS) return false;
    s->hosts[s->host_count++] = h;
    return true;
}

void server_info(const Server *s, ServerInfo *info)
{
    memset(info, 0, sizeof *info);
    snprintf(info->name, sizeof info->name, "%s", s->cfg.name[0] ? s->cfg.name : "CAPMAN SERVER");
    info->port = s->cfg.port;
    info->mode = (uint8_t)s->cfg.opt.mode;
    for (int i = 0; i < SIM_MAX_PLAYERS; i++) info->players += s->roster.present[i];
    info->max_players = SIM_MAX_PLAYERS;
    if (s->playing) memcpy(info->level, s->level.name, sizeof info->level);
    info->level[sizeof info->level - 1] = 0;
}

/* ---- sending ------------------------------------------------------------------------ */

static void send_to(Server *s, const Client *c, bool reliable, size_t len)
{
    if (len) net_send(s->hosts[c->host], c->peer, reliable, s->buf, len);
}

static void broadcast(Server *s, bool reliable, size_t len)
{
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++)
        if (s->clients[i].used && s->clients[i].welcomed) send_to(s, &s->clients[i], reliable, len);
}

static int client_count(const Server *s)
{
    int n = 0;
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) n += s->clients[i].used && s->clients[i].welcomed;
    return n;
}

/* Send the step's events and keep the level events. */
static void flush_events(Server *s)
{
    Game *g = &s->game;
    if (g->event_count == 0) return;
    for (int i = 0; i < g->event_count && s->log_count < LOG_MAX; i++)
        if (event_is_level_event(&g->events[i])) s->log[s->log_count++] = g->events[i];
    for (int i = 0; i < g->event_count; i++) s->events[++s->event_seq % EVENT_KEEP] = g->events[i];
    game_clear_events(g); /* they go out with the snapshots */
}

/* The level, to one client (with replay events to follow) or to all. Events up to now are
 * covered by it: the snapshots carry the later ones. */
static void send_level(Server *s, Client *c, uint32_t replay)
{
    LevelSync sync = { s->level_id, s->event_seq, replay };
    size_t len = msg_level(s->buf, sizeof s->buf, &s->level, &sync);
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) {
        Client *t = &s->clients[i];
        if (!t->used || !t->welcomed || (c && t != c)) continue;
        /* a new level: the old one's events it has not confirmed go first, reliably (it skips
         * the ones a snapshot already brought) */
        uint32_t behind = s->event_seq - t->event_ack;
        if (!c && t->event_ack && behind > 0 && behind < EVENT_KEEP) {
            static GameEvent tail[1024];
            for (uint32_t first = t->event_ack + 1; first != s->event_seq + 1;) {
                int n = 0;
                while (n < 1024 && first + (uint32_t)n != s->event_seq + 1) {
                    tail[n] = s->events[(first + (uint32_t)n) % EVENT_KEEP];
                    n++;
                }
                send_to(s, t, true, msg_events(s->buf, sizeof s->buf, false, first, n, tail));
                first += (uint32_t)n;
            }
            len = msg_level(s->buf, sizeof s->buf, &s->level, &sync);
        }
        if ((int32_t)(s->event_seq - t->event_ack) > 0) t->event_ack = s->event_seq;
        send_to(s, t, true, len);
    }
}

/* A joining client: the level as it started, then everything that has happened to it. */
static void send_level_state(Server *s, Client *c)
{
    send_level(s, c, (uint32_t)s->log_count);
    for (int i = 0; i < s->log_count;) {
        int n = s->log_count - i < 4096 ? s->log_count - i : 4096;
        send_to(s, c, true, msg_events(s->buf, sizeof s->buf, true, 0, n, &s->log[i]));
        i += n;
    }
}

static void send_roster(Server *s)
{
    Roster *r = &s->roster;
    r->host = NOBODY_SLOT;
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++)
        if (s->clients[i].used && s->clients[i].welcomed && s->clients[i].is_host) r->host = s->clients[i].slots[0];
    r->started = s->playing;
    r->mode = (uint8_t)s->cfg.opt.mode;
    broadcast(s, true, msg_roster(s->buf, sizeof s->buf, r));
}

/* The first client is the host; when the host leaves, the client that has been there longest
 * takes over (clients are kept in joining order of their slots in clients[]). */
static void pick_host(Server *s)
{
    Client *first = NULL;
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) {
        Client *c = &s->clients[i];
        if (!c->used || !c->welcomed) continue;
        if (c->is_host) return;
        if (!first || c->slots[0] < first->slots[0]) first = c;
    }
    if (first) first->is_host = true;
}

static void send_snapshots(Server *s)
{
    View *v = &s->view;
    view_from_game(v, &s->game);
    v->frame = s->frame;
    v->level_id = s->level_id;
    v->flags = (uint8_t)((s->paused ? VIEW_PAUSED : 0) | (s->won ? VIEW_WON : 0));
    static GameEvent ev[NET_SNAPSHOT_EVENTS];
    /* remote clients all get one when a new period of NET_SNAPSHOT_EVERY steps has begun (the
     * same frames for all, even when an update takes several steps) */
    bool remote = s->frame / NET_SNAPSHOT_EVERY != s->remote_period;
    s->remote_period = s->frame / NET_SNAPSHOT_EVERY;
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) {
        Client *c = &s->clients[i];
        if (!c->used || !c->welcomed) continue;
        if (!remote && !s->hosts[c->host]->local) continue;
        /* the client's own snapshot: its input acknowledged, and the motion of its own players
         * only (for its prediction; the others are drawn from the sprites) */
        View *cv = &c->sent[s->frame % SENT_KEEP];
        memcpy(cv, v, offsetof(View, sprites) + (size_t)v->sprite_count * sizeof v->sprites[0]);
        cv->ack_seq = c->seq;
        for (int p = 0; p < SIM_MAX_PLAYERS; p++) {
            bool own = false;
            for (int k = 0; k < c->n; k++) own |= c->slots[k] == p;
            if (!own) memset(&cv->players[p].motion, 0, sizeof cv->players[p].motion);
        }
        /* encoded against the newest snapshot it has, if still kept */
        const View *base = NULL;
        if (c->snapshot_ack && s->frame - c->snapshot_ack < SENT_KEEP &&
            c->sent[c->snapshot_ack % SENT_KEEP].frame == c->snapshot_ack)
            base = &c->sent[c->snapshot_ack % SENT_KEEP];
        /* the events it has not confirmed, oldest first; one too far behind gets the level again */
        if (s->event_seq - c->event_ack >= EVENT_KEEP) send_level_state(s, c);
        SnapshotEvents se = { c->event_ack + 1, 0, ev };
        while (se.n < NET_SNAPSHOT_EVENTS && c->event_ack + (uint32_t)se.n != s->event_seq) {
            ev[se.n] = s->events[(se.first_seq + (uint32_t)se.n) % EVENT_KEEP];
            se.n++;
        }
        send_to(s, c, false, msg_snapshot(s->buf, sizeof s->buf, cv, base, &se));
    }
}

/* ---- game flow ---------------------------------------------------------------------- */

static bool start_level(Server *s, int no)
{
    char path[1100], err[256];
    LevelData lv;
    if (no == 0) snprintf(path, sizeof path, "%s", s->cfg.custom_level);
    else snprintf(path, sizeof path, "%s/level%02d.txt", s->cfg.levels_dir, no);
    if (level_load_file(&lv, path, err, sizeof err)) {
        fprintf(stderr, "server: %s\n", err);
        return false;
    }
    flush_events(s);
    s->level_no = no;
    s->won = false;
    s->log_count = 0;
    game_start_level(&s->game, &lv);
    view_level_from_game(&s->level, &s->game, no);
    s->level_id++;
    if (s->cfg.log) printf("level %d: %s\n", no, s->level.name);
    send_level(s, NULL, 0);
    flush_events(s);
    return true;
}

/* StartGameObjects 0x409f70: networked games pick a random level. */
static void start_next_level(Server *s, bool first)
{
    Game *g = &s->game;
    int no;
    if (s->cfg.custom_level[0]) no = 0;
    else if (g->opt.mode == MODE_COOP) no = first ? s->cfg.first_level : s->level_no + 1;
    else no = game_rand_range(g, 1, s->cfg.last_level);
    if (!start_level(s, no) && no != s->cfg.first_level) start_level(s, s->cfg.first_level);
}

static void new_game(Server *s)
{
    game_init(&s->game, &s->cfg.opt, s->cfg.seed + s->games++);
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) {
        const Client *c = &s->clients[i];
        if (c->used && c->welcomed)
            for (int k = 0; k < c->n; k++) game_add_player(&s->game, c->slots[k]);
    }
    s->playing = true;
    s->paused = false;
    s->waited = 0;
    if (s->cfg.log) printf("game started\n");
    start_next_level(s, true);
    send_roster(s);
}

static void confirm(Server *s)
{
    Game *g = &s->game;
    if (!s->playing || s->paused) return;
    switch (g->phase) {
    case PHASE_READY: game_begin(g); break;
    case PHASE_LEVEL_COMPLETE:
        if (g->opt.mode != MODE_COOP || s->level_no < s->cfg.last_level) start_next_level(s, false);
        else if (s->cfg.win_screen && !s->won) s->won = true; /* ChangeLevel 0x40a2e0 */
        else new_game(s);
        break;
    case PHASE_GAME_OVER: new_game(s); break;
    default: break;
    }
}

/* ---- clients ------------------------------------------------------------------------ */

static const char *addr_text(uint32_t a)
{
    static char buf[16];
    snprintf(buf, sizeof buf, "%u.%u.%u.%u", a >> 24, a >> 16 & 255, a >> 8 & 255, a & 255);
    return buf;
}

static void drop_client(Server *s, Client *c);
static void reject(Server *s, int host, int peer, const char *reason);

/* cfg.ban_file: read it when it has changed (checked every BAN_CHECK_NS), then remove anyone
 * in the game whose address it now holds. A file that cannot be read keeps the last list. */
#define BAN_CHECK_NS 2000000000ull
static void check_bans(Server *s, uint64_t now_ns)
{
    if (!s->cfg.ban_file[0]) return;
    if (s->ban_read && now_ns - s->ban_check_ns < BAN_CHECK_NS) return;
    s->ban_check_ns = now_ns;
    struct stat st;
    if (stat(s->cfg.ban_file, &st) != 0) {
        if (!s->ban_read) fprintf(stderr, "server: cannot read the ban list %s\n", s->cfg.ban_file);
        s->ban_read = true; /* report once; keep checking for the file */
        return;
    }
    if (s->ban_read && st.st_mtime == s->ban_mtime && (long long)st.st_size == s->ban_size) return;
    BanList *b = malloc(sizeof *b);
    if (!b) return;
    if (banlist_load(b, s->cfg.ban_file, stderr)) {
        s->bans = *b;
        if (s->cfg.log) printf("ban list: %d entr%s from %s\n", b->count, b->count == 1 ? "y" : "ies", s->cfg.ban_file);
    }
    free(b);
    s->ban_mtime = st.st_mtime;
    s->ban_size = (long long)st.st_size;
    s->ban_read = true;
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) {
        Client *c = &s->clients[i];
        if (!c->used || !banlist_has(&s->bans, c->addr)) continue;
        if (s->cfg.log) printf("removed a banned address: %s\n", addr_text(c->addr));
        reject(s, c->host, c->peer, "Banned from this server");
        drop_client(s, c);
    }
}

#define REFUSED_LOG_NS 60000000000ull
static void log_refused(Server *s, uint32_t addr, const char *why)
{
    int slot = 0; /* this address's, or the one logged longest ago */
    for (int i = 0; i < 8; i++) {
        if (s->refused[i].addr == addr) {
            slot = i;
            break;
        }
        if (s->refused[i].logged_ns < s->refused[slot].logged_ns) slot = i;
    }
    if (s->refused[slot].addr == addr && s->now_ns - s->refused[slot].logged_ns < REFUSED_LOG_NS) {
        s->refused[slot].unlogged++;
        return;
    }
    if (s->refused[slot].addr == addr && s->refused[slot].unlogged > 0)
        printf("refused %s: %s (and %d more times in the last minute)\n", why, addr_text(addr),
               s->refused[slot].unlogged);
    else printf("refused %s: %s\n", why, addr_text(addr));
    s->refused[slot].addr = addr;
    s->refused[slot].logged_ns = s->now_ns;
    s->refused[slot].unlogged = 0;
}

/* Compares the whole length, however early they differ, so the time taken tells nothing. */
static bool same_password(const char *a, const char *b)
{
    unsigned char diff = 0;
    bool end_a = false, end_b = false;
    for (int i = 0; i < NET_PASSWORD_MAX; i++) {
        unsigned char ca = end_a ? 0 : (unsigned char)a[i], cb = end_b ? 0 : (unsigned char)b[i];
        end_a |= ca == 0;
        end_b |= cb == 0;
        diff |= (unsigned char)(ca ^ cb);
    }
    return diff == 0;
}

static Client *find_client(Server *s, int host, int peer)
{
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++)
        if (s->clients[i].used && s->clients[i].host == host && s->clients[i].peer == peer) return &s->clients[i];
    return NULL;
}

static void reject(Server *s, int host, int peer, const char *reason)
{
    size_t len = msg_reject(s->buf, sizeof s->buf, reason);
    net_send(s->hosts[host], peer, true, s->buf, len);
    net_disconnect(s->hosts[host], peer);
}

static void handle_hello(Server *s, Client *c, Reader *r)
{
    int version = 0, n;
    char names[NET_MAX_LOCAL][NET_NAME_MAX], password[NET_PASSWORD_MAX] = { 0 };
    bool good = read_hello(r, &version, &n, names, password);
    if (c->welcomed) return;
    if (version != PROTOCOL_VERSION) { /* before the rest: an older hello does not parse */
        reject(s, c->host, c->peer, "protocol version mismatch");
        c->used = false;
        return;
    }
    if (!good) return;
    if (s->cfg.password[0] && !same_password(s->cfg.password, password)) {
        if (s->cfg.log) log_refused(s, c->addr, password[0] ? "a wrong password" : "no password");
        reject(s, c->host, c->peer, password[0] ? "Wrong password" : "This game needs a password");
        c->used = false;
        return;
    }
    int got = 0;
    for (int slot = 0; slot < SIM_MAX_PLAYERS && got < n; slot++)
        if (!s->roster.present[slot]) c->slots[got++] = (uint8_t)slot;
    if (got < n) {
        reject(s, c->host, c->peer, "server full");
        c->used = false;
        return;
    }
    c->n = n;
    c->welcomed = true;
    memset(c->input, 0, sizeof c->input);
    for (int k = 0; k < n; k++) {
        s->roster.present[c->slots[k]] = true;
        memcpy(s->roster.names[c->slots[k]], names[k], NET_NAME_MAX);
    }
    if (s->cfg.log)
        for (int k = 0; k < n; k++) /* the address, for --ban */
            printf("player %d joined: %s%s%s%s\n", c->slots[k] + 1, names[k], c->addr ? " (" : "",
                   c->addr ? addr_text(c->addr) : "", c->addr ? ")" : "");
    send_to(s, c, true, msg_welcome(s->buf, sizeof s->buf, n, c->slots));
    pick_host(s);
    send_roster(s);
    if (!s->playing) {
        if (!s->cfg.lobby) new_game(s); /* otherwise the host starts it (C_START) */
        return;
    }
    s->paused = false; /* only a lone client may pause */
    for (int k = 0; k < n; k++) game_add_player(&s->game, c->slots[k]);
    send_level_state(s, c);
    flush_events(s);
}

static void drop_client(Server *s, Client *c)
{
    if (c->welcomed) {
        for (int k = 0; k < c->n; k++) {
            if (s->cfg.log) printf("player %d left: %s\n", c->slots[k] + 1, s->roster.names[c->slots[k]]);
            s->roster.present[c->slots[k]] = false;
            s->roster.names[c->slots[k]][0] = 0;
            if (s->playing) game_remove_player(&s->game, c->slots[k]);
        }
    }
    memset(c, 0, sizeof *c);
    if (client_count(s) == 0) {
        if (s->cfg.log && s->playing) printf("game stopped: no players\n");
        s->playing = false;
        s->paused = false;
    } else {
        pick_host(s);
        send_roster(s);
        flush_events(s);
    }
}

static uint8_t *queued(Client *c, int i) { return c->queue[(c->queue_head + i) % INPUT_QUEUE]; }

static bool same_input(Client *c, int i, int j) { return memcmp(queued(c, i), queued(c, j), sizeof c->input) == 0; }

/* Remove the i-th queued input (0 = the oldest), counting whether a different input was lost. */
static void drop_input(Client *c, int i)
{
    c->stats.skipped++;
    const uint8_t *next = i + 1 < c->queue_count ? queued(c, i + 1) : NULL;
    if (next ? memcmp(queued(c, i), next, sizeof c->input) != 0 : memcmp(queued(c, i), c->input, sizeof c->input) != 0)
        c->stats.skipped_changes++;
    for (int k = i; k > 0; k--) { /* close the gap from the older side */
        memcpy(queued(c, k), queued(c, k - 1), sizeof c->input);
        c->queue_seq[(c->queue_head + k) % INPUT_QUEUE] = c->queue_seq[(c->queue_head + k - 1) % INPUT_QUEUE];
    }
    c->queue_head = (c->queue_head + 1) % INPUT_QUEUE;
    c->queue_count--;
}

/* The input best dropped: the oldest one identical to the next (nothing is lost), else the oldest. */
static int input_to_drop(Client *c)
{
    for (int i = 0; i + 1 < c->queue_count; i++)
        if (same_input(c, i, i + 1)) return i;
    return 0;
}

static void handle_packet(Server *s, Client *c, const uint8_t *data, size_t len)
{
    if (len == 0) return;
    Reader r = reader(data + 1, len - 1);
    if (data[0] == C_HELLO) {
        handle_hello(s, c, &r);
        return;
    }
    if (!c->welcomed) return;
    switch (data[0]) {
    case C_INPUT: {
        uint32_t seq, snapshot, events;
        int n, count;
        uint8_t in[NET_INPUT_MAX][NET_MAX_LOCAL];
        if (!read_input(&r, &seq, &snapshot, &events, &n, &count, in)) break;
        if ((int32_t)(events - c->event_ack) > 0 && (int32_t)(s->event_seq - events) >= 0) c->event_ack = events;
        if (snapshot && (int32_t)(snapshot - c->snapshot_ack) > 0 && (int32_t)(s->frame - snapshot) >= 0)
            c->snapshot_ack = snapshot;
        for (int i = 0; i < count; i++) {
            uint32_t sq = seq - (uint32_t)(count - 1 - i);
            if ((int32_t)(sq - c->last_queued) <= 0) continue; /* had it already */
            if (c->last_queued && sq - c->last_queued > 1) c->stats.missing += sq - c->last_queued - 1;
            if (c->queue_count == INPUT_QUEUE) drop_input(c, 0);
            int slot = (c->queue_head + c->queue_count++) % INPUT_QUEUE;
            memset(c->queue[slot], 0, sizeof c->queue[slot]);
            for (int k = 0; k < n && k < c->n; k++) c->queue[slot][k] = in[i][k];
            c->queue_seq[slot] = sq;
            c->last_queued = sq;
            if ((uint32_t)c->queue_count > c->stats.max_queue) c->stats.max_queue = (uint32_t)c->queue_count;
        }
        break;
    }
    case C_CONFIRM: /* only the host moves the game on, as in the original */
        if (c->is_host) confirm(s);
        break;
    case C_START:
        if (c->is_host && !s->playing) new_game(s);
        break;
    case C_PAUSE: {
        bool on;
        if (!read_pause(&r, &on) || client_count(s) != 1 || !s->playing) break;
        if (s->paused && !on) game_restart_timer(&s->game);
        s->paused = on;
        break;
    }
    default: break;
    }
}

static void poll_network(Server *s)
{
    for (int h = 0; h < s->host_count; h++) {
        NetEvent ev;
        while (net_poll(s->hosts[h], &ev)) {
            Client *c = find_client(s, h, ev.peer);
            switch (ev.type) {
            case NET_CONNECT:
                if (c) break;
                for (int i = 0; i < SERVER_MAX_CLIENTS && !c; i++)
                    if (!s->clients[i].used) c = &s->clients[i];
                if (banlist_has(&s->bans, ev.addr)) {
                    if (s->cfg.log) log_refused(s, ev.addr, "a banned address");
                    reject(s, h, ev.peer, "Banned from this server");
                    break;
                }
                if (!c) {
                    reject(s, h, ev.peer, "server full");
                    break;
                }
                memset(c, 0, sizeof *c);
                c->used = true;
                c->host = h;
                c->peer = ev.peer;
                c->addr = ev.addr;
                break;
            case NET_RECEIVE:
                if (c) handle_packet(s, c, ev.data, ev.len);
                break;
            case NET_DISCONNECT:
                if (c) drop_client(s, c);
                break;
            default: break;
            }
        }
    }
}

void server_next_level(Server *s)
{
    if (s->playing) start_next_level(s, false);
}

bool server_client_stats(const Server *s, int player, ServerClientStats *out)
{
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) {
        const Client *c = &s->clients[i];
        if (c->used && c->welcomed && c->n > 0 && c->slots[0] == player) {
            *out = c->stats;
            return true;
        }
    }
    return false;
}

/* ---- stepping ----------------------------------------------------------------------- */

/* One queued input per step; with none queued the last one is held. See INPUT_QUEUE for the
 * jitter buffer. */
static void next_input(Client *c)
{
    bool was_short = c->short_now;
    c->short_now = c->queue_count == 0;
    if (c->short_now) {
        c->stats.starved++;
        if (!was_short) c->window_short++;
        c->window_min = 0;
        c->to_drop = 0;
    }
    if (++c->window_steps >= INPUT_WINDOW) {
        if (c->window_min > c->target + 1) c->to_drop = c->window_min - c->target - 1;
        if (c->window_short >= INPUT_SHORT && c->target < INPUT_TARGET_MAX) c->target++;
        c->calm = c->window_short ? 0 : c->calm + 1;
        if (c->calm >= INPUT_CALM && c->target > 0) {
            c->target--;
            c->calm = 0;
        }
        c->window_steps = 0;
        c->window_short = 0;
        c->window_min = INPUT_QUEUE;
    }
    if (c->short_now) return;
    memcpy(c->input, c->queue[c->queue_head], sizeof c->input);
    c->seq = c->queue_seq[c->queue_head];
    c->queue_head = (c->queue_head + 1) % INPUT_QUEUE;
    c->queue_count--;
    c->stats.used++;
    if (c->queue_count < c->window_min) c->window_min = c->queue_count;
    while (c->queue_count > c->target + INPUT_STALE) drop_input(c, input_to_drop(c)); /* stale: catch up */
    if (c->to_drop > 0 && c->queue_count > c->target + 1) { /* a standing queue: trim one */
        drop_input(c, input_to_drop(c));
        c->to_drop--;
    }
}

/* kick_idle_s: a client whose input has not changed for that long during play is removed,
 * told why (S_REJECT), so that one who walked away does not stay a target or, as the host,
 * hold the game up. Only steps of play count: not panels, not pauses. */
static void kick_idle(Server *s)
{
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) {
        Client *c = &s->clients[i];
        if (!c->used || !c->welcomed) continue;
        if (memcmp(c->input, c->idle_input, sizeof c->input) != 0) {
            memcpy(c->idle_input, c->input, sizeof c->input);
            c->idle = 0;
            continue;
        }
        if (++c->idle < (uint32_t)s->cfg.kick_idle_s * SIM_HZ) continue;
        if (s->cfg.log)
            for (int k = 0; k < c->n; k++)
                printf("player %d removed: idle for %d s\n", c->slots[k] + 1, s->cfg.kick_idle_s);
        reject(s, c->host, c->peer, "Idle for too long");
        drop_client(s, c);
    }
}

static void step(Server *s)
{
    Game *g = &s->game;
    uint8_t input[SIM_MAX_PLAYERS] = { 0 };
    for (int i = 0; i < SERVER_MAX_CLIENTS; i++) {
        Client *c = &s->clients[i];
        if (!c->used || !c->welcomed) continue;
        next_input(c);
        for (int k = 0; k < c->n; k++) input[c->slots[k]] = c->input[k];
    }
    s->frame++;
    if (s->paused) return;
    /* "get ready" waits for the host's Enter (or Esc): FUN_00413b10 closes panel 0x12 on no
     * other key, and the game is frozen behind it */
    game_step(g, input);
    flush_events(s);
    if (s->cfg.kick_idle_s > 0 && g->phase == PHASE_PLAYING) kick_idle(s);
    /* auto_continue_s: a host who does not move the game on is not waited for forever (time
     * paused does not count, as the return above skips it) */
    bool waiting = g->phase == PHASE_READY || g->phase == PHASE_LEVEL_COMPLETE || g->phase == PHASE_GAME_OVER;
    s->waited = waiting ? s->waited + 1 : 0;
    if (waiting && s->cfg.auto_continue_s > 0 && s->waited >= (uint32_t)s->cfg.auto_continue_s * SIM_HZ) {
        if (s->cfg.log) printf("continuing without the host\n");
        s->waited = 0;
        confirm(s);
    }
}

uint64_t server_update(Server *s, uint64_t now_ns)
{
    s->now_ns = now_ns;
    check_bans(s, now_ns);
    poll_network(s);
    if (s->discovery) {
        ServerInfo info;
        server_info(s, &info);
        discovery_respond(s->discovery, &info);
    }
    if (s->next_ns == 0) s->next_ns = now_ns;
    if ((int64_t)(now_ns - s->next_ns) > (int64_t)(MAX_CATCHUP * STEP_NS)) /* fell behind: drop steps */
        s->next_ns = now_ns - (MAX_CATCHUP - 1) * STEP_NS;
    bool stepped = false;
    while ((int64_t)(now_ns - s->next_ns) >= 0) {
        if (s->playing) step(s);
        s->next_ns += STEP_NS;
        stepped = true;
    }
    if (stepped && s->playing) send_snapshots(s);
    for (int h = 0; h < s->host_count; h++) net_flush(s->hosts[h]);
    return s->next_ns;
}

/* ---- thread ------------------------------------------------------------------------- */

static int thread_main(void *arg)
{
    Server *s = arg;
    while (!atomic_load(&s->stop)) {
        uint64_t now = server_clock_ns();
        uint64_t next = server_update(s, now);
        now = server_clock_ns();
        if ((int64_t)(next - now) > 0) {
            uint64_t wait = next - now;
            struct timespec ts = { (time_t)(wait / 1000000000ull), (long)(wait % 1000000000ull) };
            thrd_sleep(&ts, NULL);
        }
    }
    return 0;
}

bool server_thread_start(Server *s)
{
    if (s->thread_running) return true;
    atomic_store(&s->stop, false);
    if (thrd_create(&s->thread, thread_main, s) != thrd_success) return false;
    s->thread_running = true;
    return true;
}

void server_thread_stop(Server *s)
{
    if (!s->thread_running) return;
    atomic_store(&s->stop, true);
    thrd_join(s->thread, NULL);
    s->thread_running = false;
}
