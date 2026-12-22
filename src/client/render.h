/* Draws a Game: the level, sprites, effects and the HUD column. Keeps the level layer, the
 * original's g_sfcLevel surface that eaten capsules, mines and blood are painted onto. */
#ifndef CAPMAN_CLIENT_RENDER_H
#define CAPMAN_CLIENT_RENDER_H

#include "client/font.h"
#include "sim/game.h"

#define HUD_W 280

bool render_init(void);
void render_shutdown(void);
/* Rebuild the level layer for a freshly started level. */
void render_level_start(const Game *g);
/* Apply the step's events to the level layer and start sounds and messages. */
void render_events(const Game *g);
void render_game(const Game *g, const Font *font);
/* Names shown in the HUD boxes. */
void render_set_player_name(int idx, const char *name);
/* Show a message on the bottom line for 3 s. */
void render_message(const char *text);

#endif
