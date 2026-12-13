#ifndef RACK_H
#define RACK_H

#include "sid.h"
#include "ym.h"
#include <stdint.h>
#include <stdbool.h>

#define RACK_MAX_CHIPS 8
#define RACK_SCOPE_LEN SID_SCOPE_LEN

typedef enum {
    CHIP_SID = 0,
    CHIP_YM2612,
    CHIP_YM2608
} ChipType;

typedef enum {
    CH_ROUTE_MONO = 0,
    CH_ROUTE_LEFT,
    CH_ROUTE_RIGHT
} ChipRoute;

typedef struct {
    ChipType  type;
    ChipRoute route;
    SidChip   sid;
    YmChip    ym;
} ChipSlot;

typedef struct {
    int       num_chips;
    ChipSlot  chips[RACK_MAX_CHIPS];
    double    sample_rate;
    uint8_t   master_vol;   /* 0..15 */
    bool      stereo;

    /* Mixed rack oscilloscope buffer for GUI & FFT */
    float     scope_l[RACK_SCOPE_LEN];
    float     scope_r[RACK_SCOPE_LEN];
    int       scope_pos;

    /* Simulated metronome click generator */
    float     metro_env;
    double    metro_phase;
    double    metro_freq;
} SoundRack;

void rack_init(SoundRack *rack, double sample_rate);
void rack_reset(SoundRack *rack);

/* Configure chips */
void rack_set_single(SoundRack *rack, ChipType type, ChipRoute route);
void rack_set_multi(SoundRack *rack, int count, ChipType type); /* 2+ -> L/R alternating */
void rack_set_slot(SoundRack *rack, int idx, ChipType type, ChipRoute route);

const char *chip_type_name(ChipType t);
const char *chip_route_name(ChipRoute r);

/* Total voices across all chips in rack */
int  rack_total_voices(const SoundRack *rack);
/* Map global voice index (0-based) -> chip index & local voice index */
bool rack_map_voice(const SoundRack *rack, int global_v, int *out_chip, int *out_local_v);

/* Abstracted cross-chip voice & global controls */
void   rack_set_vol(SoundRack *rack, uint8_t vol);
void   rack_set_stereo(SoundRack *rack, bool enabled);
void   rack_set_voice_freq_hz(SoundRack *rack, int global_v, double hz);
double rack_get_voice_freq_hz(const SoundRack *rack, int global_v);
void   rack_set_voice_gate(SoundRack *rack, int global_v, bool on);
bool   rack_get_voice_gate(const SoundRack *rack, int global_v);
void   rack_set_voice_wave(SoundRack *rack, int global_v, uint8_t sid_wave_bits);
void   rack_set_voice_adsr(SoundRack *rack, int global_v, uint8_t a, uint8_t d, uint8_t s, uint8_t r);
void   rack_set_voice_pan(SoundRack *rack, int global_v, uint8_t pan);
void   rack_set_voice_muted(SoundRack *rack, int global_v, bool muted);
bool   rack_is_voice_muted(const SoundRack *rack, int global_v);
void   rack_silence_all(SoundRack *rack);
void   rack_trigger_metronome(SoundRack *rack, bool accent);

/* Render mixed stereo output for all chips in the rack */
void rack_render_stereo(SoundRack *rack, float *out_lr, int num_frames);

#endif /* RACK_H */
