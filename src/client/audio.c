#include "client/audio.h"
#include "client/paths.h"

#include <SDL3/SDL.h>
#include <SDL3_mixer/SDL_mixer.h>
#include <stdio.h>

#define CHANNELS 8

static const char *const SOUND_FILES[SND_COUNT] = {
#define X(id, file, channel) file,
    CAPMAN_SOUNDS(X)
#undef X
};
static const int SOUND_CHANNEL[SND_COUNT] = {
#define X(id, file, channel) channel,
    CAPMAN_SOUNDS(X)
#undef X
};
static const char *const MUSIC_FILES[MUSIC_COUNT] = { "titlesong", "gamesong", "credits" };

static MIX_Mixer *g_mixer;
static MIX_Audio *g_sounds[SND_COUNT];
static MIX_Track *g_channels[CHANNELS];
static int g_channel_sound[CHANNELS];
static float g_channel_gain[CHANNELS]; /* the playing sound's own gain, before the sound volume */
static MIX_Track *g_music_track;
static MIX_Audio *g_music;
static int g_music_id = -1;
static int g_sound_volume = 100, g_music_volume = 20;

bool audio_init(void)
{
    if (!MIX_Init()) {
        SDL_Log("MIX_Init: %s", SDL_GetError());
        return false;
    }
    g_mixer = MIX_CreateMixerDevice(SDL_AUDIO_DEVICE_DEFAULT_PLAYBACK, NULL);
    if (!g_mixer) {
        SDL_Log("audio disabled: %s", SDL_GetError());
        MIX_Quit();
        return false;
    }
    for (int i = 0; i < SND_COUNT; i++) {
        char rel[128];
        snprintf(rel, sizeof rel, "sfx/%s.wav", SOUND_FILES[i]);
        g_sounds[i] = MIX_LoadAudio(g_mixer, asset_path(rel), true);
        if (!g_sounds[i]) SDL_Log("sound %s: %s", rel, SDL_GetError());
    }
    for (int i = 0; i < CHANNELS; i++) {
        g_channels[i] = MIX_CreateTrack(g_mixer);
        g_channel_sound[i] = -1;
        g_channel_gain[i] = 1.0f;
    }
    g_music_track = MIX_CreateTrack(g_mixer);
    audio_set_sound_volume(g_sound_volume);
    audio_set_music_volume(g_music_volume);
    return true;
}

void audio_shutdown(void)
{
    if (!g_mixer) return;
    MIX_DestroyMixer(g_mixer); /* also destroys tracks and audio */
    g_mixer = NULL;
    MIX_Quit();
}

void audio_play_ex(SoundId id, int ch, float gain)
{
    if (!g_mixer || id < 0 || id >= SND_COUNT || !g_sounds[id] || ch < 0 || ch >= CHANNELS) return;
    MIX_SetTrackAudio(g_channels[ch], g_sounds[id]);
    g_channel_gain[ch] = gain;
    MIX_SetTrackGain(g_channels[ch], gain * g_sound_volume / VOLUME_MAX);
    MIX_PlayTrack(g_channels[ch], 0);
    g_channel_sound[ch] = id;
}

void audio_play(SoundId id)
{
    if (id >= 0 && id < SND_COUNT) audio_play_ex(id, SOUND_CHANNEL[id], 1.0f);
}

void audio_stop(SoundId id)
{
    if (!g_mixer || id < 0 || id >= SND_COUNT) return;
    int ch = SOUND_CHANNEL[id];
    if (g_channel_sound[ch] == (int)id) MIX_StopTrack(g_channels[ch], 0);
}

void audio_music_play(MusicId id)
{
    if (!g_mixer || id < 0 || id >= MUSIC_COUNT || (int)id == g_music_id) return;
    audio_music_stop();
    char rel[64];
    snprintf(rel, sizeof rel, "music/%s.s3m", MUSIC_FILES[id]);
    g_music = MIX_LoadAudio(g_mixer, asset_path(rel), false);
    if (!g_music) {
        SDL_Log("music %s: %s", rel, SDL_GetError());
        return;
    }
    MIX_SetTrackAudio(g_music_track, g_music);
    SDL_PropertiesID props = SDL_CreateProperties();
    SDL_SetNumberProperty(props, MIX_PROP_PLAY_LOOPS_NUMBER, -1);
    MIX_PlayTrack(g_music_track, props);
    SDL_DestroyProperties(props);
    g_music_id = id;
}

void audio_music_stop(void)
{
    if (!g_mixer || !g_music) return;
    MIX_StopTrack(g_music_track, 0);
    MIX_SetTrackAudio(g_music_track, NULL);
    MIX_DestroyAudio(g_music);
    g_music = NULL;
    g_music_id = -1;
}

/* Each channel's gain is the sound's own gain times the sound volume. (Not MIX_SetTagGain:
 * that overwrites every tagged track's gain, and with it the intro's per-play volumes.) */
void audio_set_sound_volume(int v)
{
    v = SDL_clamp(v, 0, VOLUME_MAX);
    if (v == g_sound_volume) return; /* called every frame */
    g_sound_volume = v;
    if (!g_mixer) return;
    for (int ch = 0; ch < CHANNELS; ch++) MIX_SetTrackGain(g_channels[ch], g_channel_gain[ch] * v / VOLUME_MAX);
}

void audio_set_music_volume(int v)
{
    g_music_volume = SDL_clamp(v, 0, VOLUME_MAX);
    if (g_mixer) MIX_SetTrackGain(g_music_track, (float)g_music_volume / VOLUME_MAX);
}

int audio_sound_volume(void) { return g_sound_volume; }
int audio_music_volume(void) { return g_music_volume; }
