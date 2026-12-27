#include "net/client.h"

#include <math.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#define STEP_NS (1000000000.0 / SIM_HZ)
#define MAX_LERP 24 /* px; a sprite that moved further (wrap-around, respawn) jumps */

/* The view delay: other objects are drawn this far behind the server's newest step, so that
 * the next snapshot has nearly always arrived. It is the most the newest snapshot lagged at the
 * drawn frames over the last NC_LATE samples (about 1 s; sampled as the most per 1/60 s whatever
 * the display rate), plus a margin, which covers late and lost snapshots alike. Changes are eased
 * in by playing at 90-110% speed, so nothing jumps back. Tuned on the lag scenarios
 * (tests/test_lag.c) over several seeds: a 98th percentile over 2 s held a frame more often and
 * kept a stall's delay for longer (PLAN.md, phase 11); faster easing only hides holds as pauses. */
#define VIEW_DELAY_MAX (18 * STEP_NS) /* 300 ms */
#define VIEW_SLOWER 0.1 /* the delay grows by at most this share of the time passed */
#define VIEW_FASTER 0.1 /* and shrinks by at most this share */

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
    c->predict = true;
}

void netclient_set_password(NetClient *c, const char *password)
{
    snprintf(c->password, sizeof c->password, "%s", password ? password : "");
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
    if (len && c->host && c->state == NC_JOINED) {
        net_send(c->host, 0, reliable, g_buf, len);
        net_flush(c->host);
    }
}

/* The snapshot this one is encoded against, if we still have it. */
static const View *find_base(const NetClient *c, uint32_t frame)
{
    for (int k = 0; k < c->count; k++) {
        const View *v = &c->history[(c->latest - k + NC_HISTORY) % NC_HISTORY];
        if (v->frame == frame) return v;
    }
    return NULL;
}

