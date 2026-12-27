#include "client/play.h"
#include "client/audio.h"
#include "client/input.h"
#include "client/panel.h"
#include "client/paths.h"
#include "client/render.h"
#include "client/settings.h"
#include "client/ui.h"
#include "net/client.h"
#include "net/enet_host.h"
#include "net/loopback.h"
#include "server/server.h"
#include "sim/level.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <string.h>

#define LAST_LEVEL 32
#define LOBBY_X    50 /* the lobby box, where the menu's frame is */
#define LOBBY_Y    150

static struct {
    bool active;
    PlayOptions opt;
    bool network;
    Server *server;       /* embedded (local and created games) */
    NetClient net;
    bool was_joined;
    Panel panel;
    int level_seq;        /* levels received */
    int ready_seq;        /* level whose "get ready" panel has been shown */
    int complete_seq;     /* level whose "completed" panel has been shown */
    int game_over_seq;    /* level whose game-over panel has been shown */
    int panel_seq;        /* level the open panel belongs to */
    int top_ten;
    int32_t score[NET_MAX_LOCAL]; /* last known scores of the local players */
    uint8_t held[NET_MAX_LOCAL];  /* autoplay */
    FrameBox lobby;
    bool have_lobby;
    char error[3][64];
    const char *error_lines[3];
    bool has_error;
} P;

static void set_error(const char *l1, const char *l2, const char *l3)
{
    /* longer lines are cut to the panel's width */
    SDL_strlcpy(P.error[0], l1, sizeof P.error[0]);
    SDL_strlcpy(P.error[1], l2, sizeof P.error[1]);
    SDL_strlcpy(P.error[2], l3, sizeof P.error[2]);
    for (int i = 0; i < 3; i++) P.error_lines[i] = P.error[i];
    P.has_error = true;
}

const char *const *play_error(void) { return P.has_error ? P.error_lines : NULL; }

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

static bool start_server(const PlayOptions *opt, NetHost **client_end)
{
    ServerConfig cfg = { 0 };
    const Settings *st = &g_settings;
    snprintf(cfg.levels_dir, sizeof cfg.levels_dir, "%s", asset_path("levels"));
    cfg.first_level = SDL_clamp(opt->first_level, 1, LAST_LEVEL);
    cfg.last_level = LAST_LEVEL;
    if (opt->custom_level) snprintf(cfg.custom_level, sizeof cfg.custom_level, "%s", opt->custom_level);
    cfg.seed = opt->seed;
    if (opt->kind == PLAY_HOST) {
        cfg.opt = (GameOptions){ (GameMode)st->net_mode, st->net_bugs, st->blood, (uint8_t)st->net_dm_minutes };
        SDL_strlcpy(cfg.name, st->net_game_name, sizeof cfg.name);
        cfg.port = opt->port;
        cfg.discoverable = true;
        cfg.lobby = true;
    } else {
        cfg.opt = (GameOptions){ MODE_COOP, true, st->blood, 4 };
        cfg.win_screen = true;
    }
    char err[256];
    NetHost *listen = NULL;
    if (opt->kind == PLAY_HOST && !(listen = enet_server_host(opt->port, 16, err, sizeof err))) {
        set_error("Can't make connection", err, "Check your network settings");
        return false;
    }
    NetHost *server_end;
    if (!(P.server = server_create(&cfg)) || !loopback_create(&server_end, client_end)) {
        net_destroy(listen);
        server_destroy(P.server);
        P.server = NULL;
        set_error("Not enough memory", "", "");
        return false;
    }
    server_add_host(P.server, server_end);
    if (listen) server_add_host(P.server, listen);
    return true;
}

bool play_start(const PlayOptions *opt)
{
    memset(&P, 0, sizeof P);
    P.opt = *opt;
    P.network = opt->kind != PLAY_LOCAL;
    P.top_ten = -1;
    P.opt.address = NULL; /* not kept */
    NetHost *client_end;
    if (opt->kind == PLAY_JOIN) {
        char err[256];
        if (!(client_end = enet_client_host(opt->address, opt->port, err, sizeof err))) {
            set_error("Can't join game", err, "Check your network settings");
            return false;
        }
    } else if (!start_server(opt, &client_end)) {
        return false;
    }
    const char *names[NET_MAX_LOCAL] = { g_settings.names[0], g_settings.names[1] };
    netclient_init(&P.net, client_end, SDL_clamp(opt->players, 1, NET_MAX_LOCAL), names);
    if (opt->kind == PLAY_JOIN) netclient_set_password(&P.net, g_settings.net_password);
    if (P.server && !server_thread_start(P.server)) {
        netclient_close(&P.net);
        server_destroy(P.server);
        set_error("Can't start the game", "", "");
        return false;
    }
    if (P.network) P.have_lobby = framebox_create(&P.lobby, 340, 240, WALL_BLUE, true);
    P.active = true;
    return true;
}

