/* Locating the assets directory. */
#ifndef CAPMAN_CLIENT_PATHS_H
#define CAPMAN_CLIENT_PATHS_H

#include <stdbool.h>
#include <stddef.h>

/* Find the assets directory: $CAPMAN_ASSETS, <exe dir>/assets, <exe dir>/../share/capman/assets,
 * ./assets, then the source tree. Returns false if none contains levels/level01.txt. */
bool paths_init(void);

/* Full path of an asset, e.g. asset_path("gfx/tiles.png"). Returns a static buffer that is
 * overwritten by the next call. */
const char *asset_path(const char *rel);

#endif
