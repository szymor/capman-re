/* The game server: owns the simulation, steps it at SIM_HZ, takes players' input and sends
 * every client snapshots with the events (every other step over a network, NET_SNAPSHOT_EVERY). Pure C11 (threads.h), no SDL, so the
 * same code runs headless (capman-server, phase 6) and embedded in the client on a thread.
 *
 * Game flow, as in the original (Game_Frame, Level_Complete, StartGameObjects):
 * - Co-op: levels first_level..last_level in order; "get ready" before each level, ended by
 *   any player moving or confirming; a confirm after game over or the last level starts a new
 *   game (cfg.win_screen: after the last level the game is won instead, VIEW_WON).
 * - Deathmatch and eatmatch: random levels RandRange(1, last_level), no "get ready"; an
 *   eatmatch level ends when every capsule is eaten and a confirm moves on.
 * - A custom level is played again and again, in every mode (level number 0).
 * - The first client to join is the host: only the host's confirms count. With a lobby the game
 *   waits for the host's C_START; without one it starts when the first client joins.
 * - Deathmatch levels end after opt.dm_minutes.
 * The game stops when the last client leaves (back to the lobby). */
#ifndef CAPMAN_SERVER_SERVER_H
#define CAPMAN_SERVER_SERVER_H

#include "net/discovery.h"
#include "net/transport.h"
#include "sim/game.h"

#define SERVER_MAX_HOSTS   4
#define SERVER_MAX_CLIENTS SIM_MAX_PLAYERS

typedef struct ServerConfig {
    GameOptions opt;
    char levels_dir[512]; /* levelNN.txt files */
    int first_level, last_level;
    char custom_level[1024]; /* a level file played over and over instead, or empty */
    uint32_t seed;
    char name[NET_SERVER_NAME_MAX]; /* shown in LAN discovery */
    uint16_t port;                  /* game port, reported in LAN discovery */
    bool discoverable;              /* answer LAN discovery queries */
    bool log;                       /* report joins, leaves and levels on stdout */
    bool lobby;                     /* wait for the host's C_START instead of starting at once */
    bool win_screen;                /* the client leaves for the game-completed screen after the last
                                       co-op level (local games): report VIEW_WON and wait. Off, as in
                                       network games: the host's confirm starts a new game */
    int auto_continue_s;            /* move the game on after this many seconds when the host does
                                       not (GET READY, level complete, game over); 0: wait, as the
                                       original. capman-server --auto-continue; the game leaves it 0 */
    int kick_idle_s;                /* remove a client whose input has not changed for this many
                                       seconds of play (not counting panels or pauses); 0: never.
                                       capman-server --kick-idle; the game leaves it 0 */
    char ban_file[1024];            /* IPv4 addresses and ranges refused (server/banlist.h), read
                                       again when it changes; empty: none. capman-server --ban */
    char password[NET_PASSWORD_MAX]; /* a client must send it to join; empty: anyone may.
                                        capman-server --password; the game leaves it empty */
} ServerConfig;

typedef struct Server Server;

/* What happened to a client's inputs, for tests and diagnostics. */
typedef struct ServerClientStats {
    uint32_t used;            /* steps that took a new input */
    uint32_t skipped;         /* inputs received but never used: the jitter buffer was trimmed */
    uint32_t skipped_changes; /* skipped inputs that differed from the next one: a turn or shot lost */
    uint32_t missing;         /* inputs never received (more lost in a row than C_INPUT repeats) */
    uint32_t starved;         /* steps with no new input: the last one was held */
    uint32_t max_queue;       /* most inputs queued at once */
} ServerClientStats;

/* Fails only if memory runs out; a discovery port that cannot be opened is reported and
 * skipped. */
Server *server_create(const ServerConfig *cfg);
void server_destroy(Server *s);
/* Name, mode, players and level, as LAN discovery reports them. */
void server_info(const Server *s, ServerInfo *info);
/* Hosts the server accepts clients on; the server takes ownership. */
bool server_add_host(Server *s, NetHost *h);
/* Handle the network, run the steps due by now_ns (a monotonic clock) and send the results.
 * Returns the time of the next step. */
uint64_t server_update(Server *s, uint64_t now_ns);

/* Runs the server on its own thread until server_thread_stop. */
bool server_thread_start(Server *s);
void server_thread_stop(Server *s);

uint64_t server_clock_ns(void);

/* Start the next level at once, as when the host confirms a completed one (for tests). */
void server_next_level(Server *s);

/* The stats of the client whose first player is player; false if there is none. */
bool server_client_stats(const Server *s, int player, ServerClientStats *out);

#endif
