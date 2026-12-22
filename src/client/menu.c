#include "client/menu.h"
#include "client/audio.h"
#include "client/credits.h"
#include "client/input.h"
#include "client/paths.h"
#include "client/settings.h"
#include "client/ui.h"
#include "sim/level.h"

#include <SDL3/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

/* Page ids, as Menu_BuildPage 0x40d740 numbers them. */
enum {
    PAGE_MAIN = 0,
    PAGE_NEW_GAME = 1,
    PAGE_OPTIONS = 2,
    PAGE_KEYS1 = 3,
    PAGE_KEYS2 = 4,
    PAGE_CREDITS = 10,
    PAGE_CUSTOM = 11,
    PAGE_BEST = 12,
};

/* Menu_Run modes (this+0x68). */
enum { MODE_FADE_IN, MODE_IDLE, MODE_EDIT, MODE_SLIDE_IN, MODE_SLIDE_OUT, MODE_CREDITS };

#define BOX_X 50
#define MAX_CUSTOM 256

typedef struct CustomLevel {
    char name[64];
    char path[1024];
} CustomLevel;

static struct {
    int page, next_page, back_page;
    int mode;
    FrameBox box;
    bool have_box;
    int box_w, box_h;
    float y;
    int target_y;
    Cursor cursor;
    int players;
    int top_ten;
    bool start, quit;
    /* custom levels */
    CustomLevel *levels;
    int level_count;
    bool have_preview;
    LevelData preview;
    int preview_color;
    Image tiles;
    /* error screen (ErrorScreen_ctor 0x4071f0) */
    FrameBox error;
    bool error_open;
    char chosen_level[1024];
} M;

static const char *const FILTER_LABELS[FILTER_COUNT] = { "SHARP", "PIXEL ART", "INTEGER", "SMOOTH" };

/* ---- custom levels -------------------------------------------------------------------- */

static int cmp_levels(const void *a, const void *b)
{
    return SDL_strcasecmp(((const CustomLevel *)a)->name, ((const CustomLevel *)b)->name);
}

static void add_levels_from(const char *dir, const char *prefix)
{
    int n = 0;
    char **files = SDL_GlobDirectory(dir, "*.txt", 0, &n);
    if (!files) return;
    for (int i = 0; i < n && M.level_count < MAX_CUSTOM; i++) {
        const char *f = files[i];
        if (prefix && SDL_strncmp(f, prefix, SDL_strlen(prefix)) != 0) continue;
        CustomLevel *l = &M.levels[M.level_count++];
        snprintf(l->name, sizeof l->name, "%s", prefix ? f + SDL_strlen(prefix) : f);
        snprintf(l->path, sizeof l->path, "%s/%s", dir, f);
    }
    SDL_free(files);
}

/* FileList_Scan: the shipped custom levels (assets/levels/custom_*.txt) and the player's own
 * (levels/ in the preferences directory). */
static void scan_levels(void)
{
    if (!M.levels) M.levels = calloc(MAX_CUSTOM, sizeof *M.levels);
    M.level_count = 0;
    if (!M.levels) return;
    char dir[1024];
    snprintf(dir, sizeof dir, "%s", asset_path("levels"));
    add_levels_from(dir, "custom_");
    char *pref = SDL_GetPrefPath(NULL, "capman");
    if (pref) {
        snprintf(dir, sizeof dir, "%slevels", pref);
        SDL_free(pref);
        add_levels_from(dir, NULL);
    }
    qsort(M.levels, (size_t)M.level_count, sizeof *M.levels, cmp_levels);
}

/* Menu_LoadLevelPreview 0x40e5b0 */
static void load_preview(int index)
{
    char err[256];
    M.have_preview = index >= 0 && index < M.level_count &&
                     level_load_file(&M.preview, M.levels[index].path, err, sizeof err) == 0;
    M.preview_color = M.have_preview && M.preview.wall_color >= 0 ? M.preview.wall_color : SDL_rand(3);
}

