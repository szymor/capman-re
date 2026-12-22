/* Audio: S3M music and sound effects through SDL3_mixer. */
#ifndef CAPMAN_CLIENT_AUDIO_H
#define CAPMAN_CLIENT_AUDIO_H

#include "sim/sound_ids.h"

#include <stdbool.h>

typedef enum MusicId { MUSIC_TITLE, MUSIC_GAME, MUSIC_CREDITS, MUSIC_COUNT } MusicId;

#define VOLUME_MAX 64 /* as in the original (MIDAS volume scale) */

/* Returns false if audio is unavailable; the other functions are then no-ops. */
bool audio_init(void);
void audio_shutdown(void);

void audio_play(SoundId id);
void audio_stop(SoundId id); /* stops every playing instance (used for the fuse sound) */
void audio_music_play(MusicId id);
void audio_music_stop(void);

void audio_set_sound_volume(int v); /* 0..VOLUME_MAX */
void audio_set_music_volume(int v);
int audio_sound_volume(void);
int audio_music_volume(void);

#endif
