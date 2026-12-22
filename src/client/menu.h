/* The main menu (Menu_* 0x40d430..0x410a50): pages in a translucent frame that slides out
 * and in when the page changes, a walking cursor, options, key setup, best scores, custom
 * levels and the credits. The DirectPlay pages are not ported; the multiplayer item reports
 * that network games come later. */
#ifndef CAPMAN_CLIENT_MENU_H
#define CAPMAN_CLIENT_MENU_H

#include <stdbool.h>

typedef enum MenuResult { MENU_RUNNING, MENU_START_GAME, MENU_QUIT } MenuResult;

typedef struct MenuChoice {
    int players;           /* 1 or 2 (hotseat) */
    char custom_level[1024]; /* path of the chosen custom level, or empty */
} MenuChoice;

/* Menu_ctor / Menu_StartMenu: the main page, or the best scores with row top_ten marked
 * (-1: no new top ten score). */
bool menu_open(int top_ten);
void menu_close(void);
MenuResult menu_frame(float dt, MenuChoice *choice);
/* Testing: show a page at once (Menu_BuildPage ids). */
void menu_debug_page(int page);

#endif
