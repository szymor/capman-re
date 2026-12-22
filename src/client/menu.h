/* The main menu (Menu_* 0x40d430..0x410a50): pages in a translucent frame that slides out
 * and in when the page changes, a walking cursor, options, key setup, best scores, custom
 * levels, the credits, and the multiplayer pages (create or join a game; the DirectPlay
 * connection settings became an address and a port, and the session list a LAN search). */
#ifndef CAPMAN_CLIENT_MENU_H
#define CAPMAN_CLIENT_MENU_H

#include <stdbool.h>

typedef enum MenuResult { MENU_RUNNING, MENU_START_GAME, MENU_QUIT } MenuResult;

#include "client/settings.h"

#include <stdint.h>

typedef enum MenuKind {
    MENU_LOCAL, /* single player or hotseat */
    MENU_HOST,  /* CREATE NEW GAME: a network game on this computer */
    MENU_JOIN,  /* JOIN EXISTING GAME */
} MenuKind;

typedef struct MenuChoice {
    MenuKind kind;
    int players;             /* players on this computer: 1 or 2 */
    char custom_level[1024]; /* path of the chosen custom level, or empty */
    char address[ADDRESS_MAX]; /* MENU_JOIN */
    uint16_t port;           /* MENU_JOIN: the server's; MENU_HOST: ours */
} MenuChoice;

/* Menu_ctor / Menu_StartMenu: the main page, or the best scores with row top_ten marked
 * (-1: no new top ten score). */
bool menu_open(int top_ten);
void menu_close(void);
MenuResult menu_frame(float dt, MenuChoice *choice);
/* ErrorScreen_ctor 0x4071f0: three lines over the menu, closed with Enter. */
void menu_show_error(const char *l1, const char *l2, const char *l3);
/* Testing: show a page at once (Menu_BuildPage ids). */
void menu_debug_page(int page);

#endif
