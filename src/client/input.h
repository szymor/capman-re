/* Keyboard and gamepad state, fed from SDL events. Keys are SDL scancodes. */
#ifndef CAPMAN_CLIENT_INPUT_H
#define CAPMAN_CLIENT_INPUT_H

#include <SDL3/SDL_events.h>
#include <SDL3/SDL_gamepad.h>
#include <stdbool.h>

/* Call once per frame before polling events. */
void input_begin_frame(void);
/* Feed an SDL event. */
void input_handle_event(const SDL_Event *ev);

bool key_down(SDL_Scancode sc);      /* held now */
bool key_pressed(SDL_Scancode sc);   /* went down this frame (no key repeat) */
bool key_repeated(SDL_Scancode sc);  /* went down this frame, including key repeat (menus) */
/* The first key that went down this frame (no repeat), or SDL_SCANCODE_UNKNOWN. */
SDL_Scancode input_first_pressed(void);
/* ---- gamepads ------------------------------------------------------------------------
 * Gamepads are numbered 1..PAD_MAX in the order they were connected. Bindings are SDL
 * gamepad buttons, plus the two triggers as PAD_BTN_LT and PAD_BTN_RT. Gamepads also drive
 * the menus: the D-pad and left stick act as the arrow keys (with repeat), A as Enter, B and
 * Start as Esc. While a game is being played only Start (Esc) does that, so the buttons can
 * be used for playing. */
#define PAD_MAX 4
enum { PAD_BTN_LT = SDL_GAMEPAD_BUTTON_COUNT, PAD_BTN_RT, PAD_BTN_COUNT, PAD_BTN_NONE = -1 };
typedef enum { PAD_NAV_MENU, PAD_NAV_PLAYING } PadNav;

void input_shutdown(void);
void input_set_pad_nav(PadNav nav);
bool pad_connected(int pad);
bool pad_button_down(int pad, int button);
/* Directions from the left stick as a bitmask: 1 up, 2 down, 4 left, 8 right (dominant axis). */
int pad_stick_dirs(int pad);
/* The first gamepad button that went down this frame, on any gamepad. */
bool pad_first_pressed(int *pad, int *button);
/* A or B went down this frame, on any gamepad (for yes/no questions). */
bool pad_accept_pressed(void);
bool pad_back_pressed(void);
const char *pad_button_name(int button);

/* Text typed this frame (UTF-8), while text input is on. */
const char *input_text(void);
void input_text_mode(bool on);

#endif
