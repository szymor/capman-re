#include "client/video.h"

#include <SDL3/SDL.h>
#include <math.h>

static SDL_Window *g_window;
static SDL_Renderer *g_renderer;
static SDL_Texture *g_canvas;  /* CANVAS_W x CANVAS_H render target */
static SDL_Texture *g_upscale; /* sharp filter: canvas * g_upscale_k, nearest-upscaled */
static int g_upscale_k;
static VideoFilter g_filter = FILTER_SHARP;

static const char *const FILTER_NAMES[FILTER_COUNT] = { "Sharp", "Pixel art", "Integer", "Smooth" };

bool video_init(const char *title)
{
    int w = CANVAS_W, h = CANVAS_H;
    const char *size = SDL_getenv("CAPMAN_WINDOW"); /* WxH, for testing */
    if (size && SDL_sscanf(size, "%dx%d", &w, &h) != 2) w = CANVAS_W, h = CANVAS_H;
    if (!SDL_CreateWindowAndRenderer(title, w, h,
                                     SDL_WINDOW_RESIZABLE | SDL_WINDOW_HIGH_PIXEL_DENSITY,
                                     &g_window, &g_renderer)) {
        SDL_Log("SDL_CreateWindowAndRenderer: %s", SDL_GetError());
        return false;
    }
    SDL_SetWindowMinimumSize(g_window, CANVAS_W / 2, CANVAS_H / 2);
    SDL_SetRenderVSync(g_renderer, 1);
    g_canvas = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET,
                                 CANVAS_W, CANVAS_H);
    if (!g_canvas) {
        SDL_Log("canvas texture: %s", SDL_GetError());
        return false;
    }
    SDL_Log("renderer: %s", SDL_GetRendererName(g_renderer));
    return true;
}

void video_shutdown(void)
{
    if (g_upscale) SDL_DestroyTexture(g_upscale);
    if (g_canvas) SDL_DestroyTexture(g_canvas);
    if (g_renderer) SDL_DestroyRenderer(g_renderer);
    if (g_window) SDL_DestroyWindow(g_window);
    g_upscale = g_canvas = NULL;
    g_renderer = NULL;
    g_window = NULL;
}

bool image_load(Image *img, const char *path)
{
    img->tex = NULL;
    SDL_Surface *s = SDL_LoadPNG(path);
    if (!s) {
        SDL_Log("load %s: %s", path, SDL_GetError());
        return false;
    }
    img->tex = SDL_CreateTextureFromSurface(g_renderer, s);
    img->w = s->w;
    img->h = s->h;
    SDL_DestroySurface(s);
    if (!img->tex) {
        SDL_Log("texture %s: %s", path, SDL_GetError());
        return false;
    }
    SDL_SetTextureScaleMode(img->tex, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(img->tex, SDL_BLENDMODE_BLEND);
    return true;
}

bool image_load_half(Image *img, const char *path)
{
    img->tex = NULL;
    SDL_Surface *s = SDL_LoadPNG(path), *src = s ? SDL_ConvertSurface(s, SDL_PIXELFORMAT_ARGB8888) : NULL;
    SDL_DestroySurface(s);
    SDL_Surface *half = src ? SDL_CreateSurface(src->w / 2, src->h / 2, SDL_PIXELFORMAT_ARGB8888) : NULL;
    if (!half) {
        SDL_Log("load %s: %s", path, SDL_GetError());
        SDL_DestroySurface(src);
        return false;
    }
    for (int y = 0; y < half->h; y++) {
        const uint32_t *in = (const uint32_t *)((const uint8_t *)src->pixels + (size_t)(2 * y) * src->pitch);
        uint32_t *out = (uint32_t *)((uint8_t *)half->pixels + (size_t)y * half->pitch);
        for (int x = 0; x < half->w; x++) out[x] = in[2 * x];
    }
    img->tex = SDL_CreateTextureFromSurface(g_renderer, half);
    img->w = half->w;
    img->h = half->h;
    SDL_DestroySurface(src);
    SDL_DestroySurface(half);
    if (!img->tex) return false;
    SDL_SetTextureScaleMode(img->tex, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(img->tex, SDL_BLENDMODE_BLEND);
    return true;
}

bool image_create_target(Image *img, int w, int h)
{
    img->w = w;
    img->h = h;
    img->tex = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET, w, h);
    if (!img->tex) {
        SDL_Log("target texture: %s", SDL_GetError());
        return false;
    }
    SDL_SetTextureScaleMode(img->tex, SDL_SCALEMODE_NEAREST);
    SDL_SetTextureBlendMode(img->tex, SDL_BLENDMODE_BLEND);
    SDL_Texture *old = SDL_GetRenderTarget(g_renderer);
    SDL_SetRenderTarget(g_renderer, img->tex);
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 0);
    SDL_RenderClear(g_renderer);
    SDL_SetRenderTarget(g_renderer, old);
    return true;
}

