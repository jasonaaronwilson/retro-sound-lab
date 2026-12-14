#ifndef INSTRUMENT_H
#define INSTRUMENT_H

#include "rack.h"
#include <stdint.h>
#include <stdbool.h>

#define INSTR_MAX_UNITS           4
#define INSTR_MAX_BANK            16
#define INSTR_MAX_AUDITION_SLOTS  16

typedef enum {
    INSTR_UNIT_SUBTRACTIVE = 0,
    INSTR_UNIT_FM
} InstrumentUnitKind;

typedef enum {
    INSTR_LFO_OFF = 0,
    INSTR_LFO_FREQ,
    INSTR_LFO_PW,
    INSTR_LFO_CUTOFF
} InstrLfoTarget;

typedef struct {
    uint8_t mul;      /* 0..15 */
    uint8_t tl;       /* 0..127 (0=loud, 127=silent) */
    uint8_t ar;       /* 0..31 */
    uint8_t dr;       /* 0..31 */
    uint8_t sl;       /* 0..15 */
    uint8_t rr;       /* 0..15 */
    uint8_t vel_sens; /* 0..7 */
} InstrFmOp;

typedef struct {
    bool               enabled;
    InstrumentUnitKind kind;
    int                delay_ms;     /* 0..500 */
    uint8_t            pan;          /* 0..255 (128=center) */
    int8_t             detune_cents; /* -50..+50 */

    /* Subtractive parameters */
    uint8_t            wave;         /* SID_CTRL_TRI/SAW/PULSE/NOISE */
    uint16_t           pw;           /* 0..4095 */
    uint8_t            attack;       /* 0..15 */
    uint8_t            decay;        /* 0..15 */
    uint8_t            sustain;      /* 0..15 */
    uint8_t            release;      /* 0..15 */
    bool               filter_on;
    uint8_t            filter_mode;  /* SID_FILT_LP/BP/HP */
    uint16_t           filter_cutoff;/* 0..2047 */
    uint8_t            filter_res;   /* 0..15 */
    uint8_t            lfo_target;   /* InstrLfoTarget */
    float              lfo_rate_hz;  /* 0.5..12.0 */
    uint16_t           lfo_depth;    /* 0..500 */

    /* FM parameters */
    uint8_t            algo;         /* 0..7 */
    uint8_t            fb;           /* 0..7 */
    InstrFmOp          ops[4];
} InstrumentUnit;

typedef struct {
    char           id[48];
    int            unit_count;
    InstrumentUnit units[INSTR_MAX_UNITS];
} InstrumentDef;

typedef struct {
    int           count;
    InstrumentDef items[INSTR_MAX_BANK];
} InstrumentBank;

typedef struct {
    bool           active;
    bool           triggered;
    uint32_t       trigger_ms;
    uint32_t       auto_off_ms;  /* 0 = manual note_off */
    uint32_t       start_ms;
    int            midi_note;
    int            chip_idx;
    int            local_v;
    double         base_hz;
    uint8_t        velocity;
    InstrumentUnit unit;
} InstrAuditionSlot;

typedef struct {
    InstrAuditionSlot slots[INSTR_MAX_AUDITION_SLOTS];
} InstrAuditionState;

void instr_unit_init_subtractive(InstrumentUnit *u);
void instr_unit_init_fm(InstrumentUnit *u);
void instr_bank_init(InstrumentBank *bank);
int  instr_bank_add_new(InstrumentBank *bank, const char *base_id);
int  instr_bank_duplicate(InstrumentBank *bank, int idx);
bool instr_bank_delete(InstrumentBank *bank, int idx);

bool instr_fm_op_is_carrier(uint8_t algo, int op_idx);
int  instr_format_rslab(const InstrumentDef *def, char *buf, int buf_size);

void instr_ensure_rack_for_def(SoundRack *rack, const InstrumentDef *def);
void instr_audition_note_on(InstrAuditionState *aud, SoundRack *rack, const InstrumentDef *def,
                            int midi_note, uint8_t velocity, uint32_t now_ms, uint32_t duration_ms);
void instr_audition_note_off(InstrAuditionState *aud, SoundRack *rack, int midi_note);
void instr_audition_tick(InstrAuditionState *aud, SoundRack *rack, uint32_t now_ms);
void instr_audition_stop_all(InstrAuditionState *aud, SoundRack *rack);

#endif /* INSTRUMENT_H */
