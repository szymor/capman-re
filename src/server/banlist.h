/* A ban list for capman-server --ban: IPv4 addresses and ranges read from a text file.
 *
 * One entry a line: an address (203.0.113.7) or a range in CIDR form (203.0.113.0/24).
 * Anything after # is a comment; blank lines are skipped. Lines that are not an entry are
 * reported and skipped, so one typo does not open the server to everyone else on the list. */
#ifndef CAPMAN_SERVER_BANLIST_H
#define CAPMAN_SERVER_BANLIST_H

#include <stdbool.h>
#include <stdint.h>
#include <stdio.h>

#define BANLIST_MAX 4096

typedef struct BanList {
    uint32_t net[BANLIST_MAX], mask[BANLIST_MAX]; /* host byte order */
    int count;
} BanList;

/* Parse one line. Returns 1 for an entry (in *net, *mask), 0 for a blank or comment line,
 * -1 for a line that is neither. */
int banlist_parse_line(const char *line, uint32_t *net, uint32_t *mask);

/* Read a file into b (emptied first). Bad lines are reported on err with path and line
 * number, if err is not NULL. Returns false if the file cannot be opened. */
bool banlist_load(BanList *b, const char *path, FILE *err);

/* Is this address (host byte order) on the list? 0, an unknown address, never is. */
bool banlist_has(const BanList *b, uint32_t addr);

#endif