/* The thumbnail: the level at a quarter of its size. */
static void draw_preview(int x, int y)
{
    if (!M.have_preview) return;
    const LevelData *lv = &M.preview;
    const int c = TILE_SIZE / 4;
    video_fill_rect(x, y, lv->w * c, lv->h * c, (Color){ 0, 0, 0, 255 });
    for (int r = 0; r < lv->h; r++)
        for (int q = 0; q < lv->w; q++) {
            int t = lv->tiles[r][q], col = -1, row = M.preview_color;
            if (tile_is_wall((uint8_t)t)) col = t;
            else if (t == TILE_CAPSULE) col = 16;
            if (col >= 0)
                video_blit_scaled(&M.tiles, col * TILE_SIZE, row * TILE_SIZE, TILE_SIZE, TILE_SIZE, x + q * c, y + r * c,
                                  c, c, 255);
        }
}

/* ---- pages ---------------------------------------------------------------------------- */

static void text(int x, int y, const char *s) { font_draw(&g_font, x, y, s, true); }

static void esc_line(void) { text(M.box_w / 2 - 65, M.box_h - 19, "ESC GOES BACK"); }

/* Menu_BuildPage 0x40d740 */
static void build_page(int page)
{
    int w = 280, h = 285;
    M.target_y = 150;
    switch (page) {
    case PAGE_MAIN: w = 280, h = 285; break;
    case PAGE_NEW_GAME: w = 400, h = 220; break;
    case PAGE_OPTIONS:
    case PAGE_KEYS1:
    case PAGE_KEYS2: w = 340, h = 280; break;
    case PAGE_CUSTOM: w = 270, h = 500, M.target_y = 50; break;
    case PAGE_BEST: w = 452, h = 290; break;
    case PAGE_CREDITS:
        M.box_w = 700, M.box_h = 300;
        M.back_page = PAGE_MAIN;
        M.cursor.count = -1;
        M.page = page;
        return;
    }
    if (M.have_box) framebox_free(&M.box);
    M.have_box = framebox_create(&M.box, w, h, WALL_BLUE, true);
    M.box_w = w;
    M.box_h = h;
    M.page = page;
    Cursor *c = &M.cursor;
    c->target_x = 80;
    c->step = 30;
    c->wrap = true;
    c->index = 0;
    if (!M.have_box) return;
    framebox_begin(&M.box);
    switch (page) {
    case PAGE_MAIN:
        c->count = 6, c->top = 195;
        M.back_page = PAGE_MAIN;
        text(w / 2 - 45, 5, "MAIN MENU");
        text(70, 50, "1 PLAYER GAME");
        text(70, 80, "2 PLAYER HOTSEAT");
        text(70, 110, "MULTIPLAYER GAME");
        text(70, 140, "BEST SCORES");
        text(70, 170, "OPTIONS");
        text(70, 200, "CREDITS");
        text(70, 230, "QUIT GAME");
        break;
    case PAGE_NEW_GAME:
        c->count = 3, c->top = 205;
        M.back_page = PAGE_MAIN;
        M.chosen_level[0] = 0;
        text(w / 2 - 70, 5, "START NEW GAME");
        esc_line();
        text(70, 60, "START GAME");
        text(70, 90, "PLAYER 1 NAME:");
        text(70, 120, "PLAYER 2 NAME:");
        text(70, 150, "SELECT CUSTOM LEVEL");
        break;
    case PAGE_OPTIONS:
        c->count = 5, c->top = 205;
        M.back_page = PAGE_MAIN;
        text(w / 2 - 35, 5, "OPTIONS");
        esc_line();
        text(70, 60, "SCALING:"); /* the original's COLOR DEPTH */
        text(70, 90, "SOUND VOLUME:");
        text(70, 120, "MUSIC VOLUME:");
        text(70, 150, "PLAYER 1 CONTROLS");
        text(70, 180, "PLAYER 2 CONTROLS");
        text(70, 210, "SHOW BLOOD:");
        break;
    case PAGE_KEYS1:
    case PAGE_KEYS2:
        c->count = 5, c->top = 205;
        M.back_page = PAGE_OPTIONS;
        text(w / 2 - 85, 5, page == PAGE_KEYS1 ? "PLAYER 1 CONTROLS" : "PLAYER 2 CONTROLS");
        esc_line();
        text(70, 60, "MOVE UP:");
        text(70, 90, "MOVE DOWN:");
        text(70, 120, "MOVE LEFT:");
        text(70, 150, "MOVE RIGHT:");
        text(70, 180, "FIRE:");
        text(70, 210, "USE SPECIAL:");
        break;
    case PAGE_CUSTOM:
        c->top = 75, c->wrap = false;
        scan_levels();
        c->count = M.level_count - 1;
        load_preview(0);
        text(w / 2 - 70, 5, "CUSTOM LEVELS:");
        esc_line();
        break;
    case PAGE_BEST: {
        M.back_page = PAGE_MAIN;
        if (M.top_ten < 0) {
            c->count = -1;
            text(w / 2 - 60, 5, "BEST SCORES:");
        } else {
            c->count = 0;
            c->top = M.top_ten * 20 + 204;
            c->x = 85;
            c->target_x = 85;
            c->y = (float)c->top;
            text(w / 2 - 165, 5, "CONGRATULATIONS! A TOP TEN SCORE!");
        }
        esc_line();
        text(90, 30, "NAME:");
        text(230, 30, "SCORE:");
        text(360, 30, "LEVEL:");
        for (int i = 0; i < BEST_SCORES; i++) {
            char buf[16];
            const BestScore *b = &g_settings.best[i];
            text(70, 60 + i * 20, b->name);
            snprintf(buf, sizeof buf, "%u", b->score);
            text(230, 60 + i * 20, buf);
            snprintf(buf, sizeof buf, "%u", b->level);
            text(370, 60 + i * 20, buf);
        }
        break;
    }
    }
    framebox_end();
}

