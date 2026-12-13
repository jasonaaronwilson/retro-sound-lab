#ifndef SCRIPT_H
#define SCRIPT_H

#include "rack.h"
#include "cpu6502.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef enum {
    TRIG_IMMEDIATE = 0,
    TRIG_AT,
    TRIG_EVERY
} ScriptTrigType;

typedef enum {
    BF_NONE = 0,
    /* Global / Filter / Stereo */
    BF_VOL,
    BF_FILTER_MODE,
    BF_FILTER_LP,
    BF_FILTER_BP,
    BF_FILTER_HP,
    BF_V3_OFF,
    BF_FILTER_CUTOFF,
    BF_FILTER_RES,
    BF_FILTER_ROUTE,
    BF_STEREO,
    /* Per-voice (v = 0..23) */
    BF_FREQ,        /* Abstract frequency (Hz if is_hz, or SID word) */
    BF_FREQ_HZ,     /* Explicit Hz */
    BF_FREQ_LO,
    BF_FREQ_HI,
    BF_PW,
    BF_PW_LO,
    BF_PW_HI,
    BF_CTRL,
    BF_WAVE,
    BF_TRI,
    BF_SAW,
    BF_PULSE,
    BF_NOISE,
    BF_GATE,
    BF_SYNC,
    BF_RING,
    BF_TEST,
    BF_ATTACK,
    BF_DECAY,
    BF_SUSTAIN,
    BF_RELEASE,
    BF_PAN,
    BF_VOICE_FILT,
    /* Per-voice vibrato & detune (v = 0..23) */
    BF_VIB_RATE,
    BF_VIB_DEPTH,
    BF_VIB_DELAY,
    BF_VIRT_DETUNE,
    /* Per-voice & global LFO */
    BF_LFO_TARGET,
    BF_LFO_RATE,
    BF_LFO_DEPTH,
    BF_GLOBAL_LFO_TARGET,
    BF_GLOBAL_LFO_RATE,
    BF_GLOBAL_LFO_DEPTH,
    /* Per-voice sub-frame attack transient */
    BF_TRANS_WAVE,
    BF_TRANS_MS,
    /* Global filter envelope */
    BF_FENV_ATTACK,
    BF_FENV_DECAY,
    BF_FENV_SUSTAIN,
    BF_FENV_RELEASE,
    BF_FENV_DEPTH,
    BF_FENV_TRIG,
    /* YM2612 / YM2608 FM extras */
    BF_ALGO,
    BF_FEEDBACK,
    BF_PATCH,
    /* Script meta */
    BF_BPM,
    BF_CLOCK_HZ,
    BF_LOOP_BEATS,
    BF_LOOP_MILLI,
    BF_LOOP_CYCLES
} BitfieldId;

typedef enum {
    LFO_OFF = 0,
    LFO_PW,
    LFO_PAN,
    LFO_FREQ,
    LFO_CUTOFF,
    LFO_VOL
} LfoTarget;

typedef struct {
    LfoTarget target;
    double    rate;      /* Hz */
    double    depth;     /* target units (PW 0..2047, PAN 0..127, FREQ cents) */
    double    phase_sec;
    uint16_t  base_pw;
    uint8_t   base_pan;
    bool      has_base_pw;
    bool      has_base_pan;
} ScriptVoiceLfo;

typedef struct {
    LfoTarget target;
    double    rate;      /* Hz */
    double    depth;     /* CUTOFF 0..1023, VOL 0..7 */
    double    phase_sec;
    uint16_t  base_cutoff;
    uint8_t   base_vol;
    bool      has_base_cutoff;
    bool      has_base_vol;
} ScriptGlobalLfo;

typedef struct {
    double base_hz;      /* last commanded base pitch in Hz */
    double detune_cents; /* static micro-detune in cents (-1200..1200) */
    double vib_rate;     /* LFO frequency in Hz (default 5.5 if depth > 0) */
    double vib_depth;    /* depth in cents (0 = off) */
    double vib_delay;    /* delay in ms after gate=ON before vibrato swells in */
    double gate_time;    /* elapsed seconds since last gate=ON */
    bool   gate_on;      /* current gate state tracked by script */
} ScriptVoiceVib;

typedef struct {
    BitfieldId field;
    int        voice;   /* 0..23 for per-voice fields */
    uint32_t   value;
    double     fvalue;  /* Hz for abstract frequency */
    bool       is_hz;
} ScriptAssign;

#define SCRIPT_MAX_ASSIGNS_PER_BLOCK 64