void play_stop(void)
{
    if (!P.active) return;
    netclient_close(&P.net);
    server_destroy(P.server);
    P.server = NULL;
    panel_free(&P.panel);
    if (P.have_lobby) framebox_free(&P.lobby);
    P.have_lobby = false;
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
    const Settings *s = &g_settings;
    for (int a = 0; a < ACT_COUNT; a++)
        if (key_down(s->keys[p][a]) || pad_button_down(s->pad[p], s->pad_buttons[p][a])) in |= BITS[a];
    if (s->pad_stick[p]) {
        int d = pad_stick_dirs(s->pad[p]);
        for (int a = 0; a < 4; a++)
            if (d & 1 << a) in |= BITS[a];
    }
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
 * better of the new entries. Not for network games. */
static void update_best_scores(int level)
{
    P.top_ten = -1;
    if (P.opt.autoplay || P.network) return; /* test runs leave the table alone */
    for (int i = 0; i < P.net.n; i++) {
        int row = best_scores_insert(g_settings.names[i], (uint32_t)SDL_max(P.score[i], 0), level);
        if (row >= 0) {
            if (P.top_ten >= 0 && row <= P.top_ten) P.top_ten++; /* pushed down by the second */
            if (P.top_ten < 0 || row < P.top_ten) P.top_ten = row;
        }
    }
    settings_save();
}

/* FormatSummary 0x40acb0: players sorted by score (kills, capsules), ties kept in slot order;
 * the winner is the last, the loser the first. */
static void summary(const View *v, const char **winner, const char **loser)
{
    int order[SIM_MAX_PLAYERS], n = 0;
    for (int i = 0; i < SIM_MAX_PLAYERS; i++)
        if (v->players[i].present) order[n++] = i;
    for (int a = 1; a < n; a++) /* insertion sort: stable */
        for (int b = a; b > 0 && v->players[order[b]].score < v->players[order[b - 1]].score; b--) {
            int t = order[b];
            order[b] = order[b - 1];
            order[b - 1] = t;
        }
    *winner = n ? P.net.roster.names[order[n - 1]] : "";
    *loser = n ? P.net.roster.names[order[0]] : "";
}

static void open_panel(PanelType type, const View *v)
{
    PanelInfo in = { P.net.level.no, P.net.level.name, P.net.level.no == 0 || P.network, render_level_center_x() - UI_X0,
                     P.network, netclient_is_host(&P.net), NULL, NULL };
    if (type == PANEL_LEVEL_COMPLETE && P.network && P.net.level.mode != MODE_COOP && v) summary(v, &in.winner, &in.loser);
    panel_free(&P.panel);
    panel_open(&P.panel, type, &in);
    P.panel_seq = P.level_seq;
}

/* Menu_DrawWaitStart 0x40f580: the players so far, and who starts the game. */
static PlayResult lobby_frame(float dt)
{
    (void)dt;
    bool joined = P.net.state == NC_JOINED, host = netclient_is_host(&P.net);
    if (key_pressed(SDL_SCANCODE_ESCAPE)) return PLAY_TO_MENU;
    if (joined && host && (key_pressed(SDL_SCANCODE_RETURN) || key_pressed(SDL_SCANCODE_KP_ENTER) || P.opt.autoplay)) {
        audio_play(SND_MENU_CHOOSE);
        netclient_start(&P.net);
    }
    video_begin_frame();
    ui_draw_background();
    if (!P.have_lobby) return PLAY_RUNNING;
    FrameBox *b = &P.lobby;
    framebox_begin(b);
    framebox_clear(b, 25, 25, b->w - 25, b->h - 25);
    font_draw(&g_font, b->w / 2 - 80, 5, joined ? "CURRENT PLAYERS:" : "", true);
    font_draw(&g_font, b->w / 2 - 65, b->h - 19, "ESC GOES BACK", true);
    if (!joined) {
        font_draw(&g_font, b->w / 2 - 65, 100, "CONNECTING...", true);
    } else {
        int y = 60;
        for (int i = 0; i < SIM_MAX_PLAYERS; i++)
            if (P.net.roster.present[i]) {
                font_draw(&g_font, 70, y, P.net.roster.names[i], true);
                y += 20;
            }
        if (host) font_draw(&g_font, b->w / 2 - 125, 200, "PRESS ENTER TO START GAME", true);
        else font_draw(&g_font, b->w / 2 - 135, 200, "WAITING FOR GAME TO START..", true);
    }
    framebox_end();
    framebox_draw(b, UI_X0 + LOBBY_X, LOBBY_Y, UI_HALF);
    return PLAY_RUNNING;
}

PlayResult play_frame(float dt, int *top_ten)
{
    *top_ten = P.top_ten;
    netclient_poll(&P.net, &HANDLERS, NULL, SDL_GetTicksNS());
    if (P.net.state == NC_JOINED) P.was_joined = true;
    if (P.net.state == NC_REJECTED) {
        /* a server kick (capman-server --kick-idle) after joining, otherwise refused at the door */
        set_error(P.was_joined ? "Removed from the game" : "Can't join game", P.net.reject_reason, "");
        return PLAY_TO_MENU;
    }
    if (P.net.state == NC_CLOSED) {
        if (P.was_joined) set_error("Connection Failed !", "The game has ended", "");
        else set_error("Can't join game", "Failed to make connection", "Check your network settings");
        return PLAY_TO_MENU;
    }
    const View *latest = netclient_latest(&P.net);
    input_set_pad_nav(PAD_NAV_MENU);
    if (!P.net.have_level || !latest) return lobby_frame(dt);

    uint8_t in[NET_MAX_LOCAL] = { 0 };
    for (int i = 0; i < P.net.n; i++) in[i] = P.opt.autoplay ? auto_input(i) : read_keys(i);
    netclient_input(&P.net, in, SDL_GetTicksNS());

    PlayResult result = PLAY_RUNNING;
    for (int i = 0; i < P.net.n; i++)
        if (latest->players[P.net.slots[i]].present) P.score[i] = latest->players[P.net.slots[i]].score;
    int level = P.net.level.no ? P.net.level.no : 1;

    if ((latest->flags & VIEW_WON) && !P.network) { /* ChangeLevel past the last level */
        update_best_scores(LAST_LEVEL);
        *top_ten = P.top_ten;
        return PLAY_COMPLETED;
    }
    /* not latest->phase: that may still be the last level's, and would use up this one's panel */
    int phase = netclient_phase(&P.net);
    if (!P.panel.open) {
        if (phase == PHASE_READY && P.ready_seq != P.level_seq) {
            open_panel(PANEL_GET_READY, latest);
            P.ready_seq = P.level_seq;
        } else if (phase == PHASE_PLAYING && P.ready_seq != P.level_seq) {
            /* joined a level already under way: no GET READY, but its song all the same */
            audio_music_play(MUSIC_GAME);
            P.ready_seq = P.level_seq;
        } else if (phase == PHASE_LEVEL_COMPLETE && P.complete_seq != P.level_seq) {
            open_panel(PANEL_LEVEL_COMPLETE, latest);
            P.complete_seq = P.level_seq;
        } else if (phase == PHASE_GAME_OVER && P.game_over_seq != P.level_seq) {
            update_best_scores(level); /* GameOver 0x40afc0 */
            open_panel(PANEL_GAME_OVER, latest);
            P.game_over_seq = P.level_seq;
        } else if (key_pressed(SDL_SCANCODE_ESCAPE) || (!P.network && key_pressed(SDL_SCANCODE_P))) {
            /* the game state's Esc: pause, or in network games the quit question */
            if (P.network) {
                open_panel(PANEL_QUIT, latest);
            } else if (phase == PHASE_PLAYING) {
                open_panel(PANEL_PAUSE, latest);
                netclient_pause(&P.net, true);
            }
        }
    } else if (!P.panel.closing) {
        PanelType t = P.panel.type;
        if (t == PANEL_GET_READY && phase == PHASE_PLAYING) panel_close(&P.panel, false); /* the host started it */
        /* the host moved the game on: the waiting players' panels go */
        if ((t == PANEL_LEVEL_COMPLETE || t == PANEL_GAME_OVER) && P.panel_seq != P.level_seq) panel_close(&P.panel, false);
    }
    if (netclient_is_host(&P.net)) panel_become_host(&P.panel);
    if (P.opt.autoplay && P.panel.open && !P.panel.closing && P.panel.type != PANEL_PAUSE && P.panel.type != PANEL_QUIT)
        panel_close(&P.panel, false);

    /* gamepad buttons are for playing unless a panel is up */
    input_set_pad_nav(P.panel.open ? PAD_NAV_MENU : PAD_NAV_PLAYING);
    video_begin_frame();
    const View *v = netclient_view(&P.net, SDL_GetTicksNS());
    /* State_PauseMenu: the game stands still behind a panel, except in network games, where
     * only the summary stops it */
    bool frozen = P.panel.open && (!P.network || P.panel.type == PANEL_LEVEL_COMPLETE);
    if (v) render_game(v, &P.net.roster, &g_font, frozen);
    if (P.network && netclient_is_host(&P.net) && !frozen) font_draw(&g_font, 10, 570, "GAME HOST", true); /* Game_Frame */
    if (P.panel.open) {
        PanelType type = P.panel.type;
        PanelResult r = panel_frame(&P.panel, dt);
        if (r != PANEL_RUNNING) {
            panel_free(&P.panel);
            if (r == PANEL_QUIT_GAME) {
                if (type == PANEL_PAUSE) netclient_pause(&P.net, false);
                result = PLAY_TO_MENU;
            } else {
                switch (type) {
                case PANEL_PAUSE: netclient_pause(&P.net, false); break;
                case PANEL_GET_READY:
                case PANEL_LEVEL_COMPLETE:
                case PANEL_GAME_OVER: netclient_confirm(&P.net); break; /* the server takes the host's only */
                default: break;
                }
            }
        }
    }
    *top_ten = P.top_ten;
    return result;
}
