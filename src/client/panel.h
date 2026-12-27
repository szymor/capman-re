/* The panel over the frozen game (PauseMenu_ctor 0x4132c0, PauseMenu_Frame 0x413960 and its
 * key handlers 0x413b10 / 0x413c00): pause, get ready, level complete, game over and the
 * network quit question. It slides up from the bottom, and down again when closed. */
#ifndef CAPMAN_CLIENT_PANEL_H
#define CAPMAN_CLIENT_PANEL_H

#include "client/ui.h"

typedef enum PanelType {
    PANEL_PAUSE = 0x11,     /* CONTINUE GAME / QUIT GAME */
    PANEL_GET_READY,
    PANEL_LEVEL_COMPLETE,
    PANEL_GAME_OVER,
    PANEL_QUIT,             /* network games: QUIT GAME ? Y/N */
} PanelType;

typedef enum PanelResult {
    PANEL_RUNNING,
    PANEL_CLOSED,   /* slid away: carry on */
    PANEL_QUIT_GAME /* slid away: back to the menu */
} PanelResult;

typedef struct Panel {
    bool open;
    PanelType type;
    FrameBox box;
    Cursor cursor;
    bool has_cursor;
    float x, y;        /* 800x600 coordinates */
    int mode;          /* 0 sliding in, 1 sliding out, 2 shown */
    bool quit;         /* the result once it is away */
    bool closing;
    bool fresh;        /* opened this frame: the key that opened it is not for the panel */
    bool waiting;      /* network, not the host: Enter does nothing, Esc leaves the game */
    bool quit_on_enter; /* game over: Enter goes back to the menu */
} Panel;

typedef struct PanelInfo {
    int level_no;
    const char *level_name;
    bool no_level_number; /* custom levels and network games: "LEVEL:" */
    int center_x;         /* horizontal centre in 800x600 coordinates (the original: the screen's) */
    bool network;         /* level complete: the summary; only the host moves the game on */
    bool host;
    const char *winner, *loser; /* network level complete (FormatSummary 0x40acb0) */
} PanelInfo;

void panel_open(Panel *p, PanelType type, const PanelInfo *info);
/* The host has left and this player is the host now: an open panel no longer waits for another
 * one, but takes Enter. Does nothing to one that does not wait. */
void panel_become_host(Panel *p);
void panel_free(Panel *p);
/* Start sliding away; quit selects the result. */
void panel_close(Panel *p, bool quit);
/* Keys (Enter, Esc, arrows, Y/N), slide, draw. */
PanelResult panel_frame(Panel *p, float dt);

#endif
