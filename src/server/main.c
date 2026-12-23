/* capman-server: the headless game server. Clients connect over ENet (UDP); with discovery on,
 * clients on the LAN find it from the multiplayer menu.
 *
 * Usage: capman-server [options]
 *   --port N          UDP game port (default 26500; LAN discovery uses 26501)
 *   --mode M          coop, deathmatch or eatmatch (default deathmatch)
 *   --bugs yes|no     bugs in the level (default: yes in coop, no otherwise, as the original)
 *   --blood yes|no    blood (default yes)
 *   --minutes N       deathmatch: a new level every N minutes (2..30, default 4)
 *   --first N --last N  level range (coop plays first..last in order, the other modes pick
 *                     random levels from 1..last; default 1..32)
 *   --level FILE      play this level file over and over
 *   --levels DIR      directory with level01.txt..level32.txt
 *   --name NAME       server name shown in LAN discovery
 *   --seed N          random seed (default: from the clock)
 *   --no-discovery    do not answer LAN discovery
 *   --auto-continue N after N seconds of waiting for the host's Enter (GET READY, level
 *                     complete, game over), go on without it (default: wait, as the original)
 *   --kick-idle N     remove a player whose keys have not changed for N seconds of play
 *   --ban FILE        refuse the IPv4 addresses and ranges (a.b.c.d/n) listed in FILE, one a
 *                     line; read again when it changes, and anyone listed is removed
 *   --password TEXT   players must give this password to join (up to 31 characters; the game's
 *                     menu takes 24). Also read from CAPMAN_SERVER_PASSWORD, which keeps it out of
 *                     the process list
 * SIGINT or SIGTERM stops it. */
#define _POSIX_C_SOURCE 200809L
#include "net/cthreads.h"
#include "net/enet_host.h"
#include "server/server.h"
#include "version.h"

#include <limits.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>
#ifdef _WIN32
#include <windows.h>
#include <timeapi.h>
#endif

static volatile sig_atomic_t g_stop;

static void on_signal(int sig)
{
    (void)sig;
    g_stop = 1;
}

static bool is_dir(const char *p)
{
    struct stat st;
    return stat(p, &st) == 0 && S_ISDIR(st.st_mode);
}

/* assets/levels next to the binary, one level up (build tree), installed, or the source tree. */
static bool find_levels(char *out, size_t n)
{
    char exe[PATH_MAX];
#ifdef _WIN32
    long len = (long)GetModuleFileNameA(NULL, exe, sizeof exe - 1);
    if (len >= (long)sizeof exe - 1) len = 0;
#else
    ssize_t len = readlink("/proc/self/exe", exe, sizeof exe - 1);
#endif
    if (len > 0) {
        exe[len] = 0;
        char *slash = strrchr(exe, '/');
#ifdef _WIN32
        char *bslash = strrchr(exe, '\\');
        if (!slash || (bslash && bslash > slash)) slash = bslash;
#endif
        if (slash) *slash = 0;
        const char *rel[] = { "assets/levels", "../assets/levels", "../share/capman/assets/levels" };
        for (size_t i = 0; i < sizeof rel / sizeof *rel; i++) {
            char path[PATH_MAX + 32];
            snprintf(path, sizeof path, "%s/%s", exe, rel[i]);
            if (strlen(path) < n && is_dir(path)) {
                memcpy(out, path, strlen(path) + 1);
                return true;
            }
        }
    }
#ifdef CAPMAN_SOURCE_ASSETS
    snprintf(out, n, "%s/levels", CAPMAN_SOURCE_ASSETS);
    if (is_dir(out)) return true;
#endif
    return false;
}

static bool yes_no(const char *v, bool *out)
{
    if (!strcmp(v, "yes") || !strcmp(v, "on") || !strcmp(v, "1")) *out = true;
    else if (!strcmp(v, "no") || !strcmp(v, "off") || !strcmp(v, "0")) *out = false;
    else return false;
    return true;
}

static int usage(void)
{
    fprintf(stderr, "usage: capman-server [--port N] [--mode coop|deathmatch|eatmatch] [--bugs yes|no]\n"
                    "                     [--blood yes|no] [--minutes N] [--first N] [--last N] [--level FILE]\n"
                    "                     [--levels DIR] [--name NAME] [--seed N] [--no-discovery]\n"
                    "                     [--auto-continue SECONDS] [--kick-idle SECONDS] [--ban FILE]\n"
                    "                     [--password TEXT]\n");
    return 2;
}

