#ifndef SID_H
#define SID_H

#include <stdint.h>
#include <stdbool.h>

/*
 * Retro Sound Lab - Stereo SID+ Register Map ($D400 - $D420)
 *
 * Based on the MOS 6581/8580 SID chip ($D400-$D418) with stereo extensions
 * at $D41D-$D420.
 */

#define SID_BASE_ADDR   0xD400
#define SID_NUM_REGS    33      /* $D400 .. $D420 */
#define SID_CLOCK_PAL   985248.0

/* Control register bits ($D404, $D40B, $D412) */
#define SID_CTRL_GATE   0x01
#define SID_CTRL_SYNC   0x02
#define SID_CTRL_RING   0x04
#define SID_CTRL_TEST   0x08
#define SID_CTRL_TRI    0x10
#define SID_CTRL_SAW    0x20
#define SID_CTRL_PULSE  0x40
#define SID_CTRL_NOISE  0x80

/* Filter mode bits ($D418) */
#define SID_FILT_LP     0x10
#define SID_FILT_BP     0x20
#define SID_FILT_HP     0x40
#define SID_FILT_3OFF   0x80

typedef enum {
    ENV_ATTACK = 0,
    ENV_DECAY,
    ENV_SUSTAIN,
    ENV_RELEASE
} SidEnvState;

typedef struct {
    uint32_t phase;         /* 24-bit phase accumulator */
    uint32_t lfsr;          /* 23-bit noise shift register */
    uint8_t  prev_msb;      /* For hard sync & noise clocking */
    float    env_level;     /* 0.0 .. 1.0 */
    SidEnvState env_state;
    uint8_t  prev_gate;
    float    last_out;      /* Normalized -1.0 .. 1.0 for UI/sync */
} SidVoiceState;

typedef struct {
    /* Raw register file ($D400..$D420) */
    uint8_t regs[SID_NUM_REGS];

    /* Voice internal states */
    SidVoiceState voices[3];

    /* State-variable filter internals (Left & Right for stereo) */
    float filt_lp_l, filt_bp_l;
    float filt_lp_r, filt_bp_r;

    /* Sample rate */
    double sample_rate;

    /* Oscilloscope ring buffer for GUI visualization */
    #define SID_SCOPE_LEN 1024
    float scope_l[SID_SCOPE_LEN];
    float scope_r[SID_SCOPE_LEN];
    float scope_v[3][SID_SCOPE_LEN];
    int   scope_pos;

    /* Software mixer mute (does not affect registers/envelopes/sync) */
    bool     voice_muted[3];

    /* Demo sequencer state */
    bool     demo_playing;
    double   demo_timer;
    int      demo_step;
} SidChip;

void sid_init(SidChip *sid, double sample_rate);
void sid_reset(SidChip *sid);

/*
 * Address can be 0x00..0x20, or 0xD400..0xD420 (54272..54304).
 * Out-of-range addresses are safely ignored.
 */
void    sid_poke(SidChip *sid, uint16_t addr, uint8_t val);
uint8_t sid_peek(const SidChip *sid, uint16_t addr);

/* Convenience helpers */
void sid_set_stereo(SidChip *sid, bool enabled);
bool sid_is_stereo(const SidChip *sid);
void sid_set_pan(SidChip *sid, int voice_idx, uint8_t pan); /* 0=L, 128=C, 255=R */
void sid_set_voice_freq_hz(SidChip *sid, int voice_idx, double hz);
double sid_get_voice_freq_hz(const SidChip *sid, int voice_idx);

/* Load built-in presets */
typedef enum {
    PRESET_INIT = 0,
    PRESET_LEAD,
    PRESET_BASS,
    PRESET_PAD,
    PRESET_ARP,
    PRESET_LASER,
    PRESET_NOISE_DRUM,
    PRESET_COUNT
} SidPreset;

const char *sid_preset_name(SidPreset p);
void sid_load_preset(SidChip *sid, SidPreset p);

/* Built-in demo tune control */
void sid_demo_start(SidChip *sid);
void sid_demo_stop(SidChip *sid);

/* Render interleaved stereo float samples (-1.0 .. 1.0) */
void sid_render_stereo(SidChip *sid, float *out_lr, int num_frames);

/* Note helpers: e.g. "C4", "A#3", "Eb2" -> Hz (returns 0 on invalid) */
double sid_note_to_hz(const char *note_str);
const char *sid_hz_to_note_name(double hz, char *buf, int buf_len);

#endif /* SID_H */
