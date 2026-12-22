#include "net/client.h"

#include <stdio.h>

#define STEP_NS (1000000000.0 / SIM_HZ)
#define MAX_LERP 24 /* px; a sprite that moved further (wrap-around, respawn) jumps */

static uint8_t g_buf[NET_PACKET_MAX];
static GameEvent g_events[4096];

void netclient_init(NetClient *c, NetHost *host, int n, const char *const names[])
{
    memset(c, 0, sizeof *c);
    c->host = host;
    c->state = NC_CONNECTING;
    c->n = n < 1 ? 1 : n > NET_MAX_LOCAL ? NET_MAX_LOCAL : n;
    for (int i = 0; i < c->n; i++) snprintf(c->names[i], NET_NAME_MAX, "%s", names[i]);
    c->latest = -1;
}

void netclient_close(NetClient *c)
{
    if (c->host) {
        if (c->state == NC_JOINED || c->state == NC_CONNECTING) net_disconnect(c->host, 0);
        net_destroy(c->host);
    }
    c->host = NULL;
    if (c->state == NC_JOINED || c->state == NC_CONNECTING) c->state = NC_CLOSED;
}

static void send_msg(NetClient *c, bool reliable, size_t len)
{
    if (len && c->host && c->state == NC_JOINED) net_send(c->host, 0, reliable, g_buf, len);
}

static void got_snapshot(NetClient *c, Reader *r, uint64_t now_ns)
{
    int slot = (c->latest + 1) % NC_HISTORY;
    View *v = &c->history[slot];
    if (!read_snapshot(r, v)) return;
    if (c->latest >= 0 && (int32_t)(v->frame - c->history[c->latest].frame) <= 0) return; /* late */
    double sample = v->frame * STEP_NS - (double)now_ns;
    if (c->count == 0 || sample > c->offset_ns) c->offset_ns = sample;
    else c->offset_ns += (sample - c->offset_ns) * 0.02;
    c->arrival[slot] = now_ns;
    c->latest = slot;
    if (c->count < NC_HISTORY) c->count++;
}

static void handle(NetClient *c, const NetClientHandlers *h, void *ud, const uint8_t *data, size_t len,
                   uint64_t now_ns)
{
    if (len == 0) return;
    Reader r = reader(data + 1, len - 1);
    switch (data[0]) {
    case S_WELCOME: {
        int version, n;
        uint8_t slots[NET_MAX_LOCAL];
        if (c->state != NC_CONNECTING || !read_welcome(&r, &version, &n, slots) || n != c->n) break;
        memcpy(c->slots, slots, sizeof slots);
        c->state = NC_JOINED;
        break;
    }
    case S_REJECT:
        read_reject(&r, c->reject_reason, sizeof c->reject_reason);
        c->state = NC_REJECTED;
        break;
    case S_ROSTER: {
        Roster ro;
        if (read_roster(&r, &ro)) c->roster = ro;
        break;
    }
    case S_LEVEL:
        if (!read_level(&r, &c->level)) break;
        c->have_level = true;
        if (h && h->level) h->level(ud, &c->level);
        break;
    case S_EVENTS: {
        bool replay;
        int n;
        if (!c->have_level || !read_events(&r, &replay, &n, g_events, (int)(sizeof g_events / sizeof *g_events)))
            break;
        if (h && h->events) h->events(ud, g_events, n, replay);
        break;
    }
    case S_SNAPSHOT:
        if (c->state == NC_JOINED) got_snapshot(c, &r, now_ns);
        break;
    default: break;
    }
}

void netclient_poll(NetClient *c, const NetClientHandlers *h, void *ud, uint64_t now_ns)
{
    if (!c->host) return;
    NetEvent ev;
    while (c->host && net_poll(c->host, &ev)) {
        switch (ev.type) {
        case NET_CONNECT: {
            const char *names[NET_MAX_LOCAL];
            for (int i = 0; i < c->n; i++) names[i] = c->names[i];
            size_t len = msg_hello(g_buf, sizeof g_buf, c->n, names);
            net_send(c->host, 0, true, g_buf, len);
            break;
        }
        case NET_RECEIVE: handle(c, h, ud, ev.data, ev.len, now_ns); break;
        case NET_DISCONNECT:
            if (c->state != NC_REJECTED) c->state = NC_CLOSED;
            break;
        default: break;
        }
        if (c->state == NC_REJECTED || c->state == NC_CLOSED) {
            net_destroy(c->host);
            c->host = NULL;
        }
    }
}

void netclient_send_input(NetClient *c, const uint8_t input[])
{
    send_msg(c, false, msg_input(g_buf, sizeof g_buf, ++c->seq, c->n, input));
}

void netclient_confirm(NetClient *c) { send_msg(c, true, msg_simple(g_buf, sizeof g_buf, C_CONFIRM)); }

void netclient_pause(NetClient *c, bool on) { send_msg(c, true, msg_pause(g_buf, sizeof g_buf, on)); }

const View *netclient_latest(const NetClient *c) { return c->latest >= 0 ? &c->history[c->latest] : NULL; }

const View *netclient_view(NetClient *c, uint64_t now_ns)
{
    if (c->latest < 0) return NULL;
    /* the server time to show, one step behind the newest snapshot we expect to have */
    double t = (double)now_ns + c->offset_ns - STEP_NS;
    const View *a = NULL, *b = NULL;
    for (int k = 0; k < c->count; k++) { /* newest first */
        const View *v = &c->history[(c->latest - k + NC_HISTORY) % NC_HISTORY];
        if (v->frame * STEP_NS <= t) {
            a = v;
            break;
        }
        b = v;
    }
    if (!a) return b; /* older than everything we have */
    if (!b) return a; /* newer than everything: hold the newest */
    double f = (t - a->frame * STEP_NS) / ((double)(b->frame - a->frame) * STEP_NS);

    static int16_t index[VIEW_MAX_SPRITES];
    memset(index, 0xff, sizeof index);
    for (int i = 0; i < b->sprite_count; i++) index[b->sprites[i].id] = (int16_t)i;
    View *o = &c->out;
    *o = *a;
    for (int i = 0; i < o->sprite_count; i++) {
        ViewSprite *s = &o->sprites[i];
        int j = index[s->id];
        if (j < 0) continue;
        const ViewSprite *e = &b->sprites[j];
        int dx = e->x - s->x, dy = e->y - s->y;
        if (e->sheet != s->sheet || dx > MAX_LERP || dx < -MAX_LERP || dy > MAX_LERP || dy < -MAX_LERP) continue;
        s->x = (int16_t)(s->x + (int)(dx * f + (dx < 0 ? -0.5 : 0.5)));
        s->y = (int16_t)(s->y + (int)(dy * f + (dy < 0 ? -0.5 : 0.5)));
    }
    return o;
}
