/* Bitmap font (gfx/font.png): glyphs for ASCII 32..127 laid out left to right, wrapping at the
 * sheet width. Port of the original Font class (Font_Draw 0x406ed0). */
#ifndef CAPMAN_CLIENT_FONT_H
#define CAPMAN_CLIENT_FONT_H

#include "client/video.h"

typedef struct Font {
    Image sheet;
    int glyph_w, glyph_h;
    int spacing; /* added to glyph_w to get the advance (the game font uses -2) */
} Font;

bool font_load(Font *f, const char *path, int glyph_w, int glyph_h, int spacing);
void font_free(Font *f);

/* Draw text at (x, y). transparent = 0 draws the black glyph background as well, like the
 * original's non-colour-keyed blit. */
void font_draw(const Font *f, int x, int y, const char *text, bool transparent);
int font_text_width(const Font *f, const char *text);

#endif