/* 0x410a50: slide the page away and bring in another. */
static void go_page(int page)
{
    audio_play(SND_MENU_OUT);
    M.cursor.visible = false;
    M.next_page = page;
    M.mode = MODE_SLIDE_OUT;
    input_text_mode(false);
}

/* The values drawn on the page every frame (Menu_DrawCursor? 0x40ea30, Menu_DrawOptions
 * 0x40eaa0, Menu_DrawPlayer1Keys 0x40ec40, Menu_DrawCustomLevels 0x40f400). */
static void draw_values(void)
{
    char buf[32];
    if (!M.have_box) return;
    framebox_begin(&M.box);
    switch (M.page) {
    case PAGE_NEW_GAME:
        framebox_clear(&M.box, 220, 90, 365, 135);
        text(220, 90, g_settings.names[0]);
        text(220, 120, g_settings.names[1]);
        break;
    case PAGE_OPTIONS:
        framebox_clear(&M.box, 210, 60, M.box_w - 24, 135);
        text(210, 60, FILTER_LABELS[video_get_filter()]);
        snprintf(buf, sizeof buf, "%d  ", g_settings.sound_volume);
        text(210, 90, g_settings.sound_volume ? buf : "NO SOUND");
        snprintf(buf, sizeof buf, "%d  ", g_settings.music_volume);
        text(210, 120, g_settings.music_volume ? buf : "NO MUSIC");
        framebox_clear(&M.box, 210, 210, 245, 225);
        text(210, 210, g_settings.blood ? "YES" : "NO");
        break;
    case PAGE_KEYS1:
    case PAGE_KEYS2: {
        int p = M.page - PAGE_KEYS1;
        framebox_clear(&M.box, 190, 60, 315, 230);
        for (int a = 0; a < ACT_COUNT; a++) text(190, 60 + a * 30, key_name(g_settings.keys[p][a]));
        break;
    }
    case PAGE_CUSTOM: {
        framebox_clear(&M.box, 25, 25, 245, 475);
        int first = M.cursor.visible && M.cursor.index > 14 ? M.cursor.index - 14 : 0;
        for (int row = 0; row < 15 && first + row < M.level_count; row++) {
            const char *name = M.levels[first + row].name;
            if (strlen(name) < 18) snprintf(buf, sizeof buf, "%s", name);
            else snprintf(buf, sizeof buf, "%.15s..", name);
            text(70, 30 + row * 30, buf);
        }
        break;
    }
    default: break;
    }
    framebox_end();
}

