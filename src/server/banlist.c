#include "server/banlist.h"

#include <ctype.h>
#include <stdlib.h>
#include <string.h>

/* A decimal number 0..max at *p, moving p past it. */
static bool number(const char **p, unsigned max, unsigned *out)
{
    if (!isdigit((unsigned char)**p)) return false;
    unsigned v = 0;
    int digits = 0;
    while (isdigit((unsigned char)**p)) {
        v = v * 10 + (unsigned)(**p - '0');
        if (++digits > 3 || v > max) return false;
        (*p)++;
    }
    *out = v;
    return true;
}

int banlist_parse_line(const char *line, uint32_t *net, uint32_t *mask)
{
    const char *p = line;
    while (isspace((unsigned char)*p)) p++;
    if (*p == 0 || *p == '#') return 0;
    uint32_t a = 0;
    for (int i = 0; i < 4; i++) {
        unsigned v;
        if (i > 0 && *p++ != '.') return -1;
        if (!number(&p, 255, &v)) return -1;
        a = a << 8 | v;
    }
    unsigned bits = 32;
    if (*p == '/') {
        p++;
        if (!number(&p, 32, &bits)) return -1;
    }
    while (isspace((unsigned char)*p)) p++;
    if (*p != 0 && *p != '#') return -1;
    *mask = bits == 0 ? 0 : 0xffffffffu << (32 - bits);
    *net = a & *mask;
    return 1;
}

bool banlist_load(BanList *b, const char *path, FILE *err)
{
    b->count = 0;
    FILE *f = fopen(path, "r");
    if (!f) return false;
    char line[256];
    for (int no = 1; fgets(line, sizeof line, f); no++) {
        size_t len = strlen(line);
        if (len == sizeof line - 1 && line[len - 1] != '\n') { /* too long: skip the rest */
            int ch;
            while ((ch = fgetc(f)) != EOF && ch != '\n') {}
            if (err) fprintf(err, "%s:%d: line too long, skipped\n", path, no);
            continue;
        }
        uint32_t net, mask;
        int r = banlist_parse_line(line, &net, &mask);
        if (r < 0) {
            line[strcspn(line, "\r\n")] = 0;
            if (err) fprintf(err, "%s:%d: not an IPv4 address or range, skipped: %s\n", path, no, line);
        } else if (r > 0) {
            if (b->count == BANLIST_MAX) {
                if (err) fprintf(err, "%s:%d: more than %d entries, the rest skipped\n", path, no, BANLIST_MAX);
                break;
            }
            b->net[b->count] = net;
            b->mask[b->count] = mask;
            b->count++;
        }
    }
    fclose(f);
    return true;
}

bool banlist_has(const BanList *b, uint32_t addr)
{
    if (addr == 0) return false;
    for (int i = 0; i < b->count; i++)
        if ((addr & b->mask[i]) == b->net[i]) return true;
    return false;
}
