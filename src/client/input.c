#include "client/input.h"

#include <SDL3/SDL.h>
#include <string.h>

static bool g_down[SDL_SCANCODE_COUNT];
static bool g_pressed[SDL_SCANCODE_COUNT];
static bool g_repeated[SDL_SCANCODE_COUNT];
static SDL_Scancode g_first;
static char g_text[64];

/* ---- gamepads ---- */

enum { NAV_UP, NAV_DOWN, NAV_LEFT, NAV_RIGHT, NAV_COUNT };
static const SDL_Scancode NAV_KEYS[NAV_COUNT] = { SDL_SCANCODE_UP, SDL_SCANCODE_DOWN, SDL_SCANCODE_LEFT, SDL_SCANCODE_RIGHT };
#define REPEAT_DELAY_MS 400
#define REPEAT_MS       100
#define STICK_ON        (32767 * 6 / 10)
#define STICK_OFF       (32767 * 3 / 10)
#define TRIGGER_ON      (32767 / 2)

typedef struct Pad {
    SDL_Gamepad *gp;
    SDL_JoystickID id;
    bool down[PAD_BTN_COUNT];
    bool pressed[PAD_BTN_COUNT];
    int stick; /* NAV bits held by the stick, with hysteresis */
} Pad;

static Pad g_pads[PAD_MAX];
static PadNav g_nav;
static bool g_nav_held[NAV_COUNT];
static Uint64 g_nav_next[NAV_COUNT];
static int g_first_pad, g_first_button = PAD_BTN_NONE;
static bool g_accept, g_back;

static Pad *pad_by_id(SDL_JoystickID id)
{
    for (int i = 0; i < PAD_MAX; i++)
        if (g_pads[i].gp && g_pads[i].id == id) return &g_pads[i];
    return NULL;
}

static void nav_key(SDL_Scancode sc)
{
    g_pressed[sc] = true;
    g_repeated[sc] = true;
}

static void pad_button(Pad *p, int b, bool down)
{
    if (b < 0 || b >= PAD_BTN_COUNT || p->down[b] == down) return;
    p->down[b] = down;
    if (!down) return;
    p->pressed[b] = true;
    if (g_first_button == PAD_BTN_NONE) g_first_pad = (int)(p - g_pads) + 1, g_first_button = b;
    if (b == SDL_GAMEPAD_BUTTON_SOUTH) g_accept = true;
    if (b == SDL_GAMEPAD_BUTTON_EAST) g_back = true;
    if (b == SDL_GAMEPAD_BUTTON_START) nav_key(SDL_SCANCODE_ESCAPE);
    if (g_nav != PAD_NAV_MENU) return;
    if (b == SDL_GAMEPAD_BUTTON_SOUTH) nav_key(SDL_SCANCODE_RETURN);
    if (b == SDL_GAMEPAD_BUTTON_EAST) nav_key(SDL_SCANCODE_ESCAPE);
}

static int stick_bits(Pad *p)
{
    int x = SDL_GetGamepadAxis(p->gp, SDL_GAMEPAD_AXIS_LEFTX), y = SDL_GetGamepadAxis(p->gp, SDL_GAMEPAD_AXIS_LEFTY);
    int ax = SDL_abs(x), ay = SDL_abs(y), was = p->stick, bits = 0;
    /* the dominant axis only, so a diagonal push does not pick two directions */
    if (ay >= ax) {
        if (y < -STICK_ON || (y < -STICK_OFF && (was & 1 << NAV_UP))) bits = 1 << NAV_UP;
        if (y > STICK_ON || (y > STICK_OFF && (was & 1 << NAV_DOWN))) bits = 1 << NAV_DOWN;
    } else {
        if (x < -STICK_ON || (x < -STICK_OFF && (was & 1 << NAV_LEFT))) bits = 1 << NAV_LEFT;
        if (x > STICK_ON || (x > STICK_OFF && (was & 1 << NAV_RIGHT))) bits = 1 << NAV_RIGHT;
    }
    return bits;
}

/* Arrow keys for the menus from every gamepad's D-pad and stick, with key repeat. */
static void pad_nav_repeat(void)
{
    static const int DPAD[NAV_COUNT] = { SDL_GAMEPAD_BUTTON_DPAD_UP, SDL_GAMEPAD_BUTTON_DPAD_DOWN,
                                         SDL_GAMEPAD_BUTTON_DPAD_LEFT, SDL_GAMEPAD_BUTTON_DPAD_RIGHT };
    Uint64 now = SDL_GetTicks();
    bool held[NAV_COUNT] = { false };
    for (int i = 0; i < PAD_MAX; i++) {
        Pad *p = &g_pads[i];
        if (!p->gp) continue;
        p->stick = stick_bits(p);
        for (int d = 0; d < NAV_COUNT; d++)
            if (p->down[DPAD[d]] || (p->stick & 1 << d)) held[d] = true;
    }
    for (int d = 0; d < NAV_COUNT; d++) {
        if (held[d] && g_nav == PAD_NAV_MENU) {
            if (!g_nav_held[d]) {
                nav_key(NAV_KEYS[d]);
                g_nav_next[d] = now + REPEAT_DELAY_MS;
            } else if (now >= g_nav_next[d]) {
                g_repeated[NAV_KEYS[d]] = true;
                g_nav_next[d] = now + REPEAT_MS;
            }
        }
        g_nav_held[d] = held[d];
    }
}

