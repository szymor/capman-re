#include "client/credits.h"
#include "client/audio.h"
#include "client/input.h"
#include "client/paths.h"
#include "client/ui.h"
#include "client/video.h"

#include <SDL3/SDL.h>
#include <string.h>

#define LINES 50

/* Credits_CreateScrollerTexts 0x404a70, with the texts verbatim. */
static const char *const SCROLL1[] = {
    "class ALPHASPRITE : public DDSPRITE {...};",
    "class BUG : public DDSPRITE {...};",
    "class COMPLERTO {...};",
    "class CREDITS {...};",
    "class DDFX {...};",
    "class DDSPRITE {...};",
    "class DDWRITER {...};",
    "class DXINPUT {...};",
    "class ERRORSCREEN {...};",
    "class EXPLOSION {...};",
    "class FILEFINDER {...};",
    "class INTRO {...};",
    "class MAZE {...};",
    "class MAINMENU {...};",
    "class MENUSPRITE : public DDSPRITE {...};",
    "class NETWORK {...};",
    "class PAUSEMENU {...};",
    "class PLAYER : public DDSPRITE {...};",
    "class TIMER {...};",
    "class WEAPON {...};",
    "",
    "",
    "STUNTS AND OTHER DANGEROUS THINGS BY:",
    "",
    "LPDIRECTDRAW4 lpDD4;",
    "LPDIRECTDRAWSURFACE4 lpDDS... ;",
    "LPDIRECTDRAWPALETTE lpDDPal;",
    "LPDIRECTSOUND lpDS;",
    "LPDIRECTSOUNDBUFFER lpDSB... ;",
    "LPDIRECTINPUT lpDI;",
    "LPDIDEVICE *Keyboard;",
    "LPDIRECTPLAY4 lpDP4;",
    "LPDIRECTPLAYLOBBY3 lpDPLobby3;",
    "movq, pcmpeqw, paddusw, mm0-mm7...(Where available)",
    "",
    "",
    "ADDITIONAL CASTING BY:",
    "MIDAS Digital Audio System",
    "Copyright 1996,1997 Housemarque Inc.",
    "",
    "Thousands of bugs were harmed during making of this",
    "entertainment package. Some of those were even killed.",
    "The American humane association didn't monitor bug action.",
    "Scenes depicting violence to bugs were not simulated.",
    "",
    "Characters and events depicted in this are fictitious.",
    "Any similarity to actual bugs, living or dead, is",
    "purely incidental.",
};

static const char *const SCROLL2[] = {
    "PROGRAMMING & GRAPHICS:",
    "JANI IMMONEN",
    "excluding speedboot picture by:",
    "ARI FELDMAN",
    "",
    "GURU TIPS & HINTS",
    "TUOMO \"TUPE\" HIRVONEN",
    "",
    "MUSIC & SOUNDS:",
    "MIKAEL \"MIXU\" KASURINEN",
    "",
    "BETA TESTERS:",
    "RIKU \"COBOLDUDE\" IMMONEN",
    "PASI HAUTALA",
    "KAI \"KAITSU\" HULT",
    "MIKKO \"NIEPPA\" NIEMINEN",
    "\"KAJAKIT\" AT PA_37",
    "",
    "",
    "Few words from the author...",
    "",
    "This Game is freeware. So copy, distribute and play it",
    "as you wish,as long as you won't take any payment for it.",
    "Reason for this project was to learn secrets of",
    "DirectPlay and DirectPlayLobby to implement more",
    "\"serious\" multiplayer games in future.",
    "So, it's free. Enjoy.",
    "If you like this game, please send comments and",
    "suggestions to: jani_immonen@hotmail.com.",
    "",
    "",
    "",
    "Then the boring stuff... Did you know...?",
    "",
    "CAPMAN, AND INCLUDED CAPEDIT- LEVEL EDITOR ARE", /* 34..45 are drawn at x = 100 */
    "DISTRIBUTED \"AS IS\". NO WARRANTY OF ANY KIND",
    "IS EXPRESSED OR IMPLIED. YOU USE THESE SOFWARES",
    "AT YOUR OWN RISK. THE AUTHOR WILL NOT BE LIABLE FOR",
    "DATA LOSS, DAMAGES, LOSS OF PROFITS OR ANY OTHER",
    "KIND OF LOSS WHILE USING OR MISUSING THIS SOFTWARE.",
    "",
    "If you're planning to use this game in commercial",
    "release (cover cd etc.), you must have permission",
    "from author.",
    "Copyright (c) 1999 Jani Immonen",
    "",
    "Now you must feel really secure...",
};

