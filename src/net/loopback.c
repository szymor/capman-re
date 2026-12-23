#include "net/loopback.h"
#include "net/cthreads.h"

#include <stdlib.h>
#include <string.h>

typedef struct Packet {
    struct Packet *next;
    size_t len;
    uint8_t data[];
} Packet;

typedef struct Queue {
    Packet *head, *tail;
} Queue;

typedef struct Pair {
    mtx_t lock;
    int refs;
    bool closed;   /* one end disconnected or was destroyed */
    Queue q[2];    /* q[side]: packets for that side */
} Pair;

typedef struct End {
    NetHost base;
    Pair *pair;
    int side; /* 0 = server end, 1 = client end */
    bool connect_reported, disconnect_reported;
    Packet *current; /* the packet handed out by the last poll */
} End;

static void queue_free(Queue *q)
{
    for (Packet *p = q->head, *n; p; p = n) {
        n = p->next;
        free(p);
    }
    q->head = q->tail = NULL;
}

static bool lb_poll(NetHost *h, NetEvent *ev)
{
    End *e = (End *)h;
    free(e->current);
    e->current = NULL;
    memset(ev, 0, sizeof *ev);
    if (e->disconnect_reported) return false;
    if (!e->connect_reported) {
        e->connect_reported = true;
        ev->type = NET_CONNECT;
        return true;
    }
    Pair *p = e->pair;
    mtx_lock(&p->lock);
    Queue *q = &p->q[e->side];
    Packet *pk = q->head;
    if (pk) {
        q->head = pk->next;
        if (!q->head) q->tail = NULL;
    }
    bool closed = p->closed;
    mtx_unlock(&p->lock);
    if (pk) {
        e->current = pk;
        ev->type = NET_RECEIVE;
        ev->data = pk->data;
        ev->len = pk->len;
        return true;
    }
    if (closed) {
        e->disconnect_reported = true;
        ev->type = NET_DISCONNECT;
        return true;
    }
    return false;
}

static bool lb_send(NetHost *h, int peer, bool reliable, const void *data, size_t len)
{
    (void)reliable;
    End *e = (End *)h;
    if (peer != 0 || e->disconnect_reported) return false;
    Packet *pk = malloc(sizeof *pk + len);
    if (!pk) return false;
    pk->next = NULL;
    pk->len = len;
    memcpy(pk->data, data, len);
    Pair *p = e->pair;
    mtx_lock(&p->lock);
    bool closed = p->closed;
    if (!closed) {
        Queue *q = &p->q[1 - e->side];
        if (q->tail) q->tail->next = pk;
        else q->head = pk;
        q->tail = pk;
    }
    mtx_unlock(&p->lock);
    if (closed) free(pk);
    return !closed;
}

static void lb_disconnect(NetHost *h, int peer)
{
    End *e = (End *)h;
    if (peer != 0) return;
    mtx_lock(&e->pair->lock);
    e->pair->closed = true;
    mtx_unlock(&e->pair->lock);
    e->disconnect_reported = true; /* the side that disconnects gets no event */
}

static void lb_destroy(NetHost *h)
{
    End *e = (End *)h;
    Pair *p = e->pair;
    free(e->current);
    mtx_lock(&p->lock);
    p->closed = true;
    int refs = --p->refs;
    mtx_unlock(&p->lock);
    if (refs == 0) {
        queue_free(&p->q[0]);
        queue_free(&p->q[1]);
        mtx_destroy(&p->lock);
        free(p);
    }
    free(e);
}

static const NetHostOps LOOPBACK_OPS = { lb_poll, lb_send, lb_disconnect, lb_destroy, NULL };

bool loopback_create(NetHost **server_end, NetHost **client_end)
{
    Pair *p = calloc(1, sizeof *p);
    End *s = calloc(1, sizeof *s), *c = calloc(1, sizeof *c);
    if (!p || !s || !c || mtx_init(&p->lock, mtx_plain) != thrd_success) {
        free(p), free(s), free(c);
        return false;
    }
    p->refs = 2;
    *s = (End){ { &LOOPBACK_OPS, true }, p, 0, false, false, NULL };
    *c = (End){ { &LOOPBACK_OPS, true }, p, 1, false, false, NULL };
    *server_end = &s->base;
    *client_end = &c->base;
    return true;
}
