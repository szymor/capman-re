#include "client/paths.h"

#include <SDL3/SDL.h>
#include <stdio.h>

static char g_assets[1024];

static bool try_dir(const char *dir)
{
    char probe[1100];
    snprintf(probe, sizeof probe, "%s/levels/level01.txt", dir);
    SDL_PathInfo info;
    if (!SDL_GetPathInfo(probe, &info) || info.type != SDL_PATHTYPE_FILE) return false;
    snprintf(g_assets, sizeof g_assets, "%s", dir);
    return true;
}

bool paths_init(void)
{
    const char *env = SDL_getenv("CAPMAN_ASSETS");
    if (env && try_dir(env)) return true;

    const char *base = SDL_GetBasePath(); /* ends with a separator */
    if (base) {
        char dir[1024];
        snprintf(dir, sizeof dir, "%sassets", base);
        if (try_dir(dir)) return true;
        snprintf(dir, sizeof dir, "%s../share/capman/assets", base);
        if (try_dir(dir)) return true;
    }
    if (try_dir("assets")) return true;
#ifdef CAPMAN_SOURCE_ASSETS
    if (try_dir(CAPMAN_SOURCE_ASSETS)) return true;
#endif
    return false;
}

const char *asset_path(const char *rel)
{
    static char buf[1200];
    snprintf(buf, sizeof buf, "%s/%s", g_assets, rel);
    return buf;
}