static void got_snapshot(NetClient *c, const NetClientHandlers *h, void *ud, const uint8_t *data, size_t len,
                         uint64_t now_ns)
{
    static GameEvent events[NET_SNAPSHOT_EVENTS];
    uint32_t base_frame;
    uint16_t level_id;
    if (!snapshot_peek(data, len, &level_id, &base_frame)) return;
    /* its events belong to a level we do not have yet (S_LEVEL comes on another channel), or
     * must wait for the replay: ignored, and not confirmed, so they come again */
    if (!c->have_level || level_id != c->level_id || c->replay_left) {
        c->snapshots_waiting++;
        return;
    }
    const View *base = base_frame ? find_base(c, base_frame) : NULL;
    if (base_frame && !base) { /* we no longer have its base (or never had: it was refused) */
        c->snapshots_undecodable++;
        return;
    }
    Reader r = reader(data + 1, len - 1);
    View *in = &c->incoming;
    SnapshotEvents se = { 0, 0, events };
    if (!read_snapshot(&r, in, base, &se)) return;
    /* the events after the last one applied, even from a late snapshot */
    if (se.n && (int32_t)(se.first_seq - (c->events_applied + 1)) <= 0) {
        uint32_t skip = c->events_applied + 1 - se.first_seq;
        if (skip < (uint32_t)se.n) {
            if (h && h->events) h->events(ud, events + skip, se.n - (int)skip, false);
            c->events_applied = se.first_seq + (uint32_t)se.n - 1;
        }
    }
    if (c->latest >= 0 && (int32_t)(in->frame - c->history[c->latest].frame) <= 0) return; /* late */
    int slot = (c->latest + 1) % NC_HISTORY;
    View *v = &c->history[slot];
    memcpy(v, in, offsetof(View, sprites) + (size_t)in->sprite_count * sizeof in->sprites[0]);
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
    case S_LEVEL: {
        LevelSync sync;
        if (!read_level(&r, &c->level, &sync)) break;
        c->have_level = true;
        c->level_id = sync.level_id;
        c->events_applied = sync.events_seq;
        c->replay_left = sync.replay;
        game_setup_walls(&c->walls, c->level.tiles, c->level.w, c->level.h);
        if (h && h->level) h->level(ud, &c->level);
        break;
    }
    case S_EVENTS: {
        bool replay;
        uint32_t first;
        int n;
        if (!c->have_level ||
            !read_events(&r, &replay, &first, &n, g_events, (int)(sizeof g_events / sizeof *g_events)))
            break;
        if (replay) {
            if (h && h->events) h->events(ud, g_events, n, true);
            c->replay_left -= (uint32_t)n < c->replay_left ? (uint32_t)n : c->replay_left;
        } else if (n && (int32_t)(first - (c->events_applied + 1)) <= 0) {
            /* the end of a level's events: the ones no snapshot brought */
            uint32_t skip = c->events_applied + 1 - first;
            if (skip < (uint32_t)n) {
                if (h && h->events) h->events(ud, g_events + skip, n - (int)skip, false);
                c->events_applied = first + (uint32_t)n - 1;
            }
        }
        break;
    }
    case S_SNAPSHOT:
        if (c->state == NC_JOINED) got_snapshot(c, h, ud, data, len, now_ns);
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
            size_t len = msg_hello(g_buf, sizeof g_buf, c->n, names, c->password);
            net_send(c->host, 0, true, g_buf, len);
            net_flush(c->host);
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

void netclient_input(NetClient *c, const uint8_t input[], uint64_t now_ns)
{
    if (c->state != NC_JOINED) {
        c->next_input_ns = 0;
        return;
    }
    if (c->next_input_ns == 0 || (int64_t)(now_ns - c->next_input_ns) > (int64_t)(5 * STEP_NS))
        c->next_input_ns = now_ns; /* first input, or after a stall */
    bool due = false;
    while ((int64_t)(now_ns - c->next_input_ns) >= 0) {
        c->seq++;
        memset(c->inputs[c->seq % NC_INPUTS], 0, NET_MAX_LOCAL);
        memcpy(c->inputs[c->seq % NC_INPUTS], input, (size_t)c->n);
        c->next_input_ns += (uint64_t)STEP_NS;
        due = true;
    }
    if (!due || (!c->host->local && c->seq % NET_INPUT_EVERY)) return; /* the next packet brings it */
    int count = c->seq < NET_INPUT_MAX ? (int)c->seq : NET_INPUT_MAX;
    uint8_t in[NET_INPUT_MAX][NET_MAX_LOCAL];
    for (int i = 0; i < count; i++)
        memcpy(in[i], c->inputs[(c->seq - (uint32_t)(count - 1 - i)) % NC_INPUTS], NET_MAX_LOCAL);
    uint32_t snapshot = c->latest >= 0 ? c->history[c->latest].frame : 0;
    send_msg(c, false, msg_input(g_buf, sizeof g_buf, c->seq, snapshot, c->events_applied, c->n, count, in));
}

void netclient_confirm(NetClient *c) { send_msg(c, true, msg_simple(g_buf, sizeof g_buf, C_CONFIRM)); }

void netclient_start(NetClient *c) { send_msg(c, true, msg_simple(g_buf, sizeof g_buf, C_START)); }

bool netclient_is_host(const NetClient *c)
{
    if (c->state != NC_JOINED) return false;
    for (int k = 0; k < c->n; k++)
        if (c->roster.host == c->slots[k]) return true;
    return false;
}

void netclient_pause(NetClient *c, bool on) { send_msg(c, true, msg_pause(g_buf, sizeof g_buf, on)); }

const View *netclient_latest(const NetClient *c) { return c->latest >= 0 ? &c->history[c->latest] : NULL; }

int netclient_phase(const NetClient *c)
{
    const View *l = netclient_latest(c);
    return c->have_level && l && l->level_id == c->level_id ? l->phase : -1;
}

bool netclient_predict(const NetClient *c, int k, PlayerMotion *m)
{
    if (c->latest < 0 || k < 0 || k >= c->n) return false;
    const View *l = &c->history[c->latest];
    const ViewPlayer *p = &l->players[c->slots[k]];
    uint32_t pending = c->seq - l->ack_seq;
    if (!c->have_level || l->phase != PHASE_PLAYING || (l->flags & VIEW_PAUSED) || !p->present || p->motion.dying ||
        pending >= NC_INPUTS)
        return false;
    *m = p->motion;
    for (uint32_t q = l->ack_seq + 1; q != c->seq + 1; q++) game_predict_move(&c->walls, m, c->inputs[q % NC_INPUTS][k]);
    return true;
}

/* Replace local player k's sprite in o with its predicted one. */
static void predict(NetClient *c, View *o, int k)
{
    PlayerMotion m;
    int slot = c->slots[k];
    if (!c->predict || !netclient_predict(c, k, &m)) return;

    int id = ID_PLAYER + slot, at = -1;
    for (int i = 0; i < o->sprite_count; i++)
        if (o->sprites[i].id == id) at = i;
    static View one; /* only its first sprite is used */
    one.sprite_count = 0;
    view_add_sprite(&one, id, &m.spr, 0);
    if (at >= 0 && one.sprite_count) {
        o->sprites[at] = one.sprites[0];
    } else if (at >= 0) { /* hidden (blinking) */
        memmove(&o->sprites[at], &o->sprites[at + 1], (size_t)(o->sprite_count - at - 1) * sizeof *o->sprites);
        o->sprite_count--;
    } else if (one.sprite_count && o->sprite_count < VIEW_MAX_SPRITES) { /* shown before the server shows it */
        int i = 0;
        while (i < o->sprite_count && (o->sprites[i].id < ID_PLAYER || o->sprites[i].id < id)) i++;
        memmove(&o->sprites[i + 1], &o->sprites[i], (size_t)(o->sprite_count - i) * sizeof *o->sprites);
        o->sprites[i] = one.sprites[0];
        o->sprite_count++;
    }
}

static const View *with_prediction(NetClient *c, const View *v)
{
    View *o = &c->out;
    if (v != o) *o = *v;
    for (int k = 0; k < c->n; k++) predict(c, o, k);
    return o;
}

/* See VIEW_DELAY_MAX. */
static double view_delay(NetClient *c, uint64_t now_ns)
{
    float late = (float)((double)now_ns + c->offset_ns - c->history[c->latest].frame * STEP_NS);
    if (late > c->late_max || c->late_sample_ns == 0) c->late_max = late;
    if (c->late_sample_ns == 0 || now_ns - c->late_sample_ns >= (uint64_t)(1e9 / 60) - 1000) {
        c->late_ns[c->late_count++ % NC_LATE] = c->late_max;
        c->late_sample_ns = now_ns;
        c->late_max = -1e30f;
        int n = c->late_count < NC_LATE ? (int)c->late_count : NC_LATE;
        float most = c->late_ns[0];
        for (int i = 1; i < n; i++) most = c->late_ns[i] > most ? c->late_ns[i] : most;
        double target = most + 3e6; /* a margin */
        c->delay_target = target < STEP_NS ? STEP_NS : target > VIEW_DELAY_MAX ? VIEW_DELAY_MAX : target;
    }
    double target = c->delay_target;
    double dt = c->last_view_ns && now_ns > c->last_view_ns ? (double)(now_ns - c->last_view_ns) : 0;
    if (dt > 1e8) dt = 1e8;
    c->last_view_ns = now_ns;
    if (c->delay_ns == 0) c->delay_ns = target;
    else if (target > c->delay_ns) c->delay_ns = fmin(target, c->delay_ns + dt * VIEW_SLOWER);
    else c->delay_ns = fmax(target, c->delay_ns - dt * VIEW_FASTER);
    c->view_delay_ms += c->delay_ns / 1e6;
    return c->delay_ns;
}

const View *netclient_view(NetClient *c, uint64_t now_ns)
{
    if (c->latest < 0) return NULL;
    c->view_frames++;
    double t = (double)now_ns + c->offset_ns - view_delay(c, now_ns);
    const View *a = NULL, *b = NULL;
    for (int k = 0; k < c->count; k++) { /* newest first */
        const View *v = &c->history[(c->latest - k + NC_HISTORY) % NC_HISTORY];
        if (v->frame * STEP_NS <= t) {
            a = v;
            break;
        }
        b = v;
    }
    if (!a) return with_prediction(c, b); /* older than everything we have */
    if (!b) { /* newer than everything: hold the newest */
        c->view_holds++;
        return with_prediction(c, a);
    }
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
    return with_prediction(c, o);
}
