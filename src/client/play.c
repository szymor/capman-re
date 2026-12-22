#include "client/play.h"
#include "client/audio.h"
#include "client/input.h"
#include "client/panel.h"
#include "client/paths.h"
#include "client/render.h"
#include "client/settings.h"
#include "client/ui.h"
#include "net/client.h"
#include "net/loopback.h"
#include "server/server.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#define LAST_LEVEL 32

static struct {
    bool active;
    PlayOptions opt;
    Server *server;
    NetClient net;
    Panel panel;
    int level_seq;        /* levels received */
    int ready_seq;        /* level whose "get ready" panel has been shown */
    int complete_seq;     /* level whose "completed" panel has been shown */
    bool game_over;       /* the game-over panel has been shown */
    int top_ten;
    int32_t score[NET_MAX_LOCAL]; /* last known scores of the local players */
    uint8_t held[NET_MAX_LOCAL];  /* autoplay */
} P;

static void on_level(void *ud, const ViewLevel *vl)
{
    (void)ud;
    render_level_start(vl);
    P.level_seq++;
}

static void on_events(void *ud, const GameEvent *ev, int n, bool replay)
{
    (void)ud;
    render_events(ev, n, replay);
}

static const NetClientHandlers HANDLERS = { on_level, on_events };

bool play_start(const PlayOptions *opt)
{
    memset(&P, 0, sizeof P);
    P.opt = *opt;
    P.top_ten = -1;
    ServerConfig cfg = { 0 };
    cfg.opt = (GameOptions){ MODE_COOP, true, g_settings.blood };
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", asset_path("levels"));
    cfg.first_level = SDL_clamp(opt->first_level, 1, LAST_LEVEL);
    cfg.last_level = LAST_LEVEL;
    if (opt->custom_level) snprintf(cfg.custom_level, sizeof cfg.custom_level, "%s", opt->custom_level);
    cfg.seed = opt->seed;
    NetHost *server_end, *client_end;
    if (!(P.server = server_create(&cfg))) return false;
    if (!loopback_create(&server_end, &client_end)) {
        server_destroy(P.server);
        return false;
    }
    server_add_host(P.server, server_end);
    const char *names[NET_MAX_LOCAL] = { g_settings.names[0], g_settings.names[1] };
    netclient_init(&P.net, client_end, SDL_clamp(opt->players, 1, NET_MAX_LOCAL), names);
    if (!server_thread_start(P.server)) {
        netclient_close(&P.net);
        server_destroy(P.server);
        return false;
    }
    P.active = true;
    return true;
}

void play_stop(void)
{
    if (!P.active) return;
    netclient_close(&P.net);
    server_destroy(P.server);
    panel_free(&P.panel);
    audio_stop(SND_FUSE);
    P.active = false;
}

uint32_t play_frames(void)
{
    const View *v = P.active ? netclient_latest(&P.net) : NULL;
    return v ? v->frame : 0;
}

static uint8_t read_keys(int p)
{
    static const uint8_t BITS[ACT_COUNT] = { IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT, IN_FIRE, IN_DROP };
    uint8_t in = 0;
    for (int a = 0; a < ACT_COUNT; a++)
        if (key_down(g_settings.keys[p][a])) in |= BITS[a];
    return in;
}

static uint8_t auto_input(int i)
{
    static const uint8_t DIRS4[4] = { IN_UP, IN_DOWN, IN_LEFT, IN_RIGHT };
    if (SDL_rand(40) == 0) P.held[i] = DIRS4[SDL_rand(4)];
    uint8_t in = P.held[i];
    if (SDL_rand(3) == 0) in |= IN_FIRE;
    if (SDL_rand(60) == 0) in |= IN_DROP;
    return in;
}

/* UpdateBestScores 0x40ae40: every local player's score goes in; the marked row is the
 * better of the new entries. */
