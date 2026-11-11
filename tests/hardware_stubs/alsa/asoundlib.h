#ifndef LILYGO_TEST_ALSA_ASOUNDLIB_H
#define LILYGO_TEST_ALSA_ASOUNDLIB_H

// Minimal ALSA boundary for deterministic hardware-backend tests. No host
// sound device is opened, enumerated or changed by this implementation.
typedef struct TestMixer snd_mixer_t;
typedef struct TestElement snd_mixer_elem_t;
enum snd_mixer_selem_channel_id_t {
    SND_MIXER_SCHN_FRONT_LEFT = 0,
    SND_MIXER_SCHN_LAST = 1,
};

int snd_mixer_open(snd_mixer_t **, int);
int snd_mixer_close(snd_mixer_t *);
int snd_mixer_attach(snd_mixer_t *, const char *);
int snd_mixer_selem_register(snd_mixer_t *, void *, void *);
int snd_mixer_load(snd_mixer_t *);
snd_mixer_elem_t *snd_mixer_first_elem(snd_mixer_t *);
snd_mixer_elem_t *snd_mixer_elem_next(snd_mixer_elem_t *);
int snd_mixer_selem_is_active(snd_mixer_elem_t *);
unsigned int snd_mixer_selem_get_index(snd_mixer_elem_t *);
const char *snd_mixer_selem_get_name(snd_mixer_elem_t *);
int snd_mixer_selem_has_playback_volume(snd_mixer_elem_t *);
int snd_mixer_selem_has_playback_switch(snd_mixer_elem_t *);
int snd_mixer_selem_has_playback_channel(snd_mixer_elem_t *, snd_mixer_selem_channel_id_t);
int snd_mixer_selem_get_playback_dB_range(snd_mixer_elem_t *, long *, long *);
int snd_mixer_selem_get_playback_volume_range(snd_mixer_elem_t *, long *, long *);
int snd_mixer_selem_get_playback_dB(snd_mixer_elem_t *, snd_mixer_selem_channel_id_t, long *);
int snd_mixer_selem_get_playback_volume(snd_mixer_elem_t *, snd_mixer_selem_channel_id_t, long *);
int snd_mixer_selem_get_playback_switch(snd_mixer_elem_t *, snd_mixer_selem_channel_id_t, int *);
int snd_mixer_selem_set_playback_dB_all(snd_mixer_elem_t *, long, int);
int snd_mixer_selem_set_playback_volume_all(snd_mixer_elem_t *, long);
int snd_mixer_selem_set_playback_switch_all(snd_mixer_elem_t *, int);
int snd_card_next(int *);
int snd_card_get_name(int, char **);

#endif
