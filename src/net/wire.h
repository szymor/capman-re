/* Little-endian byte writer and reader for the protocol. A writer that runs out of room, or a
 * reader that runs past the end, sets a flag instead of failing on every call; check it once
 * at the end. */
#ifndef CAPMAN_NET_WIRE_H
#define CAPMAN_NET_WIRE_H

#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#include <string.h>

typedef struct Writer {
    uint8_t *buf;
    size_t cap, len;
    bool overflow;
} Writer;

typedef struct Reader {
    const uint8_t *buf;
    size_t len, pos;
    bool error;
} Reader;

static inline Writer writer(uint8_t *buf, size_t cap) { return (Writer){ buf, cap, 0, false }; }
static inline Reader reader(const uint8_t *buf, size_t len) { return (Reader){ buf, len, 0, false }; }

static inline void w_bytes(Writer *w, const void *p, size_t n)
{
    if (w->overflow || w->cap - w->len < n) {
        w->overflow = true;
        return;
    }
    memcpy(w->buf + w->len, p, n);
    w->len += n;
}
static inline void w_u8(Writer *w, uint8_t v) { w_bytes(w, &v, 1); }
static inline void w_u16(Writer *w, uint16_t v)
{
    uint8_t b[2] = { (uint8_t)v, (uint8_t)(v >> 8) };
    w_bytes(w, b, 2);
}
static inline void w_u32(Writer *w, uint32_t v)
{
    uint8_t b[4] = { (uint8_t)v, (uint8_t)(v >> 8), (uint8_t)(v >> 16), (uint8_t)(v >> 24) };
    w_bytes(w, b, 4);
}
static inline void w_i16(Writer *w, int16_t v) { w_u16(w, (uint16_t)v); }
static inline void w_f32(Writer *w, float v)
{
    uint32_t u;
    memcpy(&u, &v, 4);
    w_u32(w, u);
}
static inline void w_i32(Writer *w, int32_t v) { w_u32(w, (uint32_t)v); }
/* Strings: u8 length, then the bytes (no terminator), at most max - 1 bytes. */
static inline void w_str(Writer *w, const char *s, size_t max)
{
    size_t n = strlen(s);
    if (n > max - 1) n = max - 1;
    if (n > 255) n = 255;
    w_u8(w, (uint8_t)n);
    w_bytes(w, s, n);
}

static inline bool r_bytes(Reader *r, void *p, size_t n)
{
    if (r->error || r->len - r->pos < n) {
        r->error = true;
        memset(p, 0, n);
        return false;
    }
    memcpy(p, r->buf + r->pos, n);
    r->pos += n;
    return true;
}
static inline uint8_t r_u8(Reader *r)
{
    uint8_t v;
    r_bytes(r, &v, 1);
    return v;
}
static inline uint16_t r_u16(Reader *r)
{
    uint8_t b[2];
    r_bytes(r, b, 2);
    return (uint16_t)(b[0] | b[1] << 8);
}
static inline uint32_t r_u32(Reader *r)
{
    uint8_t b[4];
    r_bytes(r, b, 4);
    return (uint32_t)b[0] | (uint32_t)b[1] << 8 | (uint32_t)b[2] << 16 | (uint32_t)b[3] << 24;
}
static inline int16_t r_i16(Reader *r) { return (int16_t)r_u16(r); }
/* Finite floats within +-limit only. */
static inline float r_f32(Reader *r, float limit)
{
    uint32_t u = r_u32(r);
    float v;
    memcpy(&v, &u, 4);
    if (!(v >= -limit && v <= limit)) {
        r->error = true;
        v = 0;
    }
    return v;
}
static inline int32_t r_i32(Reader *r) { return (int32_t)r_u32(r); }
static inline void r_str(Reader *r, char *out, size_t max)
{
    size_t n = r_u8(r);
    if (n > max - 1) {
        r->error = true;
        n = 0;
    }
    r_bytes(r, out, n);
    out[n] = 0;
}

#endif
