/* Draws the game as the server describes it (net/protocol.h): the level, sprites, effects and the HUD column. Keeps the level layer, the
 * original's g_sfcLevel surface that eaten capsules, mines and blood are painted onto. */
#ifndef CAPMAN_CLIENT_RENDER_H
#define CAPMAN_CLIENT_RENDER_H

#include "client/font.h"
#include "net/protocol.h"

#define HUD_W 280

bool render_init(void);
void render_shutdown(void);
/* Rebuild the level layer for a freshly started level. */
void render_level_start(const ViewLevel *lv);
/* Apply events to the level layer and start sounds and messages (not for a replay). */
void render_events(const GameEvent *events, int n, bool replay);
/* frozen: the game stands still behind a panel; like State_PauseMenu 0x4097c0, draw only the
 * level (no shake, no bonuses), the players and the bugs with their bullets. */
void render_game(const View *v, const Roster *ro, const Font *font, bool frozen);
/* Canvas x of the middle of the level. */
int render_level_center_x(void);
/* Show a message on the bottom line for 3 s. */
void render_message(const char *text);

#endif