int main(int argc, char **argv)
{
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_DEATHMATCH, false, true, 4 };
    cfg.first_level = 1;
    cfg.last_level = 32;
    cfg.port = NET_DEFAULT_PORT;
    cfg.seed = (uint32_t)time(NULL);
    cfg.discoverable = true;
    cfg.log = true;
    gethostname(cfg.name, sizeof cfg.name - 1);
    int bugs = -1;
    for (int i = 1; i < argc; i++) {
        const char *a = argv[i], *v = i + 1 < argc ? argv[i + 1] : NULL;
        bool b;
        if (!strcmp(a, "--no-discovery")) {
            cfg.discoverable = false;
            continue;
        }
        if (!v) return usage();
        i++;
        if (!strcmp(a, "--port")) {
            long p = strtol(v, NULL, 10);
            if (p < 1 || p > 65535) return usage();
            cfg.port = (uint16_t)p;
        } else if (!strcmp(a, "--mode")) {
            if (!strcmp(v, "coop")) cfg.opt.mode = MODE_COOP;
            else if (!strcmp(v, "deathmatch")) cfg.opt.mode = MODE_DEATHMATCH;
            else if (!strcmp(v, "eatmatch")) cfg.opt.mode = MODE_EATMATCH;
            else return usage();
        } else if (!strcmp(a, "--bugs")) {
            if (!yes_no(v, &b)) return usage();
            bugs = b;
        } else if (!strcmp(a, "--blood")) {
            if (!yes_no(v, &cfg.opt.blood)) return usage();
        } else if (!strcmp(a, "--minutes")) {
            int m = atoi(v);
            if (m < 2 || m > 30) return usage();
            cfg.opt.dm_minutes = (uint8_t)m;
        } else if (!strcmp(a, "--first")) {
            cfg.first_level = atoi(v);
        } else if (!strcmp(a, "--last")) {
            cfg.last_level = atoi(v);
        } else if (!strcmp(a, "--level")) {
            snprintf(cfg.custom_level, sizeof cfg.custom_level, "%s", v);
        } else if (!strcmp(a, "--levels")) {
            snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", v);
        } else if (!strcmp(a, "--name")) {
            snprintf(cfg.name, sizeof cfg.name, "%s", v);
        } else if (!strcmp(a, "--auto-continue")) {
            int n = atoi(v);
            if (n < 1 || n > 3600) return usage();
            cfg.auto_continue_s = n;
        } else if (!strcmp(a, "--kick-idle")) {
            int n = atoi(v);
            if (n < 10 || n > 86400) return usage();
            cfg.kick_idle_s = n;
        } else if (!strcmp(a, "--password")) {
            if (!v[0] || strlen(v) >= sizeof cfg.password) return usage();
            snprintf(cfg.password, sizeof cfg.password, "%s", v);
        } else if (!strcmp(a, "--ban")) {
            snprintf(cfg.ban_file, sizeof cfg.ban_file, "%s", v);
        } else if (!strcmp(a, "--seed")) {
            cfg.seed = (uint32_t)strtoul(v, NULL, 10);
        } else {
            return usage();
        }
    }
    cfg.opt.bugs = bugs < 0 ? cfg.opt.mode == MODE_COOP : bugs;
    cfg.first_level = cfg.first_level < 1 ? 1 : cfg.first_level > 32 ? 32 : cfg.first_level;
    cfg.last_level = cfg.last_level < cfg.first_level ? cfg.first_level : cfg.last_level > 32 ? 32 : cfg.last_level;
    if (!cfg.levels_dir[0] && !find_levels(cfg.levels_dir, sizeof cfg.levels_dir) && !cfg.custom_level[0]) {
        fprintf(stderr, "capman-server: cannot find the levels; use --levels DIR\n");
        return 1;
    }
    setvbuf(stdout, NULL, _IOLBF, 0);

    char err[256];
    NetHost *host = enet_server_host(cfg.port, 32, err, sizeof err);
    if (!host) {
        fprintf(stderr, "capman-server: %s\n", err);
        return 1;
    }
    const char *env_password = getenv("CAPMAN_SERVER_PASSWORD");
    if (!cfg.password[0] && env_password && env_password[0]) {
        if (strlen(env_password) >= sizeof cfg.password) return usage();
        snprintf(cfg.password, sizeof cfg.password, "%s", env_password);
    }
    if (cfg.ban_file[0]) { /* a mistyped path would ban no one: say so now */
        FILE *f = fopen(cfg.ban_file, "r");
        if (!f) {
            fprintf(stderr, "capman-server: cannot read the ban list %s\n", cfg.ban_file);
            return 1;
        }
        fclose(f);
    }
    Server *s = server_create(&cfg);
    if (!s) return 1;
    server_add_host(s, host);
#ifdef _WIN32
    signal(SIGINT, on_signal);
    signal(SIGTERM, on_signal);
    timeBeginPeriod(1); /* 1 ms sleeps instead of the default 15.6 ms */
#else
    struct sigaction sa = { .sa_handler = on_signal };
    sigaction(SIGINT, &sa, NULL);
    sigaction(SIGTERM, &sa, NULL);
#endif
    static const char *const MODES[] = { "coop", "deathmatch", "eatmatch" };
    printf("capman-server %s: %s, %s, bugs %s, port %u%s", CAPMAN_VERSION, cfg.name, MODES[cfg.opt.mode], cfg.opt.bugs ? "on" : "off",
           cfg.port, cfg.discoverable ? ", LAN discovery on" : "");
    if (cfg.auto_continue_s) printf(", continues without the host after %d s", cfg.auto_continue_s);
    if (cfg.kick_idle_s) printf(", removes players idle for %d s", cfg.kick_idle_s);
    if (cfg.password[0]) printf(", password needed");
    printf("\n");

    while (!g_stop) {
        uint64_t next = server_update(s, server_clock_ns());
        uint64_t now = server_clock_ns();
        if ((int64_t)(next - now) > 0) {
            /* wake a little more often than the step rate so input is not held for a whole step */
            uint64_t wait = next - now;
            if (wait > 4000000) wait = 4000000;
            struct timespec ts = { 0, (long)wait };
            nanosleep(&ts, NULL);
        }
    }
    printf("capman-server: stopping\n");
    server_destroy(s);
    return 0;
}