void video_set_target(Image *img)
{
    SDL_SetRenderTarget(g_renderer, img && img->tex ? img->tex : g_canvas);
}

void video_set_clip(int x, int y, int w, int h)
{
    SDL_Rect r = { x, y, w, h };
    SDL_SetRenderClipRect(g_renderer, w > 0 ? &r : NULL);
}

void image_set_smooth(Image *img, bool smooth)
{
    if (img->tex) SDL_SetTextureScaleMode(img->tex, smooth ? SDL_SCALEMODE_LINEAR : SDL_SCALEMODE_NEAREST);
}

void image_free(Image *img)
{
    if (img->tex) SDL_DestroyTexture(img->tex);
    img->tex = NULL;
}

void video_begin_frame(void)
{
    SDL_SetRenderTarget(g_renderer, g_canvas);
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);
}

void video_blit_scaled(const Image *img, int sx, int sy, int sw, int sh, int dx, int dy, int dw, int dh,
                       uint8_t alpha)
{
    if (!img->tex || sw <= 0 || sh <= 0) return;
    /* Clip the source to the image (and the destination with it). SDL's GPU renderers do not:
     * a rectangle off the image repeats its edge pixels. DirectDraw drew nothing for one; the
     * bugs' death animation ends on such a frame. */
    float kx = (float)dw / sw, ky = (float)dh / sh;
    int x0 = SDL_max(sx, 0), y0 = SDL_max(sy, 0);
    int x1 = SDL_min(sx + sw, img->w), y1 = SDL_min(sy + sh, img->h);
    if (x1 <= x0 || y1 <= y0) return;
    SDL_FRect src = { (float)x0, (float)y0, (float)(x1 - x0), (float)(y1 - y0) };
    SDL_FRect dst = { dx + (x0 - sx) * kx, dy + (y0 - sy) * ky, (x1 - x0) * kx, (y1 - y0) * ky };
    SDL_SetTextureAlphaMod(img->tex, alpha);
    SDL_RenderTexture(g_renderer, img->tex, &src, &dst);
}

void video_blit_alpha(const Image *img, int sx, int sy, int w, int h, int dx, int dy, uint8_t alpha)
{
    video_blit_scaled(img, sx, sy, w, h, dx, dy, w, h, alpha);
}

void video_blit(const Image *img, int sx, int sy, int w, int h, int dx, int dy)
{
    video_blit_alpha(img, sx, sy, w, h, dx, dy, 255);
}

