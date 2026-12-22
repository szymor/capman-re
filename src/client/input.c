#include "client/input.h"

#include <string.h>

static bool g_down[SDL_SCANCODE_COUNT];
static bool g_pressed[SDL_SCANCODE_COUNT];
static bool g_repeated[SDL_SCANCODE_COUNT];

void input_begin_frame(void)
{
    memset(g_pressed, 0, sizeof g_pressed);
    memset(g_repeated, 0, sizeof g_repeated);
}

void input_handle_event(const SDL_Event *ev)
{
    switch (ev->type) {
    case SDL_EVENT_KEY_DOWN:
        if (ev->key.scancode < SDL_SCANCODE_COUNT) {
            if (!ev->key.repeat) g_pressed[ev->key.scancode] = true;
            g_repeated[ev->key.scancode] = true;
            g_down[ev->key.scancode] = true;
        }
        break;
    case SDL_EVENT_KEY_UP:
        if (ev->key.scancode < SDL_SCANCODE_COUNT) g_down[ev->key.scancode] = false;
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
