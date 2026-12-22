#include "client/input.h"

#include <SDL3/SDL.h>
#include <string.h>

static bool g_down[SDL_SCANCODE_COUNT];
static bool g_pressed[SDL_SCANCODE_COUNT];
static bool g_repeated[SDL_SCANCODE_COUNT];
static SDL_Scancode g_first;
static char g_text[64];

void input_begin_frame(void)
{
    memset(g_pressed, 0, sizeof g_pressed);
    memset(g_repeated, 0, sizeof g_repeated);
    g_first = SDL_SCANCODE_UNKNOWN;
    g_text[0] = 0;
}

void input_handle_event(const SDL_Event *ev)
{
    switch (ev->type) {
    case SDL_EVENT_KEY_DOWN:
        if (ev->key.scancode < SDL_SCANCODE_COUNT) {
            if (!ev->key.repeat) {
                g_pressed[ev->key.scancode] = true;
                if (!g_first) g_first = ev->key.scancode;
            }
            g_repeated[ev->key.scancode] = true;
            g_down[ev->key.scancode] = true;
        }
        break;
    case SDL_EVENT_KEY_UP:
        if (ev->key.scancode < SDL_SCANCODE_COUNT) g_down[ev->key.scancode] = false;
        break;
    case SDL_EVENT_TEXT_INPUT:
        SDL_strlcat(g_text, ev->text.text, sizeof g_text);
        break;
    case SDL_EVENT_WINDOW_FOCUS_LOST:
        memset(g_down, 0, sizeof g_down);
        break;
    default:
        break;
    }
}

bool key_down(SDL_Scancode sc) { return sc > 0 && sc < SDL_SCANCODE_COUNT && g_down[sc]; }
bool key_pressed(SDL_Scancode sc) { return sc > 0 && sc < SDL_SCANCODE_COUNT && g_pressed[sc]; }
bool key_repeated(SDL_Scancode sc) { return sc > 0 && sc < SDL_SCANCODE_COUNT && g_repeated[sc]; }

SDL_Scancode input_first_pressed(void) { return g_first; }
const char *input_text(void) { return g_text; }

void input_text_mode(bool on)
{
    SDL_Window *w = SDL_GetKeyboardFocus();
    if (!w) return;
    if (on) SDL_StartTextInput(w);
    else SDL_StopTextInput(w);
}
