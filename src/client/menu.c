#include "client/menu.h"
#include "client/audio.h"
#include "client/credits.h"
#include "client/input.h"
#include "client/paths.h"
#include "client/settings.h"
#include "client/ui.h"
#include "net/discovery.h"
#include "net/enet_host.h"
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
    PAGE_NET_SETTINGS = 5,
    PAGE_MULTI = 6,
    PAGE_GAMES = 8, /* the games found on the LAN */
    PAGE_CREDITS = 10,
    PAGE_CUSTOM = 11,
    PAGE_BEST = 12,
};

/* Menu_Run modes (this+0x68). */
enum { MODE_FADE_IN, MODE_IDLE, MODE_EDIT, MODE_SLIDE_IN, MODE_SLIDE_OUT, MODE_CREDITS };

#define BOX_X 50
#define MAX_CUSTOM 256
#define MAX_FOUND 15
#define QUERY_MS 3000 /* Menu_DrawWaitStart asked for sessions every 3 s */

typedef struct CustomLevel {
    char name[64];
    char path[1024];
} CustomLevel;

static struct {
    int page, next_page, back_page;
    float logo; /* the logo's level, 0..1: faded out on the custom level page */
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
    Image tiles, weapons; /* for the level thumbnail */
    Image thumb;          /* the chosen level at full size, drawn scaled down */
    bool thumb_stale;
    /* error screen (ErrorScreen_ctor 0x4071f0) */
    FrameBox error;
    bool error_open;
    char chosen_level[1024];
    bool level_for_net;      /* the custom level page was opened from the multiplayer page */
    MenuKind kind;
    char join_address[ADDRESS_MAX];
    uint16_t join_port;
    char port_text[6];
    /* LAN games */
    Discovery *finder;
    FoundServer found[MAX_FOUND];
    int found_count;
    uint64_t last_query;
} M;

static const char *const MODE_NAMES[3] = { "COOPERATIVE", "DEATHMATCH", "EATMATCH" };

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
    M.thumb_stale = true; /* built when next drawn: this may run while the menu box is the target */
}

/* The thumbnail. Gfx_LoadThumbnail 0x40b110 draws the level at half size (12 px a tile) at
 * (450, 200): walls in the level's colour, floor everywhere else, capsules left out, mines
 * drawn. Here the same picture is built at full size and scaled to fill the free area right of
 * the list, keeping its proportions, centred on the screen's middle like the list box (the logo
 * is left out on this page). */
#define THUMB_X0 (UI_X0 + BOX_X + 270 + 20) /* right of the custom level list */
#define THUMB_X1 (CANVAS_W - 20)
#define THUMB_Y0 90 /* 420 px high at most, centred on y 300 */
#define THUMB_Y1 510

static void build_thumb(void)
{
    const LevelData *lv = &M.preview;
    M.thumb_stale = false;
    if (M.thumb.tex && (M.thumb.w != lv->w * TILE_SIZE || M.thumb.h != lv->h * TILE_SIZE)) image_free(&M.thumb);
    if (!M.thumb.tex && !image_create_target(&M.thumb, lv->w * TILE_SIZE, lv->h * TILE_SIZE)) return;
    image_set_smooth(&M.thumb, true);
    video_set_target(&M.thumb);
    for (int r = 0; r < lv->h; r++)
        for (int q = 0; q < lv->w; q++) {
            int t = lv->tiles[r][q], dx = q * TILE_SIZE, dy = r * TILE_SIZE;
            if (tile_is_wall((uint8_t)t)) {
                video_blit(&M.tiles, t * TILE_SIZE, M.preview_color * TILE_SIZE, TILE_SIZE, TILE_SIZE, dx, dy);
                continue;
            }
            video_blit(&M.tiles, 0, 0, TILE_SIZE, TILE_SIZE, dx, dy); /* floor */
            if (t == TILE_MINE) video_blit(&M.weapons, 216, 120, TILE_SIZE, TILE_SIZE, dx, dy);
        }
    video_set_target(NULL);
}