static const char *const SCROLL3[] = {
    "CONTACT INFORMATION:",
    "",
    "JANI IMMONEN:",
    "EMAIL: jani_immonen@hotmail.com",
    "",
    "MIKAEL KASURINEN:",
    "EMAIL: mikasu@jytol.fi",
    "",
    "PASI KEMPPAINEN:",
    "EMAIL: pasi_kemppainen@hotmail.com",
    "",
    "CAPMAN HOMEPAGES AT:",
    "http://batman.jytol.fi/~janimm/capman",
    "",
    "ALSO CHECK OUT ORIGINAL CAPSULE GAME AT:",
    "http://batman.jytol.fi/~janimm/capsule",
    "",
    "PRESS ARROWS UP & DOWN TO SCROLL THIS TEXT.",
    "PRESS ENTER TO RESTART CREDITS.",
    "PRESS ESC TO QUIT CREDITS.",
};

/* Title cards: stage, two lines and their positions in the frame. */
static const struct {
    const char *l1, *l2;
    int x1, y1, x2, y2;
} CARDS[] = {
    [2] = { "DIRECTED BY:", "JANI IMMONEN", 290, 120, 290, 140 },
    [3] = { "BASED ON STORY BY:", "MIKKO \"NIEPPA\" NIEMINEN", 260, 120, 235, 140 },
    [4] = { "CAST IN ALPHABETICAL ORDER:", NULL, 220, 130, 0, 0 },
    [6] = { "SOUND DIRECTOR:", "MIKAEL \"MIXU\" KASURINEN", 275, 120, 235, 140 },
    [7] = { "WITH THE VOICE TALENT OF:", "MIKKO \"NIEPPA\" NIEMINEN", 225, 120, 235, 140 },
    [8] = { "LEVEL DESIGN DIRECTOR:", "RIKU \"COBOLDUDE\" IMMONEN", 240, 120, 230, 140 },
    [9] = { "ASSISTANT LEVEL DESIGNERS:", "PASI KEMPPAINEN & JANI IMMONEN", 220, 120, 200, 140 },
    [10] = { "HELP FILES & WWW DESIGN DIRECTOR:", "PASI KEMPPAINEN", 185, 120, 275, 140 },
};

typedef struct Line {
    const char *text;
    int x;
    float y;
} Line;

static struct {
    bool active;
    FrameBox box;
    Image logo, capsule;
    int stage;
    float t;      /* seconds in the stage */
    bool scrolling; /* last text: still scrolling by itself */
    Line lines[LINES];
} C;

/* Credits_CreateScrollerTexts 0x404a70 */
static void make_scroller(int set)
{
    const char *const *src = set == 1 ? SCROLL1 : set == 2 ? SCROLL2 : SCROLL3;
    int n = set == 1 ? (int)SDL_arraysize(SCROLL1) : set == 2 ? (int)SDL_arraysize(SCROLL2) : (int)SDL_arraysize(SCROLL3);
    for (int i = 0; i < LINES; i++) {
        C.lines[i].text = i < n ? src[i] : "";
        C.lines[i].x = set == 2 && i >= 34 && i <= 45 ? 100 : 70;
        C.lines[i].y = (float)(280 + 20 * i);
    }
    if (set == 3) C.scrolling = true;
}

static void next_stage(int stage)
{
    C.stage = stage;
    C.t = 0;
}