typedef struct {
    ScriptTrigType trig_type;
    double         trig_beats;      /* beat component of time expression */
    double         trig_milli;      /* millisecond component of time expression */
    double         trig_cycles;     /* CPU cycle component of time expression */
    double         next_fire_sec;   /* runtime state for EVERY triggers (seconds) */
    bool           fired;           /* runtime state for AT triggers */
    int            num_assigns;
    ScriptAssign   assigns[SCRIPT_MAX_ASSIGNS_PER_BLOCK];
} ScriptBlock;

typedef struct {
    uint8_t main_wave;       /* main waveform bits (e.g. SID_CTRL_PULSE) */
    uint8_t trans_wave;      /* transient waveform bits (0 = off) */
    double  trans_ms;        /* duration in ms (default 6.0 if trans_wave != 0) */
    double  elapsed_ms;      /* time since gate = ON */
    bool    active;          /* true while transient waveform is currently engaged */
    bool    gate_on;
} ScriptVoiceTransient;

typedef enum {
    FENV_IDLE = 0,
    FENV_ATTACK,
    FENV_DECAY,
    FENV_SUSTAIN,
    FENV_RELEASE
} FilterEnvStage;

typedef struct {
    double         attack_ms;
    double         decay_ms;
    double         sustain;     /* 0.0..1.0 */
    double         release_ms;
    double         depth;       /* -2047..2047 (0 = off) */
    int            trig_voice;  /* 0 = any routed voice, 1..3 = specific voice v1..v3 */
    FilterEnvStage stage;
    double         level;       /* 0.0..1.0 */
    uint16_t       base_cutoff;
    bool           has_base_cutoff;
    uint8_t        filter_route;
} ScriptFilterEnv;

typedef struct {
    bool        loaded;
    bool        running;
    double      bpm;
    double      clock_hz;           /* CPU clock for cycle(...) triggers (default 985248 Hz PAL) */
    double      loop_beats;         /* >0 to loop beat timeline */
    double      loop_milli;         /* >0 to loop milli timeline */
    double      loop_cycles;        /* >0 to loop cycle timeline */
    double      elapsed_sec;
    double      total_sec;          /* total document duration in seconds */
    int         setup_count;
    ScriptAssign setup[64];         /* top-level setup assignments for clean seek */
    int          num_blocks;
    int          cap_blocks;
    ScriptBlock *blocks;
    char        filename[128];
    char        title[64];

    /* Original .sid bytes and 6502 execution profile when loaded from an HVSC .sid file */
    uint8_t      *sid_raw;
    size_t        sid_raw_len;
    Cpu6502Stats *sid_stats;
    char         *script_text;
    uint32_t      doc_gen;
    char          sid_author[33];
    char          sid_released[33];
    int           sid_songs;
    int           sid_current_song;
    bool          sid_is_ntsc;
    char         *sid_header_report;
    char          sid_warning[256];
    ScriptVoiceVib vib[24];
    ScriptVoiceLfo lfo[24];
    ScriptGlobalLfo global_lfo;
    ScriptVoiceTransient trans[24];
    ScriptFilterEnv filter_env;
} RslabScript;

void script_init(RslabScript *sc);
bool script_clone(RslabScript *dst, const RslabScript *src);
void script_free_clone(RslabScript *sc);
void script_reset_playback(RslabScript *sc);
double script_total_duration_sec(const RslabScript *sc);
void script_seek(RslabScript *sc, SoundRack *rack, double target_sec);

/*
 * Parse a script from text (file contents or inline snippet).
 * Immediate statements and chip/rack configs are executed right away if rack != NULL.
 * Returns true on success; on error, writes message to err_buf.
 */
bool script_parse_text(RslabScript *sc, SoundRack *rack, const char *text, char *err_buf, int err_len);

/* Load and parse a .rslab file */
bool script_load_file(RslabScript *sc, SoundRack *rack, const char *path, char *err_buf, int err_len);

/* Save current RSLAB Script document as a .rslab file */
bool script_save_rslab(const RslabScript *sc, const SoundRack *rack, const char *path, char *err_buf, int err_len);

/* Advance script clock by dt seconds and apply any triggered blocks */
void script_tick(RslabScript *sc, SoundRack *rack, double dt);

/* Apply a single bitfield assignment to SoundRack */
void script_apply_assign(SoundRack *rack, const ScriptAssign *a);

/* Print available bitfields & symbolic constants to stdout */
void script_print_fields(void);

/* Built-in demo playback for any active chip (SID, YM2612, YM2608) */
bool script_start_demo_for_rack(RslabScript *sc, SoundRack *rack);
void script_stop_demo(RslabScript *sc, SoundRack *rack);
bool script_is_demo_playing(const RslabScript *sc, const SoundRack *rack);

#endif /* SCRIPT_H */