static void draw_preview(void)
{
    if (!M.have_preview) return;
    if (M.thumb_stale) build_thumb();
    if (!M.thumb.tex) return;
    float k = SDL_min((float)(THUMB_X1 - THUMB_X0) / M.thumb.w, (float)(THUMB_Y1 - THUMB_Y0) / M.thumb.h);
    int w = (int)(M.thumb.w * k), h = (int)(M.thumb.h * k);
    video_blit_scaled(&M.thumb, 0, 0, M.thumb.w, M.thumb.h, (THUMB_X0 + THUMB_X1 - w) / 2, (THUMB_Y0 + THUMB_Y1 - h) / 2, w,
                      h, 255);
}

/* ---- pages ---------------------------------------------------------------------------- */

/* the controls pages: key and gamepad columns, rows 6 and 7 choose the gamepad and stick */
#define KEY_X       205
#define PAD_X       355
#define ROW_PAD     6
#define ROW_STICK   7

static void text(int x, int y, const char *s) { font_draw(&g_font, x, y, s, true); }

static void esc_line(void) { text(M.box_w / 2 - 65, M.box_h - 19, "ESC GOES BACK"); }

/* Menu_BuildPage 0x40d740 */
static void build_page(int page)
{
    int w = 280, h = 285;
    M.target_y = 150;
    switch (page) {
    case PAGE_MAIN: w = 280, h = 285; break;
    case PAGE_NEW_GAME: w = 400, h = M.players == 1 ? 190 : 220; break; /* see new_game_row */
    case PAGE_OPTIONS: w = 340, h = 310; break; /* one row more than the original */
    case PAGE_KEYS1:
    case PAGE_KEYS2: w = 520, h = 350; break; /* wider and taller than the original: gamepads */
    case PAGE_CUSTOM:
    case PAGE_GAMES: w = 270, h = 500, M.target_y = 50; break;
    case PAGE_MULTI: w = 400, h = 380; break;
    case PAGE_NET_SETTINGS: w = 550, h = 230; break;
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
        c->count = M.players == 1 ? 2 : 3, c->top = 205;
        M.back_page = PAGE_MAIN;
        M.chosen_level[0] = 0;
        text(w / 2 - 70, 5, "START NEW GAME");
        esc_line();
        text(70, 60, "START GAME");
        text(70, 90, "PLAYER 1 NAME:");
        if (M.players == 2) text(70, 120, "PLAYER 2 NAME:");
        text(70, M.players == 2 ? 150 : 120, "SELECT CUSTOM LEVEL");
        break;
    case PAGE_OPTIONS:
        c->count = 6, c->top = 205;
        M.back_page = PAGE_MAIN;
        text(w / 2 - 35, 5, "OPTIONS");
        esc_line();
        text(70, 60, "SCALING:"); /* the original's COLOR DEPTH */
        text(70, 90, "SOUND VOLUME:");
        text(70, 120, "MUSIC VOLUME:");
        text(70, 150, "PLAYER 1 CONTROLS");
        text(70, 180, "PLAYER 2 CONTROLS");
        text(70, 210, "SHOW BLOOD:");
        text(70, 240, "FULLSCREEN:");
        break;
    case PAGE_KEYS1:
    case PAGE_KEYS2:
        c->count = 7, c->top = 205;
        M.back_page = PAGE_OPTIONS;
        text(w / 2 - 85, 5, page == PAGE_KEYS1 ? "PLAYER 1 CONTROLS" : "PLAYER 2 CONTROLS");
        esc_line();
        text(KEY_X, 34, "KEY");
        text(PAD_X, 34, "GAMEPAD");
        text(70, 60, "MOVE UP:");
        text(70, 90, "MOVE DOWN:");
        text(70, 120, "MOVE LEFT:");
        text(70, 150, "MOVE RIGHT:");
        text(70, 180, "FIRE:");
        text(70, 210, "USE SPECIAL:");
        text(70, 240, "GAMEPAD:");
        text(70, 270, "LEFT STICK:");
        break;
    case PAGE_MULTI:
        c->count = 8, c->top = 205;
        M.back_page = PAGE_MAIN;
        text(w / 2 - 80, 5, "MULTIPLAYER GAME");
        esc_line();
        text(70, 60, "CREATE NEW GAME");
        text(70, 90, "JOIN EXISTING GAME");
        text(70, 120, "GAMETYPE:");
        text(70, 150, "GAME NAME:");
        text(70, 180, "LOCAL PLAYERS:");
        text(70, 210, "PLAYER 1 NAME:");
        text(70, 240, "PLAYER 2 NAME:");
        text(70, 270, "CHOOSE CUSTOM LEVEL");
        text(70, 300, "NETWORK SETTINGS/OPTIONS");
        break;
    case PAGE_NET_SETTINGS:
        /* the original's connection type, modem, dial number and COM port rows are gone */
        c->count = 4, c->top = 205;
        M.back_page = PAGE_MULTI;
        snprintf(M.port_text, sizeof M.port_text, "%d", g_settings.net_port);
        text(w / 2 - 80, 5, "NETWORK SETTINGS");
        esc_line();
        text(70, 60, "IP ADDRESS / DOMAIN:");
        text(70, 90, "PORT NUMBER:");
        text(70, 120, "BUGS IN MULTIPLAYER GAME:");
        text(70, 150, "DEATHMATCH NEW LEVEL IN:");
        text(70, 180, "JOIN PASSWORD:"); /* new: capman-server --password */
        break;
    case PAGE_GAMES: {
        static const char *const TITLES[3] = { "CO-OP GAMES:", "DEATHMATCH GAMES:", "EATMATCH GAMES:" };
        static const int TX[3] = { 60, 85, 75 };
        c->top = 75, c->wrap = false;
        c->count = -1;
        M.back_page = PAGE_MULTI;
        M.found_count = 0;
        M.last_query = 0;
        if (!M.finder) {
            char err[128];
            M.finder = discovery_finder(err, sizeof err);
            if (!M.finder) SDL_Log("LAN search: %s", err);
        }
        text(w / 2 - TX[g_settings.net_mode], 5, TITLES[g_settings.net_mode]);
        esc_line();
        break;
    }
    case PAGE_CUSTOM:
        c->top = 75, c->wrap = false;
        scan_levels();
        c->count = M.level_count - 1;
        M.back_page = M.level_for_net ? PAGE_MULTI : PAGE_NEW_GAME;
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
    if (M.page == PAGE_GAMES && M.finder) {
        discovery_close(M.finder);
        M.finder = NULL;
    }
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
        framebox_clear(&M.box, 220, 90, 365, M.players == 2 ? 135 : 105);
        text(220, 90, g_settings.names[0]);
        if (M.players == 2) text(220, 120, g_settings.names[1]);
        break;
    case PAGE_OPTIONS:
        framebox_clear(&M.box, 210, 60, M.box_w - 24, 135);
        text(210, 60, FILTER_LABELS[video_get_filter()]);
        snprintf(buf, sizeof buf, "%d  ", g_settings.sound_volume);
        text(210, 90, g_settings.sound_volume ? buf : "NO SOUND");
        snprintf(buf, sizeof buf, "%d  ", g_settings.music_volume);
        text(210, 120, g_settings.music_volume ? buf : "NO MUSIC");
        framebox_clear(&M.box, 210, 210, 245, 255);
        text(210, 210, g_settings.blood ? "YES" : "NO");
        text(210, 240, g_settings.fullscreen ? "YES" : "NO"); /* F11 changes it too */
        break;
    case PAGE_KEYS1:
    case PAGE_KEYS2: {
        const Settings *st = &g_settings;
        int p = M.page - PAGE_KEYS1;
        framebox_clear(&M.box, KEY_X, 60, M.box_w - 24, 296);
        framebox_clear(&M.box, 24, 296, M.box_w - 24, 322); /* the binding hint */
        for (int a = 0; a < ACT_COUNT; a++) {
            text(KEY_X, 60 + a * 30, key_name(st->keys[p][a]));
            text(PAD_X, 60 + a * 30, st->pad[p] ? pad_button_name(st->pad_buttons[p][a]) : "-");
        }
        if (st->pad[p]) snprintf(buf, sizeof buf, "%d%s", st->pad[p], pad_connected(st->pad[p]) ? "" : " - NOT CONNECTED");
        text(KEY_X, 240, st->pad[p] ? buf : "NONE");
        text(KEY_X, 270, st->pad_stick[p] ? "MOVES" : "OFF  ");
        if (M.mode == MODE_EDIT) text(M.box_w / 2 - 155, 300, "PRESS A KEY OR A GAMEPAD BUTTON");
        break;
    }
    case PAGE_MULTI: {
        const Settings *st = &g_settings;
        framebox_clear(&M.box, 220, 120, 385, 255);
        text(220, 120, MODE_NAMES[st->net_mode]);
        text(220, 150, st->net_game_name);
        text(220, 180, st->net_local_players == 2 ? "2" : "1");
        text(220, 210, st->names[0]);
        text(220, 240, st->names[1]);
        framebox_clear(&M.box, 270, 270, 385, 285);
        if (M.chosen_level[0]) text(270, 270, "*");
        break;
    }
    case PAGE_NET_SETTINGS: {
        const Settings *st = &g_settings;
        framebox_clear(&M.box, 280, 60, 530, 105);
        text(280, 60, st->net_address[0] ? st->net_address : "SEARCH GAMES");
        text(280, 90, M.port_text);
        framebox_clear(&M.box, 330, 120, 410, 165);
        text(330, 120, st->net_bugs ? "YES" : "NO");
        snprintf(buf, sizeof buf, "%d mins", st->net_dm_minutes);
        text(330, 150, buf);
        framebox_clear(&M.box, 280, 180, 530, 195);
        if (st->net_password[0] || M.cursor.index == 4) { /* hidden, as asterisks */
            size_t n = strlen(st->net_password);
            memset(buf, '*', n);
            buf[n] = 0;
            text(280, 180, buf);
        } else text(280, 180, "NONE");
        break;
    }
    case PAGE_GAMES: {
        framebox_clear(&M.box, 25, 25, 245, 475);
        int first = M.cursor.visible && M.cursor.index > 14 ? M.cursor.index - 14 : 0;
        for (int row = 0; row < 15 && first + row < M.found_count; row++) {
            const char *name = M.found[first + row].info.name;
            if (strlen(name) < 18) snprintf(buf, sizeof buf, "%s", name);
            else snprintf(buf, sizeof buf, "%.15s..", name);
            text(70, 30 + row * 30, buf);
        }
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
    if (M.error_open || !framebox_create(&M.error, 400, 200, WALL_RED, true)) return;
    audio_play(SND_ERROR);
    framebox_begin(&M.error);
    const char *lines[3] = { l1, l2, l3 };
    for (int i = 0; i < 3; i++) text((40 - (int)strlen(lines[i])) * 5, 80 + i * 20, lines[i]);
    text(165, 30, "ERROR !");
    text(85, 160, "PRESS ENTER TO CONTINUE");
    framebox_end();
    M.error_open = true;
}

void menu_show_error(const char *l1, const char *l2, const char *l3) { show_error(l1, l2, l3); }

/* START NEW GAME's rows: start, player 1 name, player 2 name, custom level. The original shows
 * player 2's name for a 1-player game too; here that row is left out, and the cursor index
 * skips it. */
static int new_game_row(int index) { return M.players == 1 && index >= 2 ? index + 1 : index; }

/* A text field the cursor is on: where it is drawn (box x), its buffer and its length. */
typedef struct Field {
    char *text;
    size_t max; /* characters */
    int x;
    bool digits;
} Field;

static bool edited_field(Field *f)
{
    int i = M.cursor.index;
    Settings *st = &g_settings;
    *f = (Field){ NULL, NAME_MAX_LEN, 220, false };
    if (M.page == PAGE_NEW_GAME && (new_game_row(i) == 1 || new_game_row(i) == 2)) f->text = st->names[i - 1];
    else if (M.page == PAGE_MULTI && i == 3) f->text = st->net_game_name;
    else if (M.page == PAGE_MULTI && (i == 5 || i == 6)) f->text = st->names[i - 5];
    else if (M.page == PAGE_NET_SETTINGS && i == 0) *f = (Field){ st->net_address, 25, 280, false };
    else if (M.page == PAGE_NET_SETTINGS && i == 1) *f = (Field){ M.port_text, 5, 280, true };
    else if (M.page == PAGE_NET_SETTINGS && i == 4) *f = (Field){ st->net_password, 24, 280, false };
    return f->text != NULL;
}

/* 0x4109f0 / 0x410950: move the cursor behind the text being edited. */
static void cursor_after(const Field *f) { M.cursor.target_x = BOX_X + f->x + 10 + (int)strlen(f->text) * 10; }

/* Leaving a text field. */
static void field_done(void)
{
    if (M.page == PAGE_NET_SETTINGS && M.cursor.index == 1) {
        int port = SDL_atoi(M.port_text);
        if (port >= 1 && port <= 65535) g_settings.net_port = port;
        snprintf(M.port_text, sizeof M.port_text, "%d", g_settings.net_port);
    }
}

static void apply_volumes(void)
{
    audio_set_sound_volume(g_settings.sound_volume);
    audio_set_music_volume(g_settings.music_volume);
}

/* Menu_ChangeValue 0x40fc60 */
static void change_value(int dir)
{
    Settings *s = &g_settings;
    if (M.page == PAGE_MULTI) { /* 0x40fc60, page 6 */
        if (M.cursor.index == 2) s->net_mode = (s->net_mode + 3 + dir) % 3;
        if (M.cursor.index == 4) s->net_local_players = s->net_local_players == 1 ? 2 : 1;
        return;
    }
    if (M.page == PAGE_NET_SETTINGS) { /* page 5 */
        if (M.cursor.index == 2) s->net_bugs = !s->net_bugs;
        if (M.cursor.index == 3) {
            s->net_dm_minutes += 2 * dir;
            if (s->net_dm_minutes < 2) s->net_dm_minutes = 30;
            if (s->net_dm_minutes > 30) s->net_dm_minutes = 2;
        }
        return;
    }
    if ((M.page == PAGE_KEYS1 || M.page == PAGE_KEYS2) && M.mode != MODE_EDIT) {
        int p = M.page - PAGE_KEYS1;
        if (M.cursor.index == ROW_PAD) s->pad[p] = (s->pad[p] + PAD_MAX + 1 + dir) % (PAD_MAX + 1);
        if (M.cursor.index == ROW_STICK) s->pad_stick[p] = !s->pad_stick[p];
        return;
    }
    if (M.page != PAGE_OPTIONS) return;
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
    case 6:
        video_toggle_fullscreen();
        s->fullscreen = !s->fullscreen;
        break;
    }
}

/* Menu_Select 0x40ff00 */
static void select_item(void)
{
    Cursor *c = &M.cursor;
    audio_play(SND_MENU_CHOOSE);
    Field f;
    if (edited_field(&f)) { /* Enter starts and ends editing */
        if (M.mode != MODE_EDIT) {
            cursor_after(&f);
            M.mode = MODE_EDIT;
            input_text_mode(true);
        } else {
            field_done();
            c->target_x = 80;
            M.mode = MODE_IDLE;
            input_text_mode(false);
        }
        return;
    }
    switch (M.page) {
    case PAGE_MAIN:
        switch (c->index) {
        case 0: M.players = 1, go_page(PAGE_NEW_GAME); break;
        case 1: M.players = 2, go_page(PAGE_NEW_GAME); break;
        case 2:
            M.chosen_level[0] = 0;
            go_page(PAGE_MULTI);
            break;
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
                M.kind = MENU_LOCAL, M.start = true;
        } else if (new_game_row(c->index) == 3) {
            M.level_for_net = false;
            go_page(PAGE_CUSTOM);
        }
        break;
    case PAGE_MULTI: {
        const Settings *st = &g_settings;
        if (c->index == 0) { /* CREATE NEW GAME */
            if (!st->net_game_name[0]) show_error("New Game must have a name", "", "");
            else if (!st->names[0][0] || (st->net_local_players == 2 && !st->names[1][0]))
                show_error("Player must have a name", "", "");
            else M.kind = MENU_HOST, M.start = true;
        } else if (c->index == 1) { /* JOIN EXISTING GAME */
            if (!st->names[0][0] || (st->net_local_players == 2 && !st->names[1][0]))
                show_error("Player must have a name", "", "");
            else if (!st->net_address[0]) go_page(PAGE_GAMES);
            else if (!net_parse_address(st->net_address, M.join_address, sizeof M.join_address, &M.join_port,
                                        (uint16_t)st->net_port))
                show_error("Can't make connection", "Check your network settings", "");
            else M.kind = MENU_JOIN, M.start = true;
        } else if (c->index == 2 || c->index == 4) {
            change_value(1);
        } else if (c->index == 7) {
            M.level_for_net = true;
            go_page(PAGE_CUSTOM);
        } else if (c->index == 8) {
            go_page(PAGE_NET_SETTINGS);
        }
        break;
    }
    case PAGE_NET_SETTINGS:
        if (c->index >= 2) change_value(1);
        break;
    case PAGE_GAMES:
        if (c->index < 0 || c->index >= M.found_count) break;
        snprintf(M.join_address, sizeof M.join_address, "%s", M.found[c->index].address);
        M.join_port = M.found[c->index].info.port;
        M.kind = MENU_JOIN;
        M.start = true;
        break;
    case PAGE_OPTIONS:
        if (c->index == 3) go_page(PAGE_KEYS1);
        else if (c->index == 4) go_page(PAGE_KEYS2);
        else if (c->index == 6) change_value(1); /* FULLSCREEN (new): Enter toggles it too */
        break;
    case PAGE_KEYS1:
    case PAGE_KEYS2:
        if (M.mode == MODE_EDIT) break;
        if (c->index >= ROW_PAD) {
            change_value(1);
            break;
        }
        c->target_x = KEY_X - 30;
        M.mode = MODE_EDIT; /* the next key or button pressed is the new one */
        break;
    case PAGE_CUSTOM:
        if (c->index < 0 || c->index >= M.level_count) break;
        snprintf(M.chosen_level, sizeof M.chosen_level, "%s", M.levels[c->index].path);
        if (M.level_for_net) go_page(PAGE_MULTI); /* hosted with CREATE NEW GAME */
        else M.kind = MENU_LOCAL, M.start = true;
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
    if (M.page == PAGE_CUSTOM) load_preview(c->index);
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
    if (M.page == PAGE_CUSTOM) load_preview(c->index);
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
        int pad, button;
        if (pad_first_pressed(&pad, &button)) { /* Start cancels: it is the pause button */
            if (button != SDL_GAMEPAD_BUTTON_START) s->pad_buttons[M.page - PAGE_KEYS1][M.cursor.index] = button;
            M.cursor.target_x = 80;
            M.mode = MODE_IDLE;
            return;
        }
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

    Field f;
    if (M.mode == MODE_EDIT && edited_field(&f)) {
        for (const char *t = input_text(); *t; t++) {
            size_t n = strlen(f.text);
            unsigned char ch = (unsigned char)*t;
            bool ok = f.digits ? ch >= '0' && ch <= '9' : ch >= 32 && ch < 127;
            if (ok && n < f.max) f.text[n] = *t, f.text[n + 1] = 0;
        }
        if (key_repeated(SDL_SCANCODE_BACKSPACE) && f.text[0]) f.text[strlen(f.text) - 1] = 0;
        cursor_after(&f);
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
        if (M.page == PAGE_OPTIONS || M.page == PAGE_KEYS1 || M.page == PAGE_KEYS2 || M.page == PAGE_MULTI ||
            M.page == PAGE_NET_SETTINGS)
            settings_save();
        if (M.mode == MODE_EDIT) {
            field_done();
            M.cursor.target_x = 80;
        }
        go_page(M.back_page);
        return;
    }
    if (M.mode == MODE_EDIT || M.cursor.count < 0) return;
    if (key_repeated(SDL_SCANCODE_UP)) {
        audio_play(SND_MENU_MOVE);
        if (M.page == PAGE_CUSTOM || M.page == PAGE_GAMES) custom_up();
        else cursor_up(&M.cursor);
    }
    if (key_repeated(SDL_SCANCODE_DOWN)) {
        audio_play(SND_MENU_MOVE);
        if (M.page == PAGE_CUSTOM || M.page == PAGE_GAMES) custom_down();
        else cursor_down(&M.cursor);
    }
}

/* ---- run ------------------------------------------------------------------------------ */

bool menu_open(int top_ten)
{
    memset(&M, 0, sizeof M);
    M.logo = 1;
    input_set_pad_nav(PAD_NAV_MENU);
    if (!image_load(&M.tiles, asset_path("gfx/tiles.png")) || !image_load(&M.weapons, asset_path("gfx/weapons.png")))
        return false;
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
    image_free(&M.weapons);
    image_free(&M.thumb);
    free(M.levels);
    discovery_close(M.finder);
    input_text_mode(false);
    memset(&M, 0, sizeof M);
}

/* The query goes to the LAN and to this computer, so a game here answers twice: once from a
 * LAN address and once from 127.0.0.1. */
static bool same_game(const FoundServer *a, const FoundServer *b)
{
    if (a->info.port != b->info.port) return false;
    if (strcmp(a->address, b->address) == 0) return true;
    bool loop = strncmp(a->address, "127.", 4) == 0 || strncmp(b->address, "127.", 4) == 0;
    return loop && strcmp(a->info.name, b->info.name) == 0;
}

/* The games page: ask the LAN every few seconds, list the games of the chosen type, and show
 * the one under the cursor. */
static void poll_games(void)
{
    uint64_t now = SDL_GetTicks();
    if (M.finder && (M.last_query == 0 || now - M.last_query >= QUERY_MS)) {
        discovery_query(M.finder);
        M.last_query = now;
    }
    FoundServer fs;
    while (M.finder && discovery_found(M.finder, &fs)) {
        if (fs.info.mode != g_settings.net_mode) continue;
        int i = 0;
        while (i < M.found_count && !same_game(&M.found[i], &fs)) i++;
        if (i == M.found_count) {
            if (M.found_count == MAX_FOUND) continue;
            M.found_count++;
        }
        M.found[i] = fs; /* new, or fresh player count and level */
    }
    Cursor *c = &M.cursor;
    c->count = M.found_count - 1;
    if (M.mode == MODE_IDLE && c->count >= 0 && !c->visible) {
        c->visible = true;
        c->index = 0;
        c->target_y = c->top;
        c->y = (float)c->top;
    }
    if (c->index < 0 || c->index >= M.found_count) return;
    const FoundServer *f = &M.found[c->index];
    char buf[64];
    int x = UI_X0 + 350, y = 200;
    font_draw(&g_font, x, y, f->info.name, true);
    snprintf(buf, sizeof buf, "PLAYERS: %d/%d", f->info.players, f->info.max_players);
    font_draw(&g_font, x, y + 20, buf, true);
    if (f->info.level[0]) {
        snprintf(buf, sizeof buf, "LEVEL: %s", f->info.level);
        font_draw(&g_font, x, y + 40, buf, true);
    }
    snprintf(buf, sizeof buf, "%s:%u", f->address, f->info.port);
    font_draw(&g_font, x, y + 60, buf, true);
}

#define LOGO_FADE_SPEED 3.0f /* per second: about as long as a page's slide out */

/* Menu_Run 0x40e670 */
MenuResult menu_frame(float dt, MenuChoice *choice)
{
    handle_keys();
    /* No logo on the custom level page: the thumbnail has the room. It fades while the box slides
     * out towards that page, and back while it slides out of it. */
    int logo_page = M.mode == MODE_SLIDE_OUT ? M.next_page : M.page;
    float logo_target = logo_page == PAGE_CUSTOM ? 0.0f : 1.0f;
    if (M.logo < logo_target) M.logo = SDL_min(M.logo + dt * LOGO_FADE_SPEED, logo_target);
    else M.logo = SDL_max(M.logo - dt * LOGO_FADE_SPEED, logo_target);
    ui_draw_background_plain();
    ui_draw_logo(M.logo);
    if (M.page != PAGE_CREDITS && M.have_box) {
        draw_values();
        framebox_draw(&M.box, UI_X0 + BOX_X, (int)M.y, UI_HALF);
    }
    switch (M.mode) {
    case MODE_CREDITS: credits_frame(dt); break;
    case MODE_FADE_IN:
        audio_music_stop(); /* Menu_Run starts the title song afresh, even if it is playing */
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
    if (M.page == PAGE_CUSTOM && M.mode != MODE_SLIDE_OUT && M.mode != MODE_SLIDE_IN) draw_preview();
    if (M.page == PAGE_GAMES && M.mode != MODE_SLIDE_OUT) poll_games();
    if (M.mode != MODE_CREDITS) cursor_update(&M.cursor, dt);
    /* stronger than the other windows (UI_HALF): it usually covers the menu box, whose text
     * would show through its own */
    if (M.error_open) framebox_draw(&M.error, UI_X0 + 200, 200, 204);

    if (M.quit) return MENU_QUIT;
    if (M.start) {
        choice->kind = M.kind;
        choice->players = M.kind == MENU_LOCAL ? M.players : g_settings.net_local_players;
        snprintf(choice->custom_level, sizeof choice->custom_level, "%s", M.chosen_level);
        snprintf(choice->address, sizeof choice->address, "%s", M.join_address);
        choice->port = M.kind == MENU_JOIN ? M.join_port : (uint16_t)g_settings.net_port;
        settings_save();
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
