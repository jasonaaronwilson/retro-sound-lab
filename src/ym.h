#ifndef YM_H
#define YM_H

#include <stdint.h>
#include <stdbool.h>

/*
 * YM2612 (OPN2: 6 FM channels) and YM2608 (OPNA: 6 FM + 3 SSG channels)
 * 4-operator FM synthesizer with register-level poke/peek and abstract
 * waveform/ADSR/frequency helpers.
 */

typedef enum {
    YM_TYPE_2612 = 0,
    YM_TYPE_2608 = 1
} YmModel;

typedef struct {
    uint32_t phase;      /* 24-bit phase accumulator */
    float    env_level;  /* 0.0 .. 1.0 */
    int      env_state;  /* 0=ATK, 1=DEC, 2=SUS, 3=REL */
    uint8_t  mul;        /* Frequency multiplier (0=0.5x, 1..15) */
    uint8_t  tl;         /* Total level attenuation (0=loud .. 127=silent) */
    uint8_t  ar;         /* Attack rate (0..31) */
    uint8_t  dr;         /* Decay rate (0..31) */
    uint8_t  sl;         /* Sustain level (0..15) */
    uint8_t  rr;         /* Release rate (0..15) */
    float    last_out;   /* For feedback */
} YmOp;

typedef struct {
    YmModel  model;
    double   sample_rate;
    uint8_t  regs[2][256]; /* Dual-bank register file (Port 0 & Port 1) */

    /* 6 FM channels */
    struct {
        YmOp     ops[4];
        uint16_t fnum;
        uint8_t  block;
        uint8_t  algo;      /* 0..7 */
        uint8_t  feedback;  /* 0..7 */
        uint8_t  pan_lr;    /* bit 7=L, bit 6=R */
        bool     key_on;
        float    fb_prev[2];
    } fm[6];

    /* 3 SSG channels (YM2608 only, voices 6..8) */
    struct {
        uint32_t phase;
        uint32_t lfsr;
        float    env_level;
        int      env_state;
        uint16_t period;
        uint8_t  vol;       /* 0..15 */
        bool     tone_on;
        bool     noise_on;
        bool     gate;
        uint8_t  ar, dr, sl, rr; /* Abstracted ADSR for SSG */
        uint8_t  pan;       /* 0..255 */
    } ssg[3];

    uint8_t master_vol;     /* 0..15 */
    bool    stereo;
    bool    voice_muted[9]; /* Software mixer mute */
    float   scope_v[9][1024];
    int     scope_pos;
} YmChip;

void ym_init(YmChip *ym, YmModel model, double sample_rate);
void ym_reset(YmChip *ym);
int  ym_voice_count(const YmChip *ym); /* 6 for YM2612, 9 for YM2608 */

void    ym_poke(YmChip *ym, int port, uint8_t addr, uint8_t val);
uint8_t ym_peek(const YmChip *ym, int port, uint8_t addr);

/* Abstracted voice controls (v = 0..5 for YM2612, 0..8 for YM2608) */
void   ym_set_voice_freq_hz(YmChip *ym, int v, double hz);
double ym_get_voice_freq_hz(const YmChip *ym, int v);
void   ym_set_voice_gate(YmChip *ym, int v, bool on);
bool   ym_get_voice_gate(const YmChip *ym, int v);
void   ym_set_voice_wave(YmChip *ym, int v, uint8_t sid_wave_bits); /* TRI/SAW/PULSE/NOISE */
void   ym_set_voice_adsr(YmChip *ym, int v, uint8_t a, uint8_t d, uint8_t s, uint8_t r); /* 0..15 */
void   ym_set_voice_pan(YmChip *ym, int v, uint8_t pan); /* 0=L, 128=C, 255=R */
void   ym_set_algo(YmChip *ym, int v, uint8_t algo);
void   ym_set_feedback(YmChip *ym, int v, uint8_t fb);
void   ym_apply_patch(YmChip *ym, int v, int patch_id); /* 0=E-Piano, 1=Handbell, 2=FM Bass, 3=Synth Lead */

void ym_render_stereo(YmChip *ym, float *out_lr, int num_frames);

#endif /* YM_H */