static void update_best_scores(int level)
{
    P.top_ten = -1;
    if (P.opt.autoplay) return; /* test runs leave the table alone */
    for (int i = 0; i < P.net.n; i++) {
        int row = best_scores_insert(g_settings.names[i], (uint32_t)SDL_max(P.score[i], 0), level);
        if (row >= 0) {
            if (P.top_ten >= 0 && row <= P.top_ten) P.top_ten++; /* pushed down by the second */
            if (P.top_ten < 0 || row < P.top_ten) P.top_ten = row;
        }
    }
    settings_save();
}

static void open_panel(PanelType type)
{
    panel_free(&P.panel);
    panel_open(&P.panel, type, P.net.level.no, P.net.level.name, P.net.level.no == 0,
               render_level_center_x() - UI_X0);
}

PlayResult play_frame(float dt, int *top_ten)
{
    *top_ten = P.top_ten;
    netclient_poll(&P.net, &HANDLERS, NULL, SDL_GetTicksNS());
    if (P.net.state == NC_REJECTED || P.net.state == NC_CLOSED) {
        SDL_Log("disconnected: %s", P.net.state == NC_REJECTED ? P.net.reject_reason : "connection lost");
        return PLAY_TO_MENU;
    }
    const View *latest = netclient_latest(&P.net);

    uint8_t in[NET_MAX_LOCAL] = { 0 };
    for (int i = 0; i < P.net.n; i++) in[i] = P.opt.autoplay ? auto_input(i) : read_keys(i);
    netclient_send_input(&P.net, in);

    PlayResult result = PLAY_RUNNING;
    if (latest && P.net.have_level) {
        for (int i = 0; i < P.net.n; i++)
            if (latest->players[P.net.slots[i]].present) P.score[i] = latest->players[P.net.slots[i]].score;
        int level = P.net.level.no ? P.net.level.no : 1;

        if (latest->flags & VIEW_WON) { /* ChangeLevel past the last level */
            update_best_scores(LAST_LEVEL);
            *top_ten = P.top_ten;
            return PLAY_COMPLETED;
        }
        if (!P.panel.open) {
            if (latest->phase == PHASE_READY && P.ready_seq != P.level_seq) {
                open_panel(PANEL_GET_READY);
                P.ready_seq = P.level_seq;
            } else if (latest->phase == PHASE_LEVEL_COMPLETE && P.complete_seq != P.level_seq) {
                open_panel(PANEL_LEVEL_COMPLETE);
                P.complete_seq = P.level_seq;
            } else if (latest->phase == PHASE_GAME_OVER && !P.game_over) {
                update_best_scores(level); /* GameOver 0x40afc0 */
                open_panel(PANEL_GAME_OVER);
                P.game_over = true;
            } else if (latest->phase == PHASE_PLAYING &&
                       (key_pressed(SDL_SCANCODE_ESCAPE) || key_pressed(SDL_SCANCODE_P))) {
                open_panel(PANEL_PAUSE);
                netclient_pause(&P.net, true);
            }
        } else if (P.panel.type == PANEL_GET_READY && latest->phase == PHASE_PLAYING && !P.panel.closing) {
            panel_close(&P.panel, false); /* a player moved */
        }
        if (P.opt.autoplay && P.panel.open && !P.panel.closing && P.panel.type != PANEL_PAUSE)
            panel_close(&P.panel, false);
    }

    video_begin_frame();
    const View *v = netclient_view(&P.net, SDL_GetTicksNS());
    if (v && P.net.have_level) render_game(v, &P.net.roster, &g_font);
    if (P.panel.open) {
        PanelType type = P.panel.type;
        PanelResult r = panel_frame(&P.panel, dt);
        if (r != PANEL_RUNNING) {
            panel_free(&P.panel);
            switch (type) {
            case PANEL_PAUSE:
                netclient_pause(&P.net, false);
                if (r == PANEL_QUIT_GAME) result = PLAY_TO_MENU;
                break;
            case PANEL_GET_READY:
            case PANEL_LEVEL_COMPLETE: netclient_confirm(&P.net); break;
            case PANEL_GAME_OVER: result = PLAY_TO_MENU; break;
            default: break;
            }
        }
    }
    *top_ten = P.top_ten;
    return result;
}