/* ---- input ---------------------------------------------------------------------------- */

static void show_error(const char *l1, const char *l2, const char *l3)
{
    if (M.error_open || !framebox_create(&M.error, 400, 200, WALL_RED, false)) return;
    audio_play(SND_ERROR);
    framebox_begin(&M.error);
    const char *lines[3] = { l1, l2, l3 };
    for (int i = 0; i < 3; i++) text((40 - (int)strlen(lines[i])) * 5, 80 + i * 20, lines[i]);
    text(165, 30, "ERROR !");
    text(85, 160, "PRESS ENTER TO CONTINUE");
    framebox_end();
    M.error_open = true;
}

static char *edited_name(void)
{
    if (M.page == PAGE_NEW_GAME && (M.cursor.index == 1 || M.cursor.index == 2)) return g_settings.names[M.cursor.index - 1];
    return NULL;
}

/* 0x4109f0 / 0x410950: move the cursor behind the name being edited. */
static void cursor_after_name(const char *name) { M.cursor.target_x = 280 + (int)strlen(name) * 10; }

static void apply_volumes(void)
{
    audio_set_sound_volume(g_settings.sound_volume);
    audio_set_music_volume(g_settings.music_volume);
}

/* Menu_ChangeValue 0x40fc60 */
static void change_value(int dir)
{
    if (M.page != PAGE_OPTIONS) return;
    Settings *s = &g_settings;
    switch (M.cursor.index) {
    case 0:
        s->filter = (video_get_filter() + FILTER_COUNT + dir) % FILTER_COUNT;
        video_set_filter((VideoFilter)s->filter);
        break;
    case 1:
        s->sound_volume = SDL_clamp(s->sound_volume + dir * VOLUME_STEP, 0, 100);
        apply_volumes();
        audio_play(SND_MENU_MOVE);
        break;
    case 2:
        s->music_volume = SDL_clamp(s->music_volume + dir * VOLUME_STEP, 0, 100);
        apply_volumes();
        if (s->music_volume) audio_music_play(MUSIC_TITLE);
        break;
    case 5: s->blood = !s->blood; break;
    }
}

/* Menu_Select 0x40ff00 */
static void select_item(void)
{
    Cursor *c = &M.cursor;
    audio_play(SND_MENU_CHOOSE);
    switch (M.page) {
    case PAGE_MAIN:
        switch (c->index) {
        case 0: M.players = 1, go_page(PAGE_NEW_GAME); break;
        case 1: M.players = 2, go_page(PAGE_NEW_GAME); break;
        case 2: show_error("Network games are not", "available in this version", ""); break;
        case 3: M.top_ten = -1, go_page(PAGE_BEST); break;
        case 4: go_page(PAGE_OPTIONS); break;
        case 5: go_page(PAGE_CREDITS); break;
        case 6: M.quit = true; break;
        }
        break;
    case PAGE_NEW_GAME:
        if (c->index == 0) {
            if (!g_settings.names[0][0] || (M.players == 2 && !g_settings.names[1][0]))
                show_error("Player must have a name", "", "");
            else
                M.start = true;
        } else if (c->index == 1 || c->index == 2) {
            if (M.mode != MODE_EDIT) {
                cursor_after_name(g_settings.names[c->index - 1]);
                M.mode = MODE_EDIT;
                input_text_mode(true);
            } else {
                c->target_x = 80;
                M.mode = MODE_IDLE;
                input_text_mode(false);
            }
        } else if (c->index == 3) {
            go_page(PAGE_CUSTOM);
            M.back_page = PAGE_NEW_GAME;
        }
        break;
    case PAGE_OPTIONS:
        if (c->index == 3) go_page(PAGE_KEYS1);
        else if (c->index == 4) go_page(PAGE_KEYS2);
        break;
    case PAGE_KEYS1:
    case PAGE_KEYS2:
        if (M.mode == MODE_EDIT) break;
        c->target_x = 260;
        M.mode = MODE_EDIT; /* the next key pressed is the new one */
        break;
    case PAGE_CUSTOM:
        if (c->index < 0 || c->index >= M.level_count) break;
        snprintf(M.chosen_level, sizeof M.chosen_level, "%s", M.levels[c->index].path);
        M.start = true;
        break;
    case PAGE_BEST: go_page(M.back_page); break;
    default: break;
    }
}

