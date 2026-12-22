#include "client/font.h"

#include <string.h>

bool font_load(Font *f, const char *path, int glyph_w, int glyph_h, int spacing)
{
    f->glyph_w = glyph_w;
    f->glyph_h = glyph_h;
    f->spacing = spacing;
    return image_load(&f->sheet, path);
}

void font_free(Font *f) { image_free(&f->sheet); }

void font_draw(const Font *f, int x, int y, const char *text, bool transparent)
{
    static const Color black = { 0, 0, 0, 255 };
    int per_row = f->sheet.w / f->glyph_w;
    for (const unsigned char *p = (const unsigned char *)text; *p; p++) {
        int idx = (int)*p - 32;
        if (idx >= 0 && !(*p == ' ' && transparent)) {
            if (!transparent) video_fill_rect(x, y, f->glyph_w, f->glyph_h, black);
            video_blit(&f->sheet, (idx % per_row) * f->glyph_w, (idx / per_row) * f->glyph_h,
                       f->glyph_w, f->glyph_h, x, y);
        }
        x += f->glyph_w + f->spacing;
    }
}

int font_text_width(const Font *f, const char *text)
{
    int n = (int)strlen(text);
    return n ? n * (f->glyph_w + f->spacing) - f->spacing : 0;
}
