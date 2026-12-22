/* Video: a fixed 1066x600 design canvas, presented to the window with a choice of scaling
 * filters. All drawing is in canvas coordinates. */
#ifndef CAPMAN_CLIENT_VIDEO_H
#define CAPMAN_CLIENT_VIDEO_H

#include <stdbool.h>
#include <stdint.h>

#define CANVAS_W 1066
#define CANVAS_H 600

typedef enum VideoFilter {
    FILTER_SHARP,      /* nearest to the next integer scale, then bilinear down (sharp-bilinear) */
    FILTER_PIXELART,   /* SDL_SCALEMODE_PIXELART */
    FILTER_INTEGER,    /* nearest, largest integer scale, letterboxed */
    FILTER_SMOOTH,     /* plain bilinear */
    FILTER_COUNT
} VideoFilter;

typedef struct Image {
    struct SDL_Texture *tex;
    int w, h;
} Image;

typedef struct Color {
    uint8_t r, g, b, a;
} Color;

bool video_init(const char *title);
void video_shutdown(void);

bool image_load(Image *img, const char *path); /* PNG */
void image_free(Image *img);

void video_begin_frame(void);
void video_end_frame(void);  /* scale the canvas into the window (does not present) */
void video_present(void);
bool video_save_screenshot(const char *path); /* the window contents after video_end_frame */

/* Copy a w x h region at (sx, sy) of img to (dx, dy). alpha 255 = opaque. */
void video_blit(const Image *img, int sx, int sy, int w, int h, int dx, int dy);
void video_blit_alpha(const Image *img, int sx, int sy, int w, int h, int dx, int dy, uint8_t alpha);
void video_fill_rect(int x, int y, int w, int h, Color c);

void video_set_filter(VideoFilter f);
VideoFilter video_get_filter(void);
const char *video_filter_name(VideoFilter f);
void video_toggle_fullscreen(void);

#endif