void input_set_pad_nav(PadNav nav) { g_nav = nav; }

bool pad_connected(int pad) { return pad >= 1 && pad <= PAD_MAX && g_pads[pad - 1].gp; }

bool pad_button_down(int pad, int button)
{
    return pad_connected(pad) && button >= 0 && button < PAD_BTN_COUNT && g_pads[pad - 1].down[button];
}

int pad_stick_dirs(int pad) { return pad_connected(pad) ? g_pads[pad - 1].stick : 0; }

bool pad_first_pressed(int *pad, int *button)
{
    if (g_first_button == PAD_BTN_NONE) return false;
    *pad = g_first_pad;
    *button = g_first_button;
    return true;
}

bool pad_accept_pressed(void) { return g_accept; }
bool pad_back_pressed(void) { return g_back; }

const char *pad_button_name(int b)
{
    static const char *const NAMES[PAD_BTN_COUNT] = {
        [SDL_GAMEPAD_BUTTON_SOUTH] = "A",          [SDL_GAMEPAD_BUTTON_EAST] = "B",
        [SDL_GAMEPAD_BUTTON_WEST] = "X",           [SDL_GAMEPAD_BUTTON_NORTH] = "Y",
        [SDL_GAMEPAD_BUTTON_BACK] = "BACK",        [SDL_GAMEPAD_BUTTON_GUIDE] = "GUIDE",
        [SDL_GAMEPAD_BUTTON_START] = "START",      [SDL_GAMEPAD_BUTTON_LEFT_STICK] = "L STICK",
        [SDL_GAMEPAD_BUTTON_RIGHT_STICK] = "R STICK", [SDL_GAMEPAD_BUTTON_LEFT_SHOULDER] = "LB",
        [SDL_GAMEPAD_BUTTON_RIGHT_SHOULDER] = "RB", [SDL_GAMEPAD_BUTTON_DPAD_UP] = "D-PAD UP",
        [SDL_GAMEPAD_BUTTON_DPAD_DOWN] = "D-PAD DOWN", [SDL_GAMEPAD_BUTTON_DPAD_LEFT] = "D-PAD LEFT",
        [SDL_GAMEPAD_BUTTON_DPAD_RIGHT] = "D-PAD RIGHT", [SDL_GAMEPAD_BUTTON_MISC1] = "MISC",
        [SDL_GAMEPAD_BUTTON_RIGHT_PADDLE1] = "PADDLE R1", [SDL_GAMEPAD_BUTTON_LEFT_PADDLE1] = "PADDLE L1",
        [SDL_GAMEPAD_BUTTON_RIGHT_PADDLE2] = "PADDLE R2", [SDL_GAMEPAD_BUTTON_LEFT_PADDLE2] = "PADDLE L2",
        [SDL_GAMEPAD_BUTTON_TOUCHPAD] = "TOUCHPAD",  [PAD_BTN_LT] = "LT",
        [PAD_BTN_RT] = "RT",
    };
    if (b < 0 || b >= PAD_BTN_COUNT || !NAMES[b]) return "-";
    return NAMES[b];
}

void input_shutdown(void)
{
    for (int i = 0; i < PAD_MAX; i++)
        if (g_pads[i].gp) SDL_CloseGamepad(g_pads[i].gp);
    memset(g_pads, 0, sizeof g_pads);
}

/* ---- frame ---- */

void input_begin_frame(void)
{
    memset(g_pressed, 0, sizeof g_pressed);
    memset(g_repeated, 0, sizeof g_repeated);
    g_first = SDL_SCANCODE_UNKNOWN;
    g_text[0] = 0;
    for (int i = 0; i < PAD_MAX; i++) memset(g_pads[i].pressed, 0, sizeof g_pads[i].pressed);
    g_first_button = PAD_BTN_NONE;
    g_accept = g_back = false;
    pad_nav_repeat();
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
    case SDL_EVENT_GAMEPAD_ADDED:
        if (!pad_by_id(ev->gdevice.which))
            for (int i = 0; i < PAD_MAX; i++)
                if (!g_pads[i].gp) {
                    SDL_Gamepad *gp = SDL_OpenGamepad(ev->gdevice.which);
                    if (gp) g_pads[i] = (Pad){ .gp = gp, .id = ev->gdevice.which };
                    break;
                }
        break;
    case SDL_EVENT_GAMEPAD_REMOVED: {
        Pad *p = pad_by_id(ev->gdevice.which);
        if (p) {
            SDL_CloseGamepad(p->gp);
            memset(p, 0, sizeof *p);
        }
        break;
    }
    case SDL_EVENT_GAMEPAD_BUTTON_DOWN:
    case SDL_EVENT_GAMEPAD_BUTTON_UP: {
        Pad *p = pad_by_id(ev->gbutton.which);
        if (p) pad_button(p, ev->gbutton.button, ev->gbutton.down);
        break;
    }
    case SDL_EVENT_GAMEPAD_AXIS_MOTION: {
        Pad *p = pad_by_id(ev->gaxis.which);
        if (!p) break;
        if (ev->gaxis.axis == SDL_GAMEPAD_AXIS_LEFT_TRIGGER) pad_button(p, PAD_BTN_LT, ev->gaxis.value > TRIGGER_ON);
        if (ev->gaxis.axis == SDL_GAMEPAD_AXIS_RIGHT_TRIGGER) pad_button(p, PAD_BTN_RT, ev->gaxis.value > TRIGGER_ON);
        break;
    }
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
