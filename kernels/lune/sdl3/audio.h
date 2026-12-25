#ifndef AUDIO_H
#define AUDIO_H

#include <stdint.h>
#include "engine.h"

int  audio_init(const char *srp_pac_path);
void audio_shutdown(void);
void audio_on_sound(int kind, const char *name, int arg);
void audio_pump(void);
const char *audio_bgm_name(void);
uint64_t audio_bgm_pos_frames(void);
void audio_restore_bgm(const char *name, uint64_t pos_frames);
void audio_set_user_volume(int idx, int vol100);
void audio_set_hse_on(const int on[8]);
void audio_set_vp_cfg(const int mode[3], const int vol[3]);
void audio_set_chara_vol(const int vol[8]);
int  audio_voice_active(void);
/* raw PCM injection for G20/012c movie playback (44.1kHz stereo S16) */
void audio_movie_push(const int16_t *pcm, int frames);
void audio_movie_clear(void);
void audio_movie_end(void);

#endif
