/* Keyboard state, fed from SDL events. Keys are SDL scancodes. */
#ifndef CAPMAN_CLIENT_INPUT_H
#define CAPMAN_CLIENT_INPUT_H

#include <SDL3/SDL_events.h>
#include <stdbool.h>

/* Call once per frame before polling events. */
void input_begin_frame(void);
/* Feed an SDL event. */
void input_handle_event(const SDL_Event *ev);

bool key_down(SDL_Scancode sc);      /* held now */
bool key_pressed(SDL_Scancode sc);   /* went down this frame (no key repeat) */
bool key_repeated(SDL_Scancode sc);  /* went down this frame, including key repeat (menus) */

#endif