bool credits_start(void)
{
    memset(&C, 0, sizeof C);
    if (!framebox_create(&C.box, 700, 300, SDL_rand(3), false) || !image_load(&C.logo, asset_path("gfx/logo.png")) ||
        !image_load(&C.capsule, asset_path("gfx/capsulelogo.png")))
        return false;
    audio_music_play(MUSIC_CREDITS);
    C.active = true;
    return true;
}

void credits_stop(void)
{
    if (!C.active) return;
    framebox_free(&C.box);
    image_free(&C.logo);
    image_free(&C.capsule);
    C.active = false;
}

static void draw_lines(float speed, float dt)
{
    for (int i = 0; i < LINES; i++) {
        Line *l = &C.lines[i];
        if (l->y > 5 && l->y < 300) font_draw(&g_font, l->x, (int)l->y, l->text, true);
        l->y -= dt * speed;
    }
}

void credits_frame(float dt)
{
    if (!C.active) return;
    C.t += dt;
    framebox_begin(&C.box);
    /* Credits_Frame: DD_FillRect black, and the surface is blitted without a colour key (BltFast
     * flags 0x10, DDBLTFAST_WAIT), so the inside is opaque black, unlike the menu boxes. See
     * the end of the function for the pixels this fill leaves. */
    video_fill_rect_raw(25, 25, 650, 250, (Color){ 0, 0, 0, 255 });
    video_set_clip(25, 25, 650, 250);
    switch (C.stage) {
    case 0:
        if (C.t > 1.5f) video_blit(&C.logo, 0, 0, C.logo.w, C.logo.h, 120, 80);
        if (C.t > 4) next_stage(1);
        break;
    case 1:
        if (C.t > 0.5f) {
            video_blit(&C.capsule, 0, 0, C.capsule.w, C.capsule.h, 250, 120);
            font_draw(&g_font, 245, 115, "A", true);
            font_draw(&g_font, 360, 160, "SERIES GAME...", true);
        }
        if (C.t > 4) next_stage(2);
        break;
    case 5:
        draw_lines(20, dt);
        if (C.lines[47].y < 0) next_stage(6);
        break;
    case 11:
        draw_lines(15, dt);
        if (C.lines[46].y < 0) {
            make_scroller(3);
            next_stage(12);
        }
        break;
    case 12:
        draw_lines(C.scrolling ? 20 : 0, dt);
        if (C.lines[6].y < 0) C.scrolling = false;
        if (!C.scrolling) {
            if (key_pressed(SDL_SCANCODE_RETURN)) {
                audio_music_stop();
                audio_music_play(MUSIC_CREDITS);
                next_stage(0);
            } else if (key_down(SDL_SCANCODE_UP) && C.lines[0].y < 30) {
                for (int i = 0; i < LINES; i++) C.lines[i].y += dt * 200;
            } else if (key_down(SDL_SCANCODE_DOWN) && C.lines[6].y > 0) {
                for (int i = 0; i < LINES; i++) C.lines[i].y -= dt * 200;
            }
        }
        break;
    default: /* title cards */
        if (C.t > 0.5f) {
            font_draw(&g_font, CARDS[C.stage].x1, CARDS[C.stage].y1, CARDS[C.stage].l1, true);
            if (CARDS[C.stage].l2) font_draw(&g_font, CARDS[C.stage].x2, CARDS[C.stage].y2, CARDS[C.stage].l2, true);
        }
        if (C.t > 4) {
            if (C.stage == 4) make_scroller(1), next_stage(5);
            else if (C.stage == 10) make_scroller(2), next_stage(11);
            else next_stage(C.stage + 1);
        }
        break;
    }
    video_set_clip(0, 0, 0, 0);
    framebox_end();
    /* the whole surface goes down opaque: its transparent pixels, such as the line between the
     * fill and the frame, are black in the original */
    video_fill_rect_raw(UI_X0 + 50, 150, C.box.w, C.box.h, (Color){ 0, 0, 0, 255 });
    framebox_draw(&C.box, UI_X0 + 50, 150, 255);
}
