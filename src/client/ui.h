/* Pieces shared by the front-end screens (menus, panels, credits): frame boxes, the walking
 * menu cursor, the menu background, and the original's 800x600 screen coordinates.
 *
 * The front end is laid out as on the original's 800x600 screen and centred on the 1066 px
 * wide canvas: original x + UI_X0. */
#ifndef CAPMAN_CLIENT_UI_H
#define CAPMAN_CLIENT_UI_H

#include "client/font.h"
#include "client/video.h"

#include <stdbool.h>

#define UI_X0 ((CANVAS_W - 800) / 2)
#define UI_HALF 128          /* the original's translucent blit: a 50/50 average */
#define UI_SLIDE_SPEED 2500  /* px/s, menu pages and panels */

extern Font g_font;

/* CreateFrameBox 0x40bad0 (full-size wall pieces): a w x h image framed with the wall pieces
 * of a wall colour. filled: the inside is the original's colour 1 (almost black), which the
 * translucent blit turns into a darkened background; otherwise the inside is transparent. */
typedef struct FrameBox {
    Image img;
    int w, h;
    bool filled;
} FrameBox;

bool framebox_create(FrameBox *b, int w, int h, int wall_color, bool filled);
void framebox_free(FrameBox *b);
/* Draw into the box (font_draw etc.) until framebox_end. */
void framebox_begin(FrameBox *b);
void framebox_end(void);
/* DD_FillRect with the box's fill colour, (x0, y0)-(x1, y1) exclusive: wipes a value before
 * it is redrawn. Call between framebox_begin and framebox_end. */
void framebox_clear(FrameBox *b, int x0, int y0, int x1, int y1);
void framebox_draw(const FrameBox *b, int x, int y, uint8_t alpha);

/* MenuCursor 0x4111b0: a walking player of a random colour that eases towards its target. */
typedef struct Cursor {
    float x, y;            /* screen position (800x600 coordinates) */
    int target_x, target_y;
    int top;               /* y of the first item */
    int step;              /* px between items */
    int count;             /* items - 1; -1 = no cursor */
    int index;
    bool wrap;
    bool visible;
    int color;             /* player row */
    float anim_time;
} Cursor;

void cursor_init(Cursor *c);
void cursor_up(Cursor *c);   /* 0x4113c0 */
void cursor_down(Cursor *c); /* 0x411420 */
/* Move to item index at once. */
void cursor_set(Cursor *c, int index);
/* 0x4112f0: animate, ease towards the target and draw. */
void cursor_update(Cursor *c, float dt);

bool ui_init(void);
void ui_shutdown(void);
/* The menu background with the logo (Menu_LoadBackground 0x40d670), covering the canvas. */
void ui_draw_background(void);
/* The background picture alone. */
void ui_draw_background_plain(void);
void ui_draw_logo(float level); /* 0 hidden .. 1 as ui_draw_background draws it */
/* Text centred on x the way the original does it: x - length * 5. */
void ui_text_centered(int cx, int y, const char *text);
/* A black overlay for fades: level 0 = none, 1 = black. */
void ui_fade(float level);

#endif