/* Up and down on the custom level list, which scrolls under a cursor kept on the last row. */
static void custom_up(void)
{
    Cursor *c = &M.cursor;
    cursor_up(c);
    if (c->target_y < c->top) c->target_y = c->top, c->index = 0;
    if (c->index > 13) c->target_y += 30;
    load_preview(c->index);
}

static void custom_down(void)
{
    Cursor *c = &M.cursor;
    cursor_down(c);
    if (c->count < c->index) {
        c->target_y = c->count < 14 ? c->count * 30 + c->top : c->top + 450;
        c->index = c->count;
    }
    if (c->index > 14) c->target_y -= 30;
    load_preview(c->index);
}

/* Menu_HandleKey 0x40f940, the WM_CHAR handler 0x410830 and Menu_EditName 0x40fb90 */
static void handle_keys(void)
{
    Settings *s = &g_settings;
    if (M.error_open) {
        if (key_pressed(SDL_SCANCODE_RETURN) || key_pressed(SDL_SCANCODE_ESCAPE)) {
            framebox_free(&M.error);
            M.error_open = false;
        }
        return;
    }
    if (M.mode == MODE_SLIDE_IN || M.mode == MODE_SLIDE_OUT) return;

    /* waiting for a key to bind (Menu_DrawPlayer1Keys) */
    if ((M.page == PAGE_KEYS1 || M.page == PAGE_KEYS2) && M.mode == MODE_EDIT) {
        SDL_Scancode sc = input_first_pressed();
        if (sc == SDL_SCANCODE_ESCAPE) {
            M.cursor.target_x = 80;
            M.mode = MODE_IDLE;
        } else if (sc != SDL_SCANCODE_UNKNOWN && !key_pressed(SDL_SCANCODE_RETURN)) {
            s->keys[M.page - PAGE_KEYS1][M.cursor.index] = sc;
            M.cursor.target_x = 80;
            M.mode = MODE_IDLE;
        }
        return;
    }

    char *name = M.mode == MODE_EDIT ? edited_name() : NULL;
    if (name) {
        for (const char *t = input_text(); *t; t++) {
            size_t n = strlen(name);
            if ((unsigned char)*t >= 32 && (unsigned char)*t < 127 && n < NAME_MAX_LEN) name[n] = *t, name[n + 1] = 0;
        }
        if (key_repeated(SDL_SCANCODE_BACKSPACE) && name[0]) name[strlen(name) - 1] = 0;
        cursor_after_name(name);
    }

    if (key_pressed(SDL_SCANCODE_RETURN) || key_pressed(SDL_SCANCODE_KP_ENTER)) {
        select_item();
        return;
    }
    if (key_repeated(SDL_SCANCODE_LEFT)) change_value(-1);
    if (key_repeated(SDL_SCANCODE_RIGHT)) change_value(1);
    if (key_pressed(SDL_SCANCODE_ESCAPE) && M.page != PAGE_MAIN) {
        if (M.page == PAGE_CREDITS) {
            credits_stop();
            audio_music_play(MUSIC_TITLE);
        }
        if (M.page == PAGE_OPTIONS || M.page == PAGE_KEYS1 || M.page == PAGE_KEYS2) settings_save();
        if (M.mode == MODE_EDIT) M.cursor.target_x = 80;
        go_page(M.back_page);
        return;
    }
    if (M.mode == MODE_EDIT || M.cursor.count < 0) return;
    if (key_repeated(SDL_SCANCODE_UP)) {
        audio_play(SND_MENU_MOVE);
        if (M.page == PAGE_CUSTOM) custom_up();
        else cursor_up(&M.cursor);
    }
    if (key_repeated(SDL_SCANCODE_DOWN)) {
        audio_play(SND_MENU_MOVE);
        if (M.page == PAGE_CUSTOM) custom_down();
        else cursor_down(&M.cursor);
    }
}