void video_fill_rect(int x, int y, int w, int h, Color c)
{
    SDL_FRect r = { (float)x, (float)y, (float)w, (float)h };
    SDL_SetRenderDrawBlendMode(g_renderer, c.a == 255 ? SDL_BLENDMODE_NONE : SDL_BLENDMODE_BLEND);
    SDL_SetRenderDrawColor(g_renderer, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(g_renderer, &r);
}

void video_fill_rect_raw(int x, int y, int w, int h, Color c)
{
    SDL_FRect r = { (float)x, (float)y, (float)w, (float)h };
    SDL_SetRenderDrawBlendMode(g_renderer, SDL_BLENDMODE_NONE);
    SDL_SetRenderDrawColor(g_renderer, c.r, c.g, c.b, c.a);
    SDL_RenderFillRect(g_renderer, &r);
}

/* Render target for the sharp filter: the canvas scaled up by an integer factor k. */
static SDL_Texture *upscale_target(int k)
{
    if (g_upscale && g_upscale_k == k) return g_upscale;
    if (g_upscale) SDL_DestroyTexture(g_upscale);
    g_upscale = SDL_CreateTexture(g_renderer, SDL_PIXELFORMAT_ARGB8888, SDL_TEXTUREACCESS_TARGET,
                                  CANVAS_W * k, CANVAS_H * k);
    g_upscale_k = g_upscale ? k : 0;
    if (g_upscale) SDL_SetTextureScaleMode(g_upscale, SDL_SCALEMODE_LINEAR);
    return g_upscale;
}

void video_end_frame(void)
{
    int ow, oh;
    SDL_SetRenderClipRect(g_renderer, NULL);
    SDL_SetRenderTarget(g_renderer, NULL);
    SDL_GetCurrentRenderOutputSize(g_renderer, &ow, &oh);
    SDL_SetRenderDrawColor(g_renderer, 0, 0, 0, 255);
    SDL_RenderClear(g_renderer);

    float scale = SDL_min((float)ow / CANVAS_W, (float)oh / CANVAS_H);
    if (g_filter == FILTER_INTEGER) scale = SDL_max(1.0f, floorf(scale));
    SDL_FRect dst = { 0, 0, CANVAS_W * scale, CANVAS_H * scale };
    dst.x = floorf((ow - dst.w) / 2);
    dst.y = floorf((oh - dst.h) / 2);

    SDL_Texture *src = g_canvas;
    switch (g_filter) {
    case FILTER_SHARP: {
        int k = (int)ceilf(scale - 0.001f);
        SDL_Texture *up = k > 1 ? upscale_target(k) : NULL;
        if (up) {
            SDL_SetTextureScaleMode(g_canvas, SDL_SCALEMODE_NEAREST);
            SDL_SetRenderTarget(g_renderer, up);
            SDL_RenderTexture(g_renderer, g_canvas, NULL, NULL);
            SDL_SetRenderTarget(g_renderer, NULL);
            src = up;
        } else {
            SDL_SetTextureScaleMode(g_canvas, SDL_SCALEMODE_LINEAR);
        }
        break;
    }
    case FILTER_PIXELART: SDL_SetTextureScaleMode(g_canvas, SDL_SCALEMODE_PIXELART); break;
    case FILTER_INTEGER: SDL_SetTextureScaleMode(g_canvas, SDL_SCALEMODE_NEAREST); break;
    case FILTER_SMOOTH: default: SDL_SetTextureScaleMode(g_canvas, SDL_SCALEMODE_LINEAR); break;
    }
    SDL_RenderTexture(g_renderer, src, NULL, &dst);
}

bool video_save_screenshot(const char *path)
{
    SDL_Surface *s = SDL_RenderReadPixels(g_renderer, NULL);
    if (!s) return false;
    size_t n = SDL_strlen(path);
    bool ok = n > 4 && SDL_strcasecmp(path + n - 4, ".bmp") == 0 ? SDL_SaveBMP(s, path) : SDL_SavePNG(s, path);
    SDL_DestroySurface(s);
    return ok;
}

void video_present(void)
{
    SDL_RenderPresent(g_renderer);
}

void video_set_filter(VideoFilter f)
{
    if (f >= 0 && f < FILTER_COUNT) g_filter = f;
}

VideoFilter video_get_filter(void) { return g_filter; }

const char *video_filter_name(VideoFilter f)
{
    return f >= 0 && f < FILTER_COUNT ? FILTER_NAMES[f] : "?";
}

void video_toggle_fullscreen(void)
{
    bool fs = (SDL_GetWindowFlags(g_window) & SDL_WINDOW_FULLSCREEN) != 0;
    SDL_SetWindowFullscreen(g_window, !fs);
}
