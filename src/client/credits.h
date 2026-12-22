/* The credits (Credits_ctor 0x4040c0, Credits_Frame 0x404220): title cards and three
 * scrolling texts in a 700x300 frame at (50, 150). Shown from the main menu and after the
 * game-completed screen; Esc is handled by the owner. */
#ifndef CAPMAN_CLIENT_CREDITS_H
#define CAPMAN_CLIENT_CREDITS_H

#include <stdbool.h>

bool credits_start(void);
void credits_stop(void);
/* Draw a frame; handles Enter (restart) and the arrow keys at the end. */
void credits_frame(float dt);

#endif