/* ---- run ------------------------------------------------------------------------------ */

bool menu_open(int top_ten)
{
    memset(&M, 0, sizeof M);
    if (!image_load(&M.tiles, asset_path("gfx/tiles.png"))) return false;
    cursor_init(&M.cursor);
    M.top_ten = top_ten;
    M.players = 1;
    build_page(top_ten >= 0 ? PAGE_BEST : PAGE_MAIN);
    M.y = 150;
    Cursor *c = &M.cursor;
    if (top_ten < 0) {
        c->target_y = c->top;
        c->target_x = 80;
        c->x = 80;
        c->y = (float)c->top;
    } else {
        c->target_y = c->top;
    }
    M.mode = MODE_FADE_IN;
    return true;
}

void menu_close(void)
{
    if (M.page == PAGE_CREDITS) credits_stop();
    if (M.have_box) framebox_free(&M.box);
    if (M.error_open) framebox_free(&M.error);
    image_free(&M.tiles);
    free(M.levels);
    input_text_mode(false);
    memset(&M, 0, sizeof M);
}

/* Menu_Run 0x40e670 */
MenuResult menu_frame(float dt, MenuChoice *choice)
{
    handle_keys();
    ui_draw_background();
    if (M.page != PAGE_CREDITS && M.have_box) {
        draw_values();
        framebox_draw(&M.box, UI_X0 + BOX_X, (int)M.y, UI_HALF);
    }
    switch (M.mode) {
    case MODE_CREDITS: credits_frame(dt); break;
    case MODE_FADE_IN:
        audio_music_play(MUSIC_TITLE);
        M.mode = MODE_IDLE;
        break;
    case MODE_SLIDE_OUT:
        M.y += dt * UI_SLIDE_SPEED;
        if (M.y > M.box_h + 600 || M.y < 0) {
            audio_play(SND_MENU_IN);
            build_page(M.next_page);
            M.mode = MODE_SLIDE_IN;
        }
        break;
    case MODE_SLIDE_IN:
        M.y -= dt * UI_SLIDE_SPEED;
        if (M.y < M.target_y) {
            M.y = (float)M.target_y;
            M.cursor.y = (float)M.cursor.top;
            M.cursor.target_y = M.cursor.top;
            if (M.cursor.count >= 0) M.cursor.visible = true;
            if (M.page == PAGE_CREDITS) M.mode = credits_start() ? MODE_CREDITS : MODE_IDLE;
            else M.mode = MODE_IDLE;
        }
        break;
    default: break;
    }
    if (M.page == PAGE_CUSTOM && M.mode != MODE_SLIDE_OUT && M.mode != MODE_SLIDE_IN) draw_preview(UI_X0 + 450, 200);
    if (M.mode != MODE_CREDITS) cursor_update(&M.cursor, dt);
    if (M.error_open) framebox_draw(&M.error, UI_X0 + 200, 200, 255);

    if (M.quit) return MENU_QUIT;
    if (M.start) {
        choice->players = M.players;
        snprintf(choice->custom_level, sizeof choice->custom_level, "%s", M.chosen_level);
        return MENU_START_GAME;
    }
    return MENU_RUNNING;
}

void menu_debug_page(int page)
{
    build_page(page);
    M.y = (float)M.target_y;
    M.cursor.y = (float)M.cursor.top;
    M.cursor.target_y = M.cursor.top;
    M.cursor.visible = M.cursor.count >= 0;
    M.mode = page == PAGE_CREDITS && credits_start() ? MODE_CREDITS : MODE_IDLE;
}
