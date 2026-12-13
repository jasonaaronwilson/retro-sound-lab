#include "script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>

void script_init(RslabScript *sc) {
    uint32_t next_gen = sc->doc_gen + 1;
    free(sc->sid_raw);
    free(sc->sid_stats);
    free(sc->script_text);
    free(sc->sid_header_report);
    free(sc->blocks);
    memset(sc, 0, sizeof(*sc));
    sc->doc_gen = next_gen;
    sc->bpm = 120.0;
    sc->clock_hz = 985248.0;
}

bool script_clone(RslabScript *dst, const RslabScript *src) {
    *dst = *src;
    dst->sid_raw = NULL;
    dst->sid_raw_len = 0;
    dst->sid_stats = NULL;
    dst->script_text = NULL;
    dst->sid_header_report = NULL;
    dst->blocks = NULL;
    dst->cap_blocks = 0;
    if (src->num_blocks > 0 && src->blocks) {
        dst->blocks = (ScriptBlock *)malloc((size_t)src->num_blocks * sizeof(ScriptBlock));
        if (!dst->blocks) {
            dst->num_blocks = 0;
            return false;
        }
        memcpy(dst->blocks, src->blocks, (size_t)src->num_blocks * sizeof(ScriptBlock));
        dst->cap_blocks = src->num_blocks;
    }
    return true;
}

void script_free_clone(RslabScript *sc) {
    if (!sc) return;
    free(sc->blocks);
    sc->blocks = NULL;
    sc->num_blocks = 0;
    sc->cap_blocks = 0;
}

static double block_time_sec(const RslabScript *sc, const ScriptBlock *blk) {
    double bpm = sc->bpm > 0.0 ? sc->bpm : 120.0;
    double clk = sc->clock_hz > 0.0 ? sc->clock_hz : 985248.0;
    return blk->trig_beats * (60.0 / bpm) + blk->trig_milli / 1000.0 + blk->trig_cycles / clk;
}

void script_reset_playback(RslabScript *sc) {
    sc->elapsed_sec = 0.0;
    for (int i = 0; i < sc->num_blocks; i++) {
        sc->blocks[i].fired = false;
        sc->blocks[i].next_fire_sec = block_time_sec(sc, &sc->blocks[i]);
    }
}

/* ---- Symbolic value lookup ---- */
static bool lookup_symbol(const char *s, uint32_t *out) {
    struct { const char *name; uint32_t val; } syms[] = {
        {"ZERO_VOLUME", 0}, {"HALF_VOLUME", 8}, {"MAX_VOLUME", 15},
        {"ON", 1}, {"OFF", 0}, {"TRUE", 1}, {"FALSE", 0}, {"HIGH", 1}, {"LOW", 0},
        {"STEREO_ON", 1}, {"MONO", 0},
        {"WAVE_OFF", 0}, {"TRI", 1}, {"SAW", 2}, {"PULSE", 4}, {"NOISE", 8},
        {"FILTER_OFF", 0}, {"LP", 1}, {"BP", 2}, {"HP", 4},
        {"ROUTE_NONE", 0}, {"ROUTE_V1", 1}, {"ROUTE_V2", 2}, {"ROUTE_V3", 4}, {"ROUTE_ALL", 7},
        {"CUTOFF_MIN", 0}, {"CUTOFF_MID", 1024}, {"CUTOFF_MAX", 2047},
        {"RES_NONE", 0}, {"RES_MID", 8}, {"RES_MAX", 15},
        {"PW_THIN", 512}, {"PW_NARROW", 1024}, {"PW_SQUARE", 2048}, {"PW_WIDE", 3072},
        {"ATK_INSTANT", 0}, {"ATK_FAST", 2}, {"ATK_MED", 6}, {"ATK_SLOW", 10}, {"ATK_MAX", 15},
        {"DEC_FAST", 2}, {"DEC_MED", 6}, {"DEC_SLOW", 12},
        {"SUS_ZERO", 0}, {"SUS_HALF", 8}, {"SUS_MAX", 15},
        {"REL_FAST", 2}, {"REL_MED", 6}, {"REL_SLOW", 12},
        {"PAN_LEFT", 0}, {"PAN_CENTER", 128}, {"PAN_RIGHT", 255},
        {NULL, 0}
    };
    for (int i = 0; syms[i].name != NULL; i++) {
        if (strcasecmp(s, syms[i].name) == 0) {
            *out = syms[i].val;
            return true;
        }
    }
    return false;
}

static bool parse_atom_value(const char *s, BitfieldId field, uint32_t *out, double *out_hz, bool *out_is_hz) {
    if (lookup_symbol(s, out)) return true;

    /* Note literal for freq/note fields (e.g. C4, A#3, A5 - 0.50Hz) -> abstract Hz! */
    if ((field == BF_FREQ || field == BF_FREQ_HZ) && isalpha((unsigned char)s[0])) {
        char note_buf[8] = {0};
        int ni = 0;
        const char *np = s;
        note_buf[ni++] = *np++;
        if (*np == '#' || *np == 'b' || *np == 'B') note_buf[ni++] = *np++;
        if (isdigit((unsigned char)*np)) note_buf[ni++] = *np++;
        note_buf[ni] = '\0';

        double hz = sid_note_to_hz(note_buf);
        if (hz > 0.0) {
            while (*np && isspace((unsigned char)*np)) np++;
            if (*np == '+' || *np == '-') {
                char op = *np++;
                while (*np && isspace((unsigned char)*np)) np++;
                char *oend = NULL;
                double off = strtod(np, &oend);
                if (oend == np) return false;
                while (*oend && isspace((unsigned char)*oend)) oend++;
                if (*oend != '\0' && strcasecmp(oend, "hz") != 0) return false;
                hz += (op == '+') ? off : -off;
                if (hz < 0.0) hz = 0.0;
            } else if (*np != '\0') {
                return false;
            }
            *out_hz = hz;
            *out_is_hz = true;
            double word = (hz * 16777216.0) / SID_CLOCK_PAL;
            if (word > 65535.0) word = 65535.0;
            *out = (uint32_t)(word + 0.5);
            return true;
        }
    }

    if (field == BF_LFO_TARGET || field == BF_GLOBAL_LFO_TARGET) {
        if (strcasecmp(s, "OFF") == 0 || strcasecmp(s, "NONE") == 0) { *out = LFO_OFF; return true; }
        if (field == BF_LFO_TARGET) {
            if (strcasecmp(s, "PW") == 0 || strcasecmp(s, "PULSE_WIDTH") == 0) { *out = LFO_PW; return true; }
            if (strcasecmp(s, "PAN") == 0) { *out = LFO_PAN; return true; }
            if (strcasecmp(s, "FREQ") == 0 || strcasecmp(s, "PITCH") == 0) { *out = LFO_FREQ; return true; }
        } else {
            if (strcasecmp(s, "CUTOFF") == 0 || strcasecmp(s, "FILTER") == 0) { *out = LFO_CUTOFF; return true; }
            if (strcasecmp(s, "VOL") == 0 || strcasecmp(s, "VOLUME") == 0) { *out = LFO_VOL; return true; }
        }
    }

    if (field == BF_PATCH) {
        if (strcasecmp(s, "EPIANO") == 0 || strcasecmp(s, "E_PIANO") == 0) { *out = 0; return true; }
        if (strcasecmp(s, "HANDBELL") == 0 || strcasecmp(s, "BELL") == 0 || strcasecmp(s, "BELLS") == 0) { *out = 1; return true; }
        if (strcasecmp(s, "BASS") == 0 || strcasecmp(s, "FM_BASS") == 0) { *out = 2; return true; }
        if (strcasecmp(s, "LEAD") == 0 || strcasecmp(s, "SYNTH_LEAD") == 0) { *out = 3; return true; }
    }

    if (field == BF_FENV_TRIG) {
        if (strcasecmp(s, "ANY") == 0 || strcasecmp(s, "ALL") == 0 || strcasecmp(s, "AUTO") == 0) { *out = 0; return true; }
        if ((s[0] == 'v' || s[0] == 'V') && isdigit((unsigned char)s[1]) && s[2] == '\0') {
            int vn = s[1] - '0';
            if (vn >= 1 && vn <= 3) { *out = (uint32_t)vn; return true; }
        }
    }

    if (field == BF_FENV_SUSTAIN && strchr(s, '%') != NULL) {
        char *endp = NULL;
        double pct = strtod(s, &endp);
        if (endp != s && *endp == '%' && endp[1] == '\0') {
            if (pct < 0.0) pct = 0.0;
            if (pct > 100.0) pct = 100.0;
            *out_hz = pct / 100.0;
            *out_is_hz = true;
            *out = (uint32_t)(pct + 0.5);
            return true;
        }
        return false;
    }

    char *end = NULL;
    if (field == BF_FREQ_HZ || field == BF_VIB_RATE || field == BF_VIB_DEPTH || field == BF_VIB_DELAY ||
        field == BF_LFO_RATE || field == BF_LFO_DEPTH ||
        field == BF_GLOBAL_LFO_RATE || field == BF_GLOBAL_LFO_DEPTH || field == BF_TRANS_MS ||
        field == BF_FENV_ATTACK || field == BF_FENV_DECAY || field == BF_FENV_SUSTAIN ||
        field == BF_FENV_RELEASE || field == BF_FENV_DEPTH || field == BF_VIRT_DETUNE) {
        double fval = strtod(s, &end);
        bool ok_unit = (*end == '\0');
        if (!ok_unit && (field == BF_FREQ_HZ || field == BF_VIB_RATE ||
                         field == BF_LFO_RATE || field == BF_GLOBAL_LFO_RATE) &&
            strcasecmp(end, "hz") == 0) ok_unit = true;
        if (!ok_unit && (field == BF_VIB_DELAY || field == BF_TRANS_MS ||
                         field == BF_FENV_ATTACK || field == BF_FENV_DECAY ||
                         field == BF_FENV_RELEASE) && strcasecmp(end, "ms") == 0) ok_unit = true;
        if (end != s && ok_unit) {
            if (field == BF_FENV_SUSTAIN) {
                if (fval > 1.0) fval /= 15.0;
                if (fval < 0.0) fval = 0.0;
                if (fval > 1.0) fval = 1.0;
            }
            *out_hz = fval;
            *out_is_hz = true;
            *out = (uint32_t)(fval >= 0.0 ? fval : 0.0);
            return true;
        }
        return false;
    }

    if (field == BF_PW && strchr(s, '%') != NULL) {
        double pct = strtod(s, &end);
        if (end != s && *end == '%' && end[1] == '\0') {
            if (pct < 0.0) pct = 0.0;
            if (pct > 100.0) pct = 100.0;
            long pw = (long)(pct * 4096.0 / 100.0 + 0.5);
            if (pw > 4095) pw = 4095;
            *out = (uint32_t)pw;
            return true;
        }
        return false;
    }

    unsigned long v = 0;
    if (s[0] == '$') {
        if (!s[1]) return false;
        v = strtoul(s + 1, &end, 16);
    } else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (!s[2]) return false;
        v = strtoul(s + 2, &end, 16);
    } else if (s[0] == '0' && (s[1] == 'b' || s[1] == 'B')) {
        if (!s[2]) return false;
        v = strtoul(s + 2, &end, 2);
    } else if (isdigit((unsigned char)s[0])) {
        v = strtoul(s, &end, 10);
    } else {
        return false;
    }
    if (end == s || *end != '\0') return false;
    *out = (uint32_t)v;
    return true;
}

static bool parse_value_expr(const char *expr, BitfieldId field, uint32_t *out, double *out_hz, bool *out_is_hz) {
    char copy[128];
    snprintf(copy, sizeof(copy), "%s", expr);
    uint32_t acc = 0;
    *out_hz = 0.0;
    *out_is_hz = false;
    char *p = copy;
    bool any = false;
    while (*p) {
        char *bar = strchr(p, '|');
        if (bar) *bar = '\0';
        while (*p && isspace((unsigned char)*p)) p++;
        size_t len = strlen(p);
        while (len > 0 && isspace((unsigned char)p[len - 1])) p[--len] = '\0';
        if (*p) {
            uint32_t v = 0;
            if (!parse_atom_value(p, field, &v, out_hz, out_is_hz)) return false;
            acc |= v;
            any = true;
        }
        if (!bar) break;
        p = bar + 1;
    }
    *out = acc;
    return any;
}

static bool lookup_bitfield(const char *name, BitfieldId *out_id, int *out_voice) {
    *out_voice = 0;
    if ((name[0] == 'v' || name[0] == 'V') && isdigit((unsigned char)name[1])) {
        char *dot = NULL;
        long vnum = strtol(name + 1, &dot, 10);
        if (dot && *dot == '.' && vnum >= 1 && vnum <= 24) {
            *out_voice = (int)(vnum - 1);
            const char *sub = dot + 1;
            if (strcasecmp(sub, "freq") == 0 || strcasecmp(sub, "note") == 0) { *out_id = BF_FREQ; return true; }
            if (strcasecmp(sub, "freq_hz") == 0 || strcasecmp(sub, "hz") == 0) { *out_id = BF_FREQ_HZ; return true; }
            if (strcasecmp(sub, "freq_lo") == 0) { *out_id = BF_FREQ_LO; return true; }
            if (strcasecmp(sub, "freq_hi") == 0) { *out_id = BF_FREQ_HI; return true; }
            if (strcasecmp(sub, "pw") == 0) { *out_id = BF_PW; return true; }
            if (strcasecmp(sub, "pw_lo") == 0) { *out_id = BF_PW_LO; return true; }
            if (strcasecmp(sub, "pw_hi") == 0) { *out_id = BF_PW_HI; return true; }
            if (strcasecmp(sub, "ctrl") == 0) { *out_id = BF_CTRL; return true; }
            if (strcasecmp(sub, "wave") == 0) { *out_id = BF_WAVE; return true; }
            if (strcasecmp(sub, "tri") == 0) { *out_id = BF_TRI; return true; }
            if (strcasecmp(sub, "saw") == 0) { *out_id = BF_SAW; return true; }
            if (strcasecmp(sub, "pulse") == 0) { *out_id = BF_PULSE; return true; }
            if (strcasecmp(sub, "noise") == 0) { *out_id = BF_NOISE; return true; }
            if (strcasecmp(sub, "gate") == 0) { *out_id = BF_GATE; return true; }
            if (strcasecmp(sub, "sync") == 0) { *out_id = BF_SYNC; return true; }
            if (strcasecmp(sub, "ring") == 0) { *out_id = BF_RING; return true; }
            if (strcasecmp(sub, "test") == 0) { *out_id = BF_TEST; return true; }
            if (strcasecmp(sub, "attack") == 0) { *out_id = BF_ATTACK; return true; }
            if (strcasecmp(sub, "decay") == 0) { *out_id = BF_DECAY; return true; }
            if (strcasecmp(sub, "sustain") == 0) { *out_id = BF_SUSTAIN; return true; }
            if (strcasecmp(sub, "release") == 0) { *out_id = BF_RELEASE; return true; }
            if (strcasecmp(sub, "pan") == 0) { *out_id = BF_PAN; return true; }
            if (strcasecmp(sub, "filter") == 0) { *out_id = BF_VOICE_FILT; return true; }
            if (strcasecmp(sub, "virt_vib_rate") == 0) { *out_id = BF_VIB_RATE; return true; }
            if (strcasecmp(sub, "virt_vib_depth") == 0) { *out_id = BF_VIB_DEPTH; return true; }
            if (strcasecmp(sub, "virt_vib_delay") == 0) { *out_id = BF_VIB_DELAY; return true; }
            if (strcasecmp(sub, "virt_detune") == 0) { *out_id = BF_VIRT_DETUNE; return true; }
            if (strcasecmp(sub, "virt_lfo_target") == 0) { *out_id = BF_LFO_TARGET; return true; }
            if (strcasecmp(sub, "virt_lfo_rate") == 0) { *out_id = BF_LFO_RATE; return true; }
            if (strcasecmp(sub, "virt_lfo_depth") == 0) { *out_id = BF_LFO_DEPTH; return true; }
            if (strcasecmp(sub, "virt_transient_wave") == 0) { *out_id = BF_TRANS_WAVE; return true; }
            if (strcasecmp(sub, "virt_transient_ms") == 0) { *out_id = BF_TRANS_MS; return true; }
            if (strcasecmp(sub, "algo") == 0) { *out_id = BF_ALGO; return true; }
            if (strcasecmp(sub, "fb") == 0 || strcasecmp(sub, "feedback") == 0) { *out_id = BF_FEEDBACK; return true; }
            if (strcasecmp(sub, "patch") == 0) { *out_id = BF_PATCH; return true; }
            return false;
        }
    }

    if (strcasecmp(name, "vol") == 0 || strcasecmp(name, "volume") == 0) { *out_id = BF_VOL; return true; }
    if (strcasecmp(name, "filter.mode") == 0) { *out_id = BF_FILTER_MODE; return true; }
    if (strcasecmp(name, "filter.lp") == 0) { *out_id = BF_FILTER_LP; return true; }
    if (strcasecmp(name, "filter.bp") == 0) { *out_id = BF_FILTER_BP; return true; }
    if (strcasecmp(name, "filter.hp") == 0) { *out_id = BF_FILTER_HP; return true; }
    if (strcasecmp(name, "v3_off") == 0 || strcasecmp(name, "voice3_off") == 0) { *out_id = BF_V3_OFF; return true; }
    if (strcasecmp(name, "filter.cutoff") == 0 || strcasecmp(name, "cutoff") == 0) { *out_id = BF_FILTER_CUTOFF; return true; }
    if (strcasecmp(name, "filter.res") == 0 || strcasecmp(name, "res") == 0) { *out_id = BF_FILTER_RES; return true; }
    if (strcasecmp(name, "filter.route") == 0 || strcasecmp(name, "route") == 0) { *out_id = BF_FILTER_ROUTE; return true; }
    if (strcasecmp(name, "stereo") == 0) { *out_id = BF_STEREO; return true; }
    if (strcasecmp(name, "virt_lfo_target") == 0) { *out_id = BF_GLOBAL_LFO_TARGET; return true; }
    if (strcasecmp(name, "virt_lfo_rate") == 0) { *out_id = BF_GLOBAL_LFO_RATE; return true; }
    if (strcasecmp(name, "virt_lfo_depth") == 0) { *out_id = BF_GLOBAL_LFO_DEPTH; return true; }
    if (strcasecmp(name, "virt_filter_env_attack") == 0) { *out_id = BF_FENV_ATTACK; return true; }
    if (strcasecmp(name, "virt_filter_env_decay") == 0) { *out_id = BF_FENV_DECAY; return true; }
    if (strcasecmp(name, "virt_filter_env_sustain") == 0) { *out_id = BF_FENV_SUSTAIN; return true; }
    if (strcasecmp(name, "virt_filter_env_release") == 0) { *out_id = BF_FENV_RELEASE; return true; }
    if (strcasecmp(name, "virt_filter_env_depth") == 0) { *out_id = BF_FENV_DEPTH; return true; }
    if (strcasecmp(name, "virt_filter_env_trig") == 0) { *out_id = BF_FENV_TRIG; return true; }
    if (strcasecmp(name, "bpm") == 0) { *out_id = BF_BPM; return true; }
    if (strcasecmp(name, "clock_hz") == 0) { *out_id = BF_CLOCK_HZ; return true; }
    if (strcasecmp(name, "loop_beats") == 0) { *out_id = BF_LOOP_BEATS; return true; }
    if (strcasecmp(name, "loop_milli") == 0) { *out_id = BF_LOOP_MILLI; return true; }
    if (strcasecmp(name, "loop_cycles") == 0) { *out_id = BF_LOOP_CYCLES; return true; }
    return false;
}

static bool parse_chip_type(const char *s, ChipType *out) {
    if (strcasecmp(s, "SID") == 0 || strcasecmp(s, "6581") == 0 || strcasecmp(s, "8580") == 0) {
        *out = CHIP_SID; return true;
    }
    if (strcasecmp(s, "YM2612") == 0 || strcasecmp(s, "OPN2") == 0) {
        *out = CHIP_YM2612; return true;
    }
    if (strcasecmp(s, "YM2608") == 0 || strcasecmp(s, "OPNA") == 0) {
        *out = CHIP_YM2608; return true;
    }
    return false;
}

static bool parse_chip_route(const char *s, ChipRoute *out) {
    if (strcasecmp(s, "LEFT") == 0 || strcasecmp(s, "L") == 0) { *out = CH_ROUTE_LEFT; return true; }
    if (strcasecmp(s, "RIGHT") == 0 || strcasecmp(s, "R") == 0) { *out = CH_ROUTE_RIGHT; return true; }
    if (strcasecmp(s, "MONO") == 0 || strcasecmp(s, "STEREO") == 0 || strcasecmp(s, "C") == 0 || strcasecmp(s, "CENTER") == 0) {
        *out = CH_ROUTE_MONO; return true;
    }
    return false;
}

static void script_apply_assign_ex(RslabScript *sc, SoundRack *rack, const ScriptAssign *a);

void script_apply_assign(SoundRack *rack, const ScriptAssign *a) {
    uint32_t v = a->value;

    /* Global rack-level fields */
    switch (a->field) {
        case BF_VOL:
            rack_set_vol(rack, (uint8_t)(v & 0x0F));
            return;
        case BF_STEREO:
            rack_set_stereo(rack, v != 0);
            return;
        case BF_FREQ:
            if (a->is_hz) {
                rack_set_voice_freq_hz(rack, a->voice, a->fvalue);
            } else {
                int c, lv;
                if (rack_map_voice(rack, a->voice, &c, &lv)) {
                    if (rack->chips[c].type == CHIP_SID) {
                        int b = lv * 7;
                        sid_poke(&rack->chips[c].sid, (uint16_t)(b + 0), (uint8_t)(v & 0xFF));
                        sid_poke(&rack->chips[c].sid, (uint16_t)(b + 1), (uint8_t)((v >> 8) & 0xFF));
                    } else {
                        double hz = ((double)v * SID_CLOCK_PAL) / 16777216.0;
                        ym_set_voice_freq_hz(&rack->chips[c].ym, lv, hz);
                    }
                }
            }
            return;
        case BF_FREQ_HZ:
            rack_set_voice_freq_hz(rack, a->voice, a->fvalue);
            return;
        case BF_GATE:
            rack_set_voice_gate(rack, a->voice, v != 0);
            return;
        case BF_PATCH: {
            int c, lv;
            if (rack_map_voice(rack, a->voice, &c, &lv)) {
                if (rack->chips[c].type == CHIP_SID) {
                    if (v == 1) {
                        rack_set_voice_wave(rack, a->voice, SID_CTRL_TRI);
                        rack_set_voice_adsr(rack, a->voice, 0, 7, 0, 7);
                    } else if (v == 2) {
                        rack_set_voice_wave(rack, a->voice, SID_CTRL_SAW);
                        rack_set_voice_adsr(rack, a->voice, 0, 4, 9, 4);
                    } else if (v == 3) {
                        rack_set_voice_wave(rack, a->voice, SID_CTRL_PULSE);
                        rack_set_voice_adsr(rack, a->voice, 0, 4, 12, 4);
                    } else {
                        rack_set_voice_wave(rack, a->voice, SID_CTRL_PULSE);
                        rack_set_voice_adsr(rack, a->voice, 0, 5, 10, 5);
                    }
                } else {
                    ym_apply_patch(&rack->chips[c].ym, lv, (int)v);
                }
            }
            return;
        }
        case BF_WAVE:
            rack_set_voice_wave(rack, a->voice, (uint8_t)((v & 0x0F) << 4));
            return;
        case BF_PAN:
            rack_set_voice_pan(rack, a->voice, (uint8_t)(v & 0xFF));
            return;
        default:
            break;
    }

    /* Global filter fields apply to all SID chips in the rack */
    if (a->field >= BF_FILTER_MODE && a->field <= BF_FILTER_ROUTE) {
        for (int c = 0; c < rack->num_chips; c++) {
            if (rack->chips[c].type != CHIP_SID) continue;
            SidChip *sid = &rack->chips[c].sid;
            switch (a->field) {
                case BF_FILTER_MODE:
                    sid_poke(sid, 0x18, (sid->regs[0x18] & 0x8F) | (uint8_t)((v & 0x07) << 4));
                    break;
                case BF_FILTER_LP:
                    sid_poke(sid, 0x18, v ? (sid->regs[0x18] | SID_FILT_LP) : (sid->regs[0x18] & ~SID_FILT_LP));
                    break;
                case BF_FILTER_BP:
                    sid_poke(sid, 0x18, v ? (sid->regs[0x18] | SID_FILT_BP) : (sid->regs[0x18] & ~SID_FILT_BP));
                    break;
                case BF_FILTER_HP:
                    sid_poke(sid, 0x18, v ? (sid->regs[0x18] | SID_FILT_HP) : (sid->regs[0x18] & ~SID_FILT_HP));
                    break;
                case BF_V3_OFF:
                    sid_poke(sid, 0x18, v ? (sid->regs[0x18] | SID_FILT_3OFF) : (sid->regs[0x18] & ~SID_FILT_3OFF));
                    break;
                case BF_FILTER_CUTOFF: {
                    uint32_t fc = (v > 2047) ? 2047 : v;
                    sid_poke(sid, 0x15, (uint8_t)(fc & 0x07));
                    sid_poke(sid, 0x16, (uint8_t)((fc >> 3) & 0xFF));
                    break;
                }
                case BF_FILTER_RES:
                    sid_poke(sid, 0x17, (sid->regs[0x17] & 0x0F) | (uint8_t)((v & 0x0F) << 4));
                    break;
                case BF_FILTER_ROUTE:
                    sid_poke(sid, 0x17, (sid->regs[0x17] & 0xF0) | (uint8_t)(v & 0x07));
                    break;
                default:
                    break;
            }
        }
        return;
    }

    /* Per-voice mapped to target chip */
    int c, lv;
    if (!rack_map_voice(rack, a->voice, &c, &lv)) return;

    if (rack->chips[c].type == CHIP_SID) {
        SidChip *sid = &rack->chips[c].sid;
        int b = lv * 7;
        switch (a->field) {
            case BF_FREQ_LO: sid_poke(sid, (uint16_t)(b + 0), (uint8_t)(v & 0xFF)); break;
            case BF_FREQ_HI: sid_poke(sid, (uint16_t)(b + 1), (uint8_t)(v & 0xFF)); break;
            case BF_PW:
                sid_poke(sid, (uint16_t)(b + 2), (uint8_t)(v & 0xFF));
                sid_poke(sid, (uint16_t)(b + 3), (uint8_t)((v >> 8) & 0x0F));
                break;
            case BF_PW_LO: sid_poke(sid, (uint16_t)(b + 2), (uint8_t)(v & 0xFF)); break;
            case BF_PW_HI: sid_poke(sid, (uint16_t)(b + 3), (uint8_t)(v & 0x0F)); break;
            case BF_CTRL:  sid_poke(sid, (uint16_t)(b + 4), (uint8_t)(v & 0xFF)); break;
            case BF_TRI:   sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_TRI) : (sid->regs[b + 4] & ~SID_CTRL_TRI)); break;
            case BF_SAW:   sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_SAW) : (sid->regs[b + 4] & ~SID_CTRL_SAW)); break;
            case BF_PULSE: sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_PULSE) : (sid->regs[b + 4] & ~SID_CTRL_PULSE)); break;
            case BF_NOISE: sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_NOISE) : (sid->regs[b + 4] & ~SID_CTRL_NOISE)); break;
            case BF_SYNC:  sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_SYNC) : (sid->regs[b + 4] & ~SID_CTRL_SYNC)); break;
            case BF_RING:  sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_RING) : (sid->regs[b + 4] & ~SID_CTRL_RING)); break;
            case BF_TEST:  sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_TEST) : (sid->regs[b + 4] & ~SID_CTRL_TEST)); break;
            case BF_ATTACK:  sid_poke(sid, (uint16_t)(b + 5), (sid->regs[b + 5] & 0x0F) | (uint8_t)((v & 0x0F) << 4)); break;
            case BF_DECAY:   sid_poke(sid, (uint16_t)(b + 5), (sid->regs[b + 5] & 0xF0) | (uint8_t)(v & 0x0F)); break;
            case BF_SUSTAIN: sid_poke(sid, (uint16_t)(b + 6), (sid->regs[b + 6] & 0x0F) | (uint8_t)((v & 0x0F) << 4)); break;
            case BF_RELEASE: sid_poke(sid, (uint16_t)(b + 6), (sid->regs[b + 6] & 0xF0) | (uint8_t)(v & 0x0F)); break;
            case BF_VOICE_FILT: {
                uint8_t bit = (uint8_t)(1 << lv);
                sid_poke(sid, 0x17, v ? (sid->regs[0x17] | bit) : (sid->regs[0x17] & ~bit));
                break;
            }
            default: break;
        }
    } else {
        YmChip *ym = &rack->chips[c].ym;
        switch (a->field) {
            case BF_TRI:   if (v) ym_set_voice_wave(ym, lv, SID_CTRL_TRI); break;
            case BF_SAW:   if (v) ym_set_voice_wave(ym, lv, SID_CTRL_SAW); break;
            case BF_PULSE: if (v) ym_set_voice_wave(ym, lv, SID_CTRL_PULSE); break;
            case BF_NOISE: if (v) ym_set_voice_wave(ym, lv, SID_CTRL_NOISE); break;
            case BF_ATTACK:
            case BF_DECAY:
            case BF_SUSTAIN:
            case BF_RELEASE: {
                uint8_t cur_a = (lv < 6) ? (uint8_t)((31 - ym->fm[lv].ops[0].ar) >> 1) : ym->ssg[lv - 6].ar;
                uint8_t cur_d = (lv < 6) ? (uint8_t)((31 - ym->fm[lv].ops[0].dr) >> 1) : ym->ssg[lv - 6].dr;
                uint8_t cur_s = (lv < 6) ? (uint8_t)(15 - ym->fm[lv].ops[0].sl) : ym->ssg[lv - 6].sl;
                uint8_t cur_r = (lv < 6) ? (uint8_t)(15 - ym->fm[lv].ops[0].rr) : ym->ssg[lv - 6].rr;
                if (a->field == BF_ATTACK) cur_a = (uint8_t)(v & 0xF);
                if (a->field == BF_DECAY) cur_d = (uint8_t)(v & 0xF);
                if (a->field == BF_SUSTAIN) cur_s = (uint8_t)(v & 0xF);
                if (a->field == BF_RELEASE) cur_r = (uint8_t)(v & 0xF);
                ym_set_voice_adsr(ym, lv, cur_a, cur_d, cur_s, cur_r);
                break;
            }
            case BF_ALGO:     ym_set_algo(ym, lv, (uint8_t)v); break;
            case BF_FEEDBACK: ym_set_feedback(ym, lv, (uint8_t)v); break;
            default: break;
        }
    }
}

/* ---- Parser ---- */
static const char *skip_ws_and_comments(const char *p) {
    while (*p) {
        if (isspace((unsigned char)*p)) { p++; continue; }
        if (p[0] == '/' && p[1] == '/') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (p[0] == '#') {
            while (*p && *p != '\n') p++;
            continue;
        }
        if (p[0] == '/' && p[1] == '*') {
            p += 2;
            while (*p && !(p[0] == '*' && p[1] == '/')) p++;
            if (*p) p += 2;
            continue;
        }
        break;
    }
    return p;
}

static bool try_parse_chip_config(const char **pp, SoundRack *rack, char *err_buf, int err_len) {
    const char *p = *pp;
    char lhs[64];
    int li = 0;
    while (*p && !isspace((unsigned char)*p) && *p != '=' && *p != ';' && *p != '}' && li < 63) {
        lhs[li++] = *p++;
    }
    lhs[li] = '\0';

    bool is_chip_single = (strcasecmp(lhs, "chip") == 0);
    bool is_chips_multi = (strcasecmp(lhs, "chips") == 0);
    bool is_chip_slot = (strncasecmp(lhs, "chip[", 5) == 0);

    if (!is_chip_single && !is_chips_multi && !is_chip_slot) {
        return false;
    }

    p = skip_ws_and_comments(p);
    if (*p != '=') {
        snprintf(err_buf, err_len, "Expected '=' after '%s'", lhs);
        *pp = NULL;
        return true;
    }
    p = skip_ws_and_comments(p + 1);

    char rhs[128];
    int ri = 0;
    while (*p && *p != ';' && *p != '\n' && *p != '}' && ri < 127) {
        if (p[0] == '/' && (p[1] == '/' || p[1] == '*')) break;
        rhs[ri++] = *p++;
    }
    rhs[ri] = '\0';
    if (*p == ';') p++;

    /* Trim rhs */
    char *rp = rhs;
    while (*rp && isspace((unsigned char)*rp)) rp++;
    size_t rlen = strlen(rp);
    while (rlen > 0 && isspace((unsigned char)rp[rlen - 1])) rp[--rlen] = '\0';

    if (is_chip_slot) {
        long slot_idx = strtol(lhs + 5, NULL, 10);
        if (slot_idx < 0 || slot_idx >= RACK_MAX_CHIPS) {
            snprintf(err_buf, err_len, "Chip slot out of range (0..%d)", RACK_MAX_CHIPS - 1);
            *pp = NULL;
            return true;
        }
        char *comma = strchr(rp, ',');
        ChipRoute route = CH_ROUTE_MONO;
        if (comma) {
            *comma = '\0';
            char *rt = comma + 1;
            while (*rt && isspace((unsigned char)*rt)) rt++;
            if (!parse_chip_route(rt, &route)) {
                snprintf(err_buf, err_len, "Unknown chip route '%s' (use LEFT, RIGHT, or MONO)", rt);
                *pp = NULL;
                return true;
            }
        }
        rlen = strlen(rp);
        while (rlen > 0 && isspace((unsigned char)rp[rlen - 1])) rp[--rlen] = '\0';
        ChipType ct;
        if (!parse_chip_type(rp, &ct)) {
            snprintf(err_buf, err_len, "Unknown chip type '%s' (use SID, YM2612, or YM2608)", rp);
            *pp = NULL;
            return true;
        }
        if (rack) rack_set_slot(rack, (int)slot_idx, ct, route);
    } else {
        /* chip = TYPE or chips = N * TYPE */
        char *star = strchr(rp, '*');
        int count = 1;
        char *type_str = rp;
        if (star) {
            *star = '\0';
            count = (int)strtol(rp, NULL, 10);
            type_str = star + 1;
            while (*type_str && isspace((unsigned char)*type_str)) type_str++;
        }
        ChipType ct;
        if (!parse_chip_type(type_str, &ct)) {
            snprintf(err_buf, err_len, "Unknown chip type '%s' (use SID, YM2612, or YM2608)", type_str);
            *pp = NULL;
            return true;
        }
        if (rack) {
            if (count > 1) rack_set_multi(rack, count, ct);
            else rack_set_single(rack, ct, CH_ROUTE_MONO);
        }
    }

    *pp = p;
    return true;
}

static bool parse_assignment(const char **pp, RslabScript *sc, SoundRack *rack, ScriptBlock *blk, char *err_buf, int err_len) {
    if (!blk) {
        const char *probe = *pp;
        if (try_parse_chip_config(&probe, rack, err_buf, err_len)) {
            if (!probe) return false;
            *pp = probe;
            return true;
        }
    }

    const char *p = *pp;
    char lhs[64];
    int li = 0;
    while (*p && !isspace((unsigned char)*p) && *p != '=' && *p != ';' && *p != '}' && li < 63) {
        lhs[li++] = *p++;
    }
    lhs[li] = '\0';
    p = skip_ws_and_comments(p);
    if (*p != '=') {
        snprintf(err_buf, err_len, "Expected '=' after '%s'", lhs);
        return false;
    }
    p++;
    p = skip_ws_and_comments(p);

    char rhs[128];
    int ri = 0;
    while (*p && *p != ';' && *p != '\n' && *p != '}' && ri < 127) {
        if (p[0] == '/' && (p[1] == '/' || p[1] == '*')) break;
        rhs[ri++] = *p++;
    }
    rhs[ri] = '\0';
    if (*p == ';') p++;

    BitfieldId fid = BF_NONE;
    int voice = 0;
    if (!lookup_bitfield(lhs, &fid, &voice)) {
        snprintf(err_buf, err_len, "Unknown bitfield '%s'", lhs);
        return false;
    }

    uint32_t val = 0;
    double fval = 0.0;
    bool is_hz = false;
    if (!parse_value_expr(rhs, fid, &val, &fval, &is_hz)) {
        snprintf(err_buf, err_len, "Invalid value '%s' for '%s'", rhs, lhs);
        return false;
    }

    if (fid == BF_BPM) {
        if (val > 0 && val <= 400) sc->bpm = (double)val;
    } else if (fid == BF_CLOCK_HZ) {
        if (val > 0) sc->clock_hz = (double)val;
    } else if (fid == BF_LOOP_BEATS) {
        sc->loop_beats = (double)val;
    } else if (fid == BF_LOOP_MILLI) {
        sc->loop_milli = (double)val;
    } else if (fid == BF_LOOP_CYCLES) {
        sc->loop_cycles = (double)val;
    } else {
        ScriptAssign a = { fid, voice, val, fval, is_hz };
        if (blk) {
            if (blk->num_assigns >= SCRIPT_MAX_ASSIGNS_PER_BLOCK) {
                snprintf(err_buf, err_len, "Too many assignments in block");
                return false;
            }
            blk->assigns[blk->num_assigns++] = a;
        } else {
            if (sc->setup_count < 64) {
                sc->setup[sc->setup_count++] = a;
            }
            if (rack) script_apply_assign_ex(sc, rack, &a);
        }
    }

    *pp = p;
    return true;
}

static bool parse_time_term(const char **pp, double *out_beats, double *out_milli, double *out_cycles, char *err_buf, int err_len) {
    const char *p = skip_ws_and_comments(*pp);
    bool is_beat  = (strncasecmp(p, "beat", 4) == 0 && (p[4] == '(' || isspace((unsigned char)p[4])));
    bool is_milli = (strncasecmp(p, "milli", 5) == 0 && (p[5] == '(' || isspace((unsigned char)p[5])));
    bool is_cycle = (strncasecmp(p, "cycle", 5) == 0 && (p[5] == '(' || isspace((unsigned char)p[5])));

    if (!is_beat && !is_milli && !is_cycle) {
        snprintf(err_buf, err_len, "Expected 'beat(...)', 'milli(...)', or 'cycle(...)'");
        return false;
    }

    const char *kw = is_beat ? "beat" : (is_milli ? "milli" : "cycle");
    p += is_beat ? 4 : 5;
    p = skip_ws_and_comments(p);
    if (*p != '(') {
        snprintf(err_buf, err_len, "Expected '(' after %s", kw);
        return false;
    }
    p++;
    char *end = NULL;
    double param = strtod(p, &end);
    if (end == p) {
        snprintf(err_buf, err_len, "Expected number inside %s(...)", kw);
        return false;
    }
    p = skip_ws_and_comments(end);
    if (*p != ')') {
        snprintf(err_buf, err_len, "Expected ')'");
        return false;
    }
    p++;

    *out_beats  = is_beat  ? param : 0.0;
    *out_milli  = is_milli ? param : 0.0;
    *out_cycles = is_cycle ? param : 0.0;
    *pp = p;
    return true;
}

static bool parse_time_expr(const char **pp, double *out_beats, double *out_milli, double *out_cycles, char *err_buf, int err_len) {
    double b = 0.0, m = 0.0, c = 0.0;
    if (!parse_time_term(pp, &b, &m, &c, err_buf, err_len)) return false;

    double total_b = b;
    double total_m = m;
    double total_c = c;
    for (;;) {
        const char *p = skip_ws_and_comments(*pp);
        if (*p != '+' && *p != '-') {
            *pp = p;
            break;
        }
        char op = *p++;
        *pp = p;
        if (!parse_time_term(pp, &b, &m, &c, err_buf, err_len)) return false;
        if (op == '+') {
            total_b += b;
            total_m += m;
            total_c += c;
        } else {
            total_b -= b;
            total_m -= m;
            total_c -= c;
        }
    }

    *out_beats  = total_b;
    *out_milli  = total_m;
    *out_cycles = total_c;
    return true;
}

bool script_parse_text(RslabScript *sc, SoundRack *rack, const char *text, char *err_buf, int err_len) {
    const char *p = text;
    while (*(p = skip_ws_and_comments(p))) {
        bool is_relative = false;
        if (*p == '+') {
            is_relative = true;
            p = skip_ws_and_comments(p + 1);
        }

        bool is_every = false;
        if (!is_relative && strncasecmp(p, "every", 5) == 0 && isspace((unsigned char)p[5])) {
            is_every = true;
            p = skip_ws_and_comments(p + 5);
        }

        bool is_beat  = (strncasecmp(p, "beat", 4) == 0 && (p[4] == '(' || isspace((unsigned char)p[4])));
        bool is_milli = (strncasecmp(p, "milli", 5) == 0 && (p[5] == '(' || isspace((unsigned char)p[5])));
        bool is_cycle = (strncasecmp(p, "cycle", 5) == 0 && (p[5] == '(' || isspace((unsigned char)p[5])));

        if (is_relative && !is_beat && !is_milli && !is_cycle) {
            snprintf(err_buf, err_len, "Expected 'beat(...)', 'milli(...)', or 'cycle(...)' after '+'");
            return false;
        }

        if (is_beat || is_milli || is_cycle) {
            double trig_b = 0.0, trig_m = 0.0, trig_c = 0.0;
            if (!parse_time_expr(&p, &trig_b, &trig_m, &trig_c, err_buf, err_len)) return false;

            if (is_relative && sc->num_blocks > 0) {
                const ScriptBlock *prev = &sc->blocks[sc->num_blocks - 1];
                trig_b += prev->trig_beats;
                trig_m += prev->trig_milli;
                trig_c += prev->trig_cycles;
            }

            if (sc->num_blocks >= sc->cap_blocks) {
                int ncap = sc->cap_blocks ? sc->cap_blocks * 2 : 256;
                ScriptBlock *nb = (ScriptBlock *)realloc(sc->blocks, (size_t)ncap * sizeof(ScriptBlock));
                if (!nb) {
                    snprintf(err_buf, err_len, "Out of memory allocating timed blocks");
                    return false;
                }
                sc->blocks = nb;
                sc->cap_blocks = ncap;
            }
            ScriptBlock *blk = &sc->blocks[sc->num_blocks++];
            memset(blk, 0, sizeof(*blk));
            blk->trig_type = is_every ? TRIG_EVERY : TRIG_AT;
            blk->trig_beats = trig_b;
            blk->trig_milli = trig_m;
            blk->trig_cycles = trig_c;
            blk->next_fire_sec = block_time_sec(sc, blk);

            if (*p == '{') {
                p++;
                while (*(p = skip_ws_and_comments(p)) && *p != '}') {
                    if (!parse_assignment(&p, sc, rack, blk, err_buf, err_len)) return false;
                }
                if (*p != '}') {
                    snprintf(err_buf, err_len, "Missing '}'");
                    return false;
                }
                p++;
            } else if (*p == ':') {
                p++;
                while (*p && *p != '\n') {
                    while (*p && (*p == ' ' || *p == '\t')) p++;
                    if (!*p || *p == '\n' || (p[0] == '/' && p[1] == '/')) break;
                    if (!parse_assignment(&p, sc, rack, blk, err_buf, err_len)) return false;
                }
            } else {
                snprintf(err_buf, err_len, "Expected '{' or ':' after condition");
                return false;
            }
        } else {
            if (!parse_assignment(&p, sc, rack, NULL, err_buf, err_len)) return false;
        }
    }
    sc->total_sec = script_total_duration_sec(sc);
    return true;
}

bool script_load_file(RslabScript *sc, SoundRack *rack, const char *path, char *err_buf, int err_len) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err_buf, err_len, "Cannot open '%s'", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0) {
        fclose(f);
        snprintf(err_buf, err_len, "Empty or unreadable file");
        return false;
    }
    if (sz > 64L * 1024L * 1024L) {
        fclose(f);
        snprintf(err_buf, err_len, "File too large (%ld bytes, max 64 MB)", sz);
        return false;
    }
    char *buf = (char *)malloc((size_t)sz + 1);
    if (!buf) {
        fclose(f);
        snprintf(err_buf, err_len, "Out of memory");
        return false;
    }
    size_t n = fread(buf, 1, (size_t)sz, f);
    buf[n] = '\0';
    fclose(f);

    script_init(sc);
    if (rack) rack_set_single(rack, CHIP_SID, CH_ROUTE_MONO);
    snprintf(sc->filename, sizeof(sc->filename), "%s", path);
    bool ok = script_parse_text(sc, rack, buf, err_buf, err_len);

    if (ok) {
        sc->script_text = buf;
        sc->doc_gen++;
        sc->loaded = true;
        sc->running = (sc->num_blocks > 0);
        script_reset_playback(sc);
    } else {
        free(buf);
    }
    return ok;
}

static void script_apply_assign_ex(RslabScript *sc, SoundRack *rack, const ScriptAssign *a) {
    if (sc) {
        if (a->field == BF_VOL) {
            sc->global_lfo.base_vol = (uint8_t)(a->value & 0x0F);
            sc->global_lfo.has_base_vol = true;
        } else if (a->field == BF_FILTER_CUTOFF) {
            sc->global_lfo.base_cutoff = (uint16_t)(a->value & 0x7FF);
            sc->global_lfo.has_base_cutoff = true;
            sc->filter_env.base_cutoff = (uint16_t)(a->value & 0x7FF);
            sc->filter_env.has_base_cutoff = true;
        } else if (a->field == BF_FILTER_ROUTE) {
            sc->filter_env.filter_route = (uint8_t)(a->value & 0x07);
        } else if (a->field == BF_FENV_ATTACK) {
            sc->filter_env.attack_ms = a->fvalue < 0.0 ? 0.0 : a->fvalue;
            return;
        } else if (a->field == BF_FENV_DECAY) {
            sc->filter_env.decay_ms = a->fvalue < 0.0 ? 0.0 : a->fvalue;
            return;
        } else if (a->field == BF_FENV_SUSTAIN) {
            double sv = a->is_hz ? a->fvalue : ((double)a->value / 15.0);
            if (sv < 0.0) sv = 0.0; if (sv > 1.0) sv = 1.0;
            sc->filter_env.sustain = sv;
            return;
        } else if (a->field == BF_FENV_RELEASE) {
            sc->filter_env.release_ms = a->fvalue < 0.0 ? 0.0 : a->fvalue;
            return;
        } else if (a->field == BF_FENV_DEPTH) {
            double dv = a->fvalue;
            if (dv < -2047.0) dv = -2047.0; if (dv > 2047.0) dv = 2047.0;
            sc->filter_env.depth = dv;
            return;
        } else if (a->field == BF_FENV_TRIG) {
            sc->filter_env.trig_voice = (int)a->value;
            return;
        } else if (a->field == BF_GLOBAL_LFO_TARGET) {
            sc->global_lfo.target = (LfoTarget)a->value;
            return;
        } else if (a->field == BF_GLOBAL_LFO_RATE) {
            sc->global_lfo.rate = a->fvalue < 0.0 ? 0.0 : (a->fvalue > 50.0 ? 50.0 : a->fvalue);
            return;
        } else if (a->field == BF_GLOBAL_LFO_DEPTH) {
            sc->global_lfo.depth = a->fvalue < 0.0 ? 0.0 : a->fvalue;
            return;
        }
    }
    if (sc && a->voice >= 0 && a->voice < 24) {
        ScriptVoiceVib *vb = &sc->vib[a->voice];
        ScriptVoiceLfo *lf = &sc->lfo[a->voice];
        ScriptVoiceTransient *tr = &sc->trans[a->voice];
        if (a->field == BF_FREQ || a->field == BF_FREQ_HZ) {
            if (a->is_hz) {
                vb->base_hz = a->fvalue;
            } else {
                vb->base_hz = ((double)a->value * SID_CLOCK_PAL) / 16777216.0;
            }
            if (vb->detune_cents != 0.0 && vb->base_hz > 0.0) {
                double dh = vb->base_hz * pow(2.0, vb->detune_cents / 1200.0);
                rack_set_voice_freq_hz(rack, a->voice, dh);
                return;
            }
        } else if (a->field == BF_VIRT_DETUNE) {
            double dc = a->fvalue;
            if (dc < -1200.0) dc = -1200.0;
            if (dc > 1200.0) dc = 1200.0;
            vb->detune_cents = dc;
            if (vb->base_hz > 0.0) {
                double dh = vb->base_hz * pow(2.0, vb->detune_cents / 1200.0);
                rack_set_voice_freq_hz(rack, a->voice, dh);
            }
            return;
        } else if (a->field == BF_WAVE) {
            tr->main_wave = (uint8_t)((a->value & 0x0F) << 4);
        } else if (a->field == BF_CTRL) {
            tr->main_wave = (uint8_t)(a->value & 0xF0);
        } else if (a->field == BF_TRI) {
            if (a->value) tr->main_wave |= SID_CTRL_TRI; else tr->main_wave &= ~SID_CTRL_TRI;
        } else if (a->field == BF_SAW) {
            if (a->value) tr->main_wave |= SID_CTRL_SAW; else tr->main_wave &= ~SID_CTRL_SAW;
        } else if (a->field == BF_PULSE) {
            if (a->value) tr->main_wave |= SID_CTRL_PULSE; else tr->main_wave &= ~SID_CTRL_PULSE;
        } else if (a->field == BF_NOISE) {
            if (a->value) tr->main_wave |= SID_CTRL_NOISE; else tr->main_wave &= ~SID_CTRL_NOISE;
        } else if (a->field == BF_PW) {
            lf->base_pw = (uint16_t)(a->value & 0xFFF);
            lf->has_base_pw = true;
        } else if (a->field == BF_PAN) {
            lf->base_pan = (uint8_t)(a->value & 0xFF);
            lf->has_base_pan = true;
        } else if (a->field == BF_GATE) {
            bool on = (a->value != 0);
            if (on && !vb->gate_on) vb->gate_time = 0.0;
            vb->gate_on = on;
            if (on && tr->trans_wave != 0) {
                tr->active = true;
                tr->elapsed_ms = 0.0;
                rack_set_voice_wave(rack, a->voice, tr->trans_wave);
            } else if (!on && tr->active) {
                tr->active = false;
                if (tr->main_wave) rack_set_voice_wave(rack, a->voice, tr->main_wave);
            }
            tr->gate_on = on;
            if (sc->filter_env.depth != 0.0) {
                ScriptFilterEnv *fe = &sc->filter_env;
                int lv3 = (a->voice % 3) + 1;
                bool match = (fe->trig_voice == 0)
                    ? (fe->filter_route == 0 || ((fe->filter_route & (1 << (lv3 - 1))) != 0))
                    : (lv3 == fe->trig_voice);
                if (match) {
                    if (on) {
                        if (fe->attack_ms <= 0.0) {
                            fe->level = 1.0;
                            fe->stage = FENV_DECAY;
                        } else {
                            fe->stage = FENV_ATTACK;
                        }
                    } else if (fe->stage != FENV_IDLE) {
                        fe->stage = FENV_RELEASE;
                    }
                }
            }
        } else if (a->field == BF_TRANS_WAVE) {
            tr->trans_wave = (uint8_t)((a->value & 0x0F) << 4);
            if (tr->trans_wave == 0 && tr->active) {
                tr->active = false;
                if (tr->main_wave) rack_set_voice_wave(rack, a->voice, tr->main_wave);
            }
            return;
        } else if (a->field == BF_TRANS_MS) {
            tr->trans_ms = a->fvalue < 0.0 ? 0.0 : (a->fvalue > 500.0 ? 500.0 : a->fvalue);
            return;
        } else if (a->field == BF_VIB_RATE) {
            vb->vib_rate = a->fvalue < 0.0 ? 0.0 : (a->fvalue > 50.0 ? 50.0 : a->fvalue);
            return;
        } else if (a->field == BF_VIB_DEPTH) {
            vb->vib_depth = a->fvalue < 0.0 ? 0.0 : (a->fvalue > 1200.0 ? 1200.0 : a->fvalue);
            if (vb->vib_depth == 0.0 && vb->base_hz > 0.0) {
                double dh = vb->base_hz * pow(2.0, vb->detune_cents / 1200.0);
                rack_set_voice_freq_hz(rack, a->voice, dh);
            }
            return;
        } else if (a->field == BF_VIB_DELAY) {
            vb->vib_delay = a->fvalue < 0.0 ? 0.0 : a->fvalue;
            return;
        } else if (a->field == BF_LFO_TARGET) {
            lf->target = (LfoTarget)a->value;
            return;
        } else if (a->field == BF_LFO_RATE) {
            lf->rate = a->fvalue < 0.0 ? 0.0 : (a->fvalue > 50.0 ? 50.0 : a->fvalue);
            return;
        } else if (a->field == BF_LFO_DEPTH) {
            lf->depth = a->fvalue < 0.0 ? 0.0 : a->fvalue;
            return;
        }
    }
    script_apply_assign(rack, a);
}

void script_tick(RslabScript *sc, SoundRack *rack, double dt) {
    if (!sc->running || sc->num_blocks == 0) return;

    sc->elapsed_sec += dt;
    double bpm = sc->bpm > 0.0 ? sc->bpm : 120.0;
    double clk = sc->clock_hz > 0.0 ? sc->clock_hz : 985248.0;
    double loop_sec = 0.0;
    if (sc->loop_beats > 0.0) loop_sec += sc->loop_beats * (60.0 / bpm);
    if (sc->loop_milli > 0.0) loop_sec += sc->loop_milli / 1000.0;
    if (sc->loop_cycles > 0.0) loop_sec += sc->loop_cycles / clk;

    if (loop_sec > 0.0 && sc->elapsed_sec >= loop_sec) {
        sc->elapsed_sec -= loop_sec;
        for (int i = 0; i < sc->num_blocks; i++) {
            sc->blocks[i].fired = false;
            sc->blocks[i].next_fire_sec = block_time_sec(sc, &sc->blocks[i]);
        }
    }

    for (int i = 0; i < sc->num_blocks; i++) {
        ScriptBlock *blk = &sc->blocks[i];
        double trig_sec = block_time_sec(sc, blk);
        if (trig_sec < 0.0) trig_sec = 0.0;
        bool fire = false;

        if (blk->trig_type == TRIG_AT) {
            if (!blk->fired && sc->elapsed_sec >= trig_sec) {
                blk->fired = true;
                fire = true;
            }
        } else if (blk->trig_type == TRIG_EVERY) {
            if (trig_sec > 0.0 && sc->elapsed_sec >= blk->next_fire_sec) {
                blk->next_fire_sec += trig_sec;
                fire = true;
            }
        }

        if (fire) {
            for (int a = 0; a < blk->num_assigns; a++) {
                script_apply_assign_ex(sc, rack, &blk->assigns[a]);
            }
        }
    }

    int tv = rack_total_voices(rack);
    if (tv > 24) tv = 24;
    for (int v = 0; v < tv; v++) {
        ScriptVoiceVib *vb = &sc->vib[v];
        if (vb->gate_on) vb->gate_time += dt;
        if (vb->vib_depth > 0.0 && vb->base_hz > 0.0 && vb->gate_on) {
            double rate = (vb->vib_rate > 0.0) ? vb->vib_rate : 5.5;
            double delay_sec = vb->vib_delay / 1000.0;
            double env = 1.0;
            if (delay_sec > 0.0) {
                if (vb->gate_time < delay_sec) env = 0.0;
                else if (vb->gate_time < delay_sec + 0.15) env = (vb->gate_time - delay_sec) / 0.15;
            }
            if (env > 0.0) {
                double cents = vb->detune_cents + vb->vib_depth * env * sin(6.28318530717958647692 * rate * vb->gate_time);
                double mod_hz = vb->base_hz * pow(2.0, cents / 1200.0);
                rack_set_voice_freq_hz(rack, v, mod_hz);
            }
        }
        ScriptVoiceLfo *lf = &sc->lfo[v];
        if (lf->target != LFO_OFF && lf->depth > 0.0) {
            lf->phase_sec += dt;
            double rate = (lf->rate > 0.0) ? lf->rate : 2.0;
            double s = sin(6.28318530717958647692 * rate * lf->phase_sec);
            if (lf->target == LFO_PW) {
                int c, lv;
                if (rack_map_voice(rack, v, &c, &lv) && rack->chips[c].type == CHIP_SID) {
                    int base = lf->has_base_pw ? lf->base_pw : 0x0800;
                    int pw = base + (int)(lf->depth * s + 0.5);
                    if (pw < 0x0080) pw = 0x0080;
                    if (pw > 0x0F80) pw = 0x0F80;
                    int b = lv * 7;
                    sid_poke(&rack->chips[c].sid, (uint16_t)(b + 2), (uint8_t)(pw & 0xFF));
                    sid_poke(&rack->chips[c].sid, (uint16_t)(b + 3), (uint8_t)((pw >> 8) & 0x0F));
                }
            } else if (lf->target == LFO_PAN) {
                int base = lf->has_base_pan ? lf->base_pan : 128;
                int pan = base + (int)(lf->depth * s + 0.5);
                if (pan < 0) pan = 0;
                if (pan > 255) pan = 255;
                rack_set_voice_pan(rack, v, (uint8_t)pan);
            } else if (lf->target == LFO_FREQ && vb->base_hz > 0.0 && vb->gate_on) {
                double mod_hz = vb->base_hz * pow(2.0, (vb->detune_cents + lf->depth * s) / 1200.0);
                rack_set_voice_freq_hz(rack, v, mod_hz);
            }
        }
        ScriptVoiceTransient *tr = &sc->trans[v];
        if (tr->active) {
            tr->elapsed_ms += dt * 1000.0;
            double dur = (tr->trans_ms > 0.0) ? tr->trans_ms : 6.0;
            if (tr->elapsed_ms >= dur) {
                tr->active = false;
                rack_set_voice_wave(rack, v, tr->main_wave ? tr->main_wave : SID_CTRL_PULSE);
            }
        }
    }

    ScriptFilterEnv *fe = &sc->filter_env;
    if (fe->depth != 0.0) {
        double dt_ms = dt * 1000.0;
        if (fe->stage == FENV_ATTACK) {
            double atk = (fe->attack_ms > 0.1) ? fe->attack_ms : 0.1;
            fe->level += dt_ms / atk;
            if (fe->level >= 1.0) { fe->level = 1.0; fe->stage = FENV_DECAY; }
        } else if (fe->stage == FENV_DECAY) {
            double dec = (fe->decay_ms > 0.1) ? fe->decay_ms : 200.0;
            fe->level -= dt_ms / dec;
            if (fe->level <= fe->sustain) { fe->level = fe->sustain; fe->stage = FENV_SUSTAIN; }
        } else if (fe->stage == FENV_SUSTAIN) {
            fe->level = fe->sustain;
        } else if (fe->stage == FENV_RELEASE) {
            double rel = (fe->release_ms > 0.1) ? fe->release_ms : 120.0;
            fe->level -= dt_ms / rel;
            if (fe->level <= 0.0) { fe->level = 0.0; fe->stage = FENV_IDLE; }
        }
    }

    ScriptGlobalLfo *glf = &sc->global_lfo;
    bool lfo_cutoff = (glf->target == LFO_CUTOFF && glf->depth > 0.0);
    if (fe->depth != 0.0 || lfo_cutoff) {
        double lfo_offset = 0.0;
        if (lfo_cutoff) {
            glf->phase_sec += dt;
            double rate = (glf->rate > 0.0) ? glf->rate : 0.5;
            double s = sin(6.28318530717958647692 * rate * glf->phase_sec);
            lfo_offset = glf->depth * s;
        }
        int base = fe->has_base_cutoff ? fe->base_cutoff : (glf->has_base_cutoff ? glf->base_cutoff : 1024);
        int fc = base + (int)(fe->depth * fe->level + lfo_offset + 0.5);
        if (fc < 0) fc = 0;
        if (fc > 2047) fc = 2047;
        for (int c = 0; c < rack->num_chips; c++) {
            if (rack->chips[c].type != CHIP_SID) continue;
            sid_poke(&rack->chips[c].sid, 0x15, (uint8_t)(fc & 0x07));
            sid_poke(&rack->chips[c].sid, 0x16, (uint8_t)((fc >> 3) & 0xFF));
        }
    } else if (glf->target == LFO_VOL && glf->depth > 0.0) {
        glf->phase_sec += dt;
        double rate = (glf->rate > 0.0) ? glf->rate : 0.5;
        double s = sin(6.28318530717958647692 * rate * glf->phase_sec);
        int base = glf->has_base_vol ? glf->base_vol : rack->master_vol;
        int vol = base + (int)(glf->depth * s + 0.5);
        if (vol < 0) vol = 0;
        if (vol > 15) vol = 15;
        rack_set_vol(rack, (uint8_t)vol);
    }
}

void script_print_fields(void) {
    printf("\n--- SID-C RACK & BITFIELDS ---\n");
    printf("Rack:    chip = SID|YM2612|YM2608;  chips = 2 * SID;\n");
    printf("         chip[0] = SID, LEFT;       chip[1] = SID, RIGHT;\n");
    printf("Global:  vol (ZERO_VOLUME..MAX_VOLUME), stereo (STEREO_ON, MONO), bpm, clock_hz, loop_beats, loop_milli, loop_cycles\n");
    printf("Filter:  filter.mode (LP, BP, HP), filter.cutoff, filter.res, filter.route (SID)\n");
    printf("Voice N: v1..v24 + .freq/.note (C4, A#3), .freq_hz (440Hz), .wave (TRI, SAW, PULSE, NOISE)\n");
    printf("         .gate, .attack, .decay, .sustain, .release, .pan (PAN_LEFT, PAN_CENTER, PAN_RIGHT)\n");
    printf("         .algo (0..7), .fb (0..7) [YM2612/YM2608 FM]\n");
    printf("Timing:  beat(N) | milli(MS) | cycle(C) { ... }  |  every ... { ... }\n");
    printf("------------------------------\n");
    fflush(stdout);
}

double script_total_duration_sec(const RslabScript *sc) {
    double bpm = sc->bpm > 0.0 ? sc->bpm : 120.0;
    double clk = sc->clock_hz > 0.0 ? sc->clock_hz : 985248.0;
    double loop_sec = 0.0;
    if (sc->loop_beats > 0.0) loop_sec += sc->loop_beats * (60.0 / bpm);
    if (sc->loop_milli > 0.0) loop_sec += sc->loop_milli / 1000.0;
    if (sc->loop_cycles > 0.0) loop_sec += sc->loop_cycles / clk;
    if (loop_sec > 0.0) return loop_sec;

    double max_t = 0.0;
    for (int i = 0; i < sc->num_blocks; i++) {
        double t = block_time_sec(sc, &sc->blocks[i]);
        if (t > max_t) max_t = t;
    }
    return (max_t > 0.0) ? (max_t + 0.5) : 1.0;
}

void script_seek(RslabScript *sc, SoundRack *rack, double target_sec) {
    if (!sc->loaded) return;
    double dur = sc->total_sec > 0.0 ? sc->total_sec : script_total_duration_sec(sc);
    if (target_sec < 0.0) target_sec = 0.0;
    if (target_sec > dur) target_sec = dur;

    /* Silence all voices and replay top-level setup */
    int tv = rack_total_voices(rack);
    for (int v = 0; v < tv; v++) {
        rack_set_voice_gate(rack, v, false);
    }
    memset(sc->vib, 0, sizeof(sc->vib));
    memset(sc->lfo, 0, sizeof(sc->lfo));
    memset(&sc->global_lfo, 0, sizeof(sc->global_lfo));
    memset(sc->trans, 0, sizeof(sc->trans));
    memset(&sc->filter_env, 0, sizeof(sc->filter_env));
    for (int i = 0; i < sc->setup_count; i++) {
        script_apply_assign_ex(sc, rack, &sc->setup[i]);
    }

    script_reset_playback(sc);
    sc->elapsed_sec = target_sec;

    /* Fast-forward all blocks <= target_sec */
    for (int i = 0; i < sc->num_blocks; i++) {
        ScriptBlock *blk = &sc->blocks[i];
        double trig_sec = block_time_sec(sc, blk);
        if (trig_sec < 0.0) trig_sec = 0.0;
        if (blk->trig_type == TRIG_AT) {
            if (target_sec >= trig_sec) {
                blk->fired = true;
                for (int a = 0; a < blk->num_assigns; a++) {
                    script_apply_assign_ex(sc, rack, &blk->assigns[a]);
                }
            }
        } else if (blk->trig_type == TRIG_EVERY && trig_sec > 0.0) {
            while (blk->next_fire_sec <= target_sec) {
                for (int a = 0; a < blk->num_assigns; a++) {
                    script_apply_assign_ex(sc, rack, &blk->assigns[a]);
                }
                blk->next_fire_sec += trig_sec;
            }
        }
    }

    /* If paused, silence all voices immediately while preserving register state */
    if (!sc->running) {
        rack_silence_all(rack);
    }
}

static const char *sid_demo_src =
    "bpm = 118; loop_beats = 4; vol = MAX_VOLUME; stereo = STEREO_ON;\n"
    "v1.wave = PULSE; v1.pw = PW_NARROW; v1.pan = PAN_LEFT;\n"
    "v1.attack = ATK_INSTANT; v1.decay = DEC_MED; v1.sustain = SUS_HALF; v1.release = REL_FAST;\n"
    "v2.wave = SAW; v2.pan = PAN_CENTER;\n"
    "v2.attack = ATK_INSTANT; v2.decay = DEC_FAST; v2.sustain = SUS_HALF; v2.release = REL_FAST;\n"
    "v3.wave = NOISE; v3.freq = C6; v3.pan = PAN_RIGHT;\n"
    "v3.attack = ATK_INSTANT; v3.decay = DEC_FAST; v3.sustain = SUS_ZERO; v3.release = REL_FAST;\n"
    "filter.mode = LP; filter.cutoff = 750; filter.res = 6; filter.route = ROUTE_V2;\n"
    "beat(0) { v1.freq = A4; v1.gate = ON; v2.freq = A2; v2.gate = ON; }\n"
    "beat(0.5) { v3.gate = ON; }\n"
    "beat(0.5) + milli(35) { v3.gate = OFF; }\n"
    "beat(1) { v1.freq = C5; v2.freq = A3; }\n"
    "beat(1.5) { v3.gate = ON; }\n"
    "beat(1.5) + milli(35) { v3.gate = OFF; }\n"
    "beat(2) { v1.freq = E5; v2.freq = F2; }\n"
    "beat(3) { v1.freq = G5; v2.freq = G2; v3.gate = ON; }\n"
    "beat(3) + milli(45) { v3.gate = OFF; }\n"
    "beat(4) - milli(15) { v1.gate = OFF; v2.gate = OFF; v3.gate = OFF; }\n";

static const char *ym2612_demo_src =
    "bpm = 128; loop_beats = 4; vol = MAX_VOLUME;\n"
    "v1.wave = SAW;   v1.algo = 4; v1.fb = 6; v1.pan = PAN_LEFT;\n"
    "v1.attack = ATK_INSTANT; v1.decay = DEC_MED; v1.sustain = SUS_HALF; v1.release = REL_FAST;\n"
    "v2.wave = PULSE; v2.algo = 4; v2.fb = 4; v2.pan = PAN_CENTER;\n"
    "v2.attack = ATK_INSTANT; v2.decay = DEC_FAST; v2.sustain = SUS_HALF; v2.release = REL_FAST;\n"
    "v3.wave = TRI;   v3.algo = 4; v3.fb = 0; v3.pan = PAN_RIGHT;\n"
    "v3.attack = ATK_INSTANT; v3.decay = DEC_SLOW; v3.sustain = SUS_HALF; v3.release = REL_MED;\n"
    "beat(0) { v1.freq = E4; v1.gate = ON; v2.freq = E2; v2.gate = ON; v3.freq = B4; v3.gate = ON; }\n"
    "beat(1) { v1.freq = G4; v2.freq = E3; }\n"
    "beat(2) { v1.freq = B4; v2.freq = C2; v3.freq = G4; }\n"
    "beat(3) { v1.freq = D5; v2.freq = D2; v3.freq = A4; }\n"
    "beat(4) - milli(15) { v1.gate = OFF; v2.gate = OFF; v3.gate = OFF; }\n";

static const char *ym2608_demo_src =
    "bpm = 132; loop_beats = 4; vol = MAX_VOLUME;\n"
    "v1.wave = SAW;   v1.algo = 4; v1.fb = 5; v1.pan = PAN_LEFT;\n"
    "v1.attack = ATK_INSTANT; v1.decay = DEC_MED; v1.sustain = SUS_HALF; v1.release = REL_FAST;\n"
    "v2.wave = PULSE; v2.algo = 4; v2.fb = 4; v2.pan = PAN_CENTER;\n"
    "v2.attack = ATK_INSTANT; v2.decay = DEC_FAST; v2.sustain = SUS_HALF; v2.release = REL_FAST;\n"
    "v7.wave = PULSE; v7.pan = PAN_LEFT;\n"
    "v7.attack = ATK_INSTANT; v7.decay = DEC_FAST; v7.sustain = SUS_HALF; v7.release = REL_FAST;\n"
    "v9.wave = NOISE; v9.freq = C6; v9.pan = PAN_RIGHT;\n"
    "v9.attack = ATK_INSTANT; v9.decay = DEC_FAST; v9.sustain = SUS_ZERO; v9.release = REL_FAST;\n"
    "beat(0) { v2.freq = A2; v2.gate = ON; v1.freq = A4; v1.gate = ON; v7.freq = E5; v7.gate = ON; }\n"
    "beat(0.5) { v7.freq = A5; v9.gate = ON; }\n"
    "beat(0.5) + milli(35) { v9.gate = OFF; }\n"
    "beat(1) { v1.freq = C5; v7.freq = C6; }\n"
    "beat(1.5) { v2.freq = A3; v9.gate = ON; }\n"
    "beat(1.5) + milli(35) { v9.gate = OFF; }\n"
    "beat(2) { v2.freq = F2; v1.freq = F4; v7.freq = C5; }\n"
    "beat(3) { v1.freq = G4; v2.freq = G2; v9.gate = ON; }\n"
    "beat(3) + milli(45) { v9.gate = OFF; }\n"
    "beat(4) - milli(15) { v1.gate = OFF; v2.gate = OFF; v7.gate = OFF; v9.gate = OFF; }\n";

bool script_start_demo_for_rack(RslabScript *sc, SoundRack *rack) {
    ChipType ctype = rack->chips[0].type;
    script_stop_demo(sc, rack);
    const char *src = (ctype == CHIP_YM2608) ? ym2608_demo_src :
                      (ctype == CHIP_YM2612) ? ym2612_demo_src : sid_demo_src;
    char err[128];
    script_init(sc);
    snprintf(sc->filename, sizeof(sc->filename), "%s Built-in Demo", chip_type_name(ctype));
    snprintf(sc->title, sizeof(sc->title), "%s Built-in Demo", chip_type_name(ctype));
    if (!script_parse_text(sc, rack, src, err, sizeof(err))) return false;
    sc->loaded = true;
    sc->running = true;
    script_reset_playback(sc);
    return true;
}

void script_stop_demo(RslabScript *sc, SoundRack *rack) {
    sc->running = false;
    for (int c = 0; c < rack->num_chips; c++) {
        if (rack->chips[c].type == CHIP_SID) {
            sid_demo_stop(&rack->chips[c].sid);
        }
    }
    rack_silence_all(rack);
}

bool script_is_demo_playing(const RslabScript *sc, const SoundRack *rack) {
    if (rack->chips[0].type == CHIP_SID && rack->chips[0].sid.demo_playing) return true;
    return sc->running;
}

static void write_assign_rslab(FILE *f, const ScriptAssign *a) {
    int vn = a->voice + 1;
    uint32_t v = a->value;
    switch (a->field) {
        case BF_VOL:           fprintf(f, "vol = %u;", v); break;
        case BF_FILTER_MODE:   fprintf(f, "filter.mode = %u;", v); break;
        case BF_FILTER_LP:     fprintf(f, "filter.lp = %s;", v ? "ON" : "OFF"); break;
        case BF_FILTER_BP:     fprintf(f, "filter.bp = %s;", v ? "ON" : "OFF"); break;
        case BF_FILTER_HP:     fprintf(f, "filter.hp = %s;", v ? "ON" : "OFF"); break;
        case BF_V3_OFF:        fprintf(f, "v3_off = %s;", v ? "ON" : "OFF"); break;
        case BF_FILTER_CUTOFF: fprintf(f, "filter.cutoff = %u;", v); break;
        case BF_FILTER_RES:    fprintf(f, "filter.res = %u;", v); break;
        case BF_FILTER_ROUTE:  fprintf(f, "filter.route = %u;", v); break;
        case BF_STEREO:        fprintf(f, "stereo = %s;", v ? "STEREO_ON" : "MONO"); break;
        case BF_FREQ:
            if (a->is_hz) fprintf(f, "v%d.freq_hz = %.2fHz;", vn, a->fvalue);
            else          fprintf(f, "v%d.freq = $%04X;", vn, v);
            break;
        case BF_FREQ_HZ:       fprintf(f, "v%d.freq_hz = %.2fHz;", vn, a->fvalue); break;
        case BF_FREQ_LO:       fprintf(f, "v%d.freq_lo = $%02X;", vn, v); break;
        case BF_FREQ_HI:       fprintf(f, "v%d.freq_hi = $%02X;", vn, v); break;
        case BF_PW:            fprintf(f, "v%d.pw = %u;", vn, v); break;
        case BF_PW_LO:         fprintf(f, "v%d.pw_lo = $%02X;", vn, v); break;
        case BF_PW_HI:         fprintf(f, "v%d.pw_hi = $%02X;", vn, v); break;
        case BF_CTRL:          fprintf(f, "v%d.ctrl = $%02X;", vn, v); break;
        case BF_WAVE:          fprintf(f, "v%d.wave = %u;", vn, v); break;
        case BF_TRI:           fprintf(f, "v%d.tri = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_SAW:           fprintf(f, "v%d.saw = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_PULSE:         fprintf(f, "v%d.pulse = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_NOISE:         fprintf(f, "v%d.noise = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_GATE:          fprintf(f, "v%d.gate = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_SYNC:          fprintf(f, "v%d.sync = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_RING:          fprintf(f, "v%d.ring = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_TEST:          fprintf(f, "v%d.test = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_ATTACK:        fprintf(f, "v%d.attack = %u;", vn, v); break;
        case BF_DECAY:         fprintf(f, "v%d.decay = %u;", vn, v); break;
        case BF_SUSTAIN:       fprintf(f, "v%d.sustain = %u;", vn, v); break;
        case BF_RELEASE:       fprintf(f, "v%d.release = %u;", vn, v); break;
        case BF_PAN:           fprintf(f, "v%d.pan = %u;", vn, v); break;
        case BF_VOICE_FILT:    fprintf(f, "v%d.filter = %s;", vn, v ? "ON" : "OFF"); break;
        case BF_VIB_RATE:      fprintf(f, "v%d.virt_vib_rate = %.2f;", vn, a->fvalue); break;
        case BF_VIB_DEPTH:     fprintf(f, "v%d.virt_vib_depth = %.2f;", vn, a->fvalue); break;
        case BF_VIB_DELAY:     fprintf(f, "v%d.virt_vib_delay = %.1f;", vn, a->fvalue); break;
        case BF_VIRT_DETUNE:   fprintf(f, "v%d.virt_detune = %.1f;", vn, a->fvalue); break;
        case BF_LFO_TARGET:    fprintf(f, "v%d.virt_lfo_target = %s;", vn,
                                       v == LFO_PW ? "PW" : (v == LFO_PAN ? "PAN" : (v == LFO_FREQ ? "FREQ" : "OFF"))); break;
        case BF_LFO_RATE:      fprintf(f, "v%d.virt_lfo_rate = %.2f;", vn, a->fvalue); break;
        case BF_LFO_DEPTH:     fprintf(f, "v%d.virt_lfo_depth = %.2f;", vn, a->fvalue); break;
        case BF_TRANS_WAVE:    fprintf(f, "v%d.virt_transient_wave = %s;", vn,
                                       v == 8 ? "NOISE" : (v == 4 ? "PULSE" : (v == 2 ? "SAW" : (v == 1 ? "TRI" : "OFF")))); break;
        case BF_TRANS_MS:      fprintf(f, "v%d.virt_transient_ms = %.1f;", vn, a->fvalue); break;
        case BF_FENV_ATTACK:   fprintf(f, "virt_filter_env_attack = %.1f;", a->fvalue); break;
        case BF_FENV_DECAY:    fprintf(f, "virt_filter_env_decay = %.1f;", a->fvalue); break;
        case BF_FENV_SUSTAIN:  fprintf(f, "virt_filter_env_sustain = %.0f%%;", (a->is_hz ? a->fvalue : ((double)v / 15.0)) * 100.0); break;
        case BF_FENV_RELEASE:  fprintf(f, "virt_filter_env_release = %.1f;", a->fvalue); break;
        case BF_FENV_DEPTH:    fprintf(f, "virt_filter_env_depth = %.0f;", a->fvalue); break;
        case BF_FENV_TRIG:     fprintf(f, "virt_filter_env_trig = %s;", v == 1 ? "V1" : (v == 2 ? "V2" : (v == 3 ? "V3" : "ANY"))); break;
        case BF_GLOBAL_LFO_TARGET: fprintf(f, "virt_lfo_target = %s;",
                                           v == LFO_CUTOFF ? "CUTOFF" : (v == LFO_VOL ? "VOL" : "OFF")); break;
        case BF_GLOBAL_LFO_RATE:   fprintf(f, "virt_lfo_rate = %.2f;", a->fvalue); break;
        case BF_GLOBAL_LFO_DEPTH:  fprintf(f, "virt_lfo_depth = %.2f;", a->fvalue); break;
        case BF_ALGO:          fprintf(f, "v%d.algo = %u;", vn, v); break;
        case BF_FEEDBACK:      fprintf(f, "v%d.fb = %u;", vn, v); break;
        case BF_PATCH:         fprintf(f, "v%d.patch = %s;", vn,
                                       v == 1 ? "HANDBELL" : (v == 2 ? "BASS" : (v == 3 ? "LEAD" : "EPIANO"))); break;
        default: break;
    }
}

bool script_save_rslab(const RslabScript *sc, const SoundRack *rack, const char *path, char *err_buf, int err_len) {
    FILE *f = fopen(path, "wb");
    if (!f) {
        snprintf(err_buf, err_len, "Cannot write '%s'", path);
        return false;
    }
    fprintf(f, "// Saved by Retro Sound Lab\n");
    if (sc->title[0]) fprintf(f, "// Title: %s\n", sc->title);
    fprintf(f, "\n");

    if (rack) {
        for (int c = 0; c < rack->num_chips; c++) {
            fprintf(f, "chip[%d] = %s, %s;\n", c,
                    chip_type_name(rack->chips[c].type),
                    chip_route_name(rack->chips[c].route));
        }
        fprintf(f, "stereo = %s;\n", rack->stereo ? "STEREO_ON" : "MONO");
    }

    if (sc->bpm > 0.0) fprintf(f, "bpm = %.0f;\n", sc->bpm);
    if (sc->clock_hz > 0.0 && sc->clock_hz != 985248.0) fprintf(f, "clock_hz = %.0f;\n", sc->clock_hz);
    if (sc->loop_beats > 0.0) fprintf(f, "loop_beats = %.0f;\n", sc->loop_beats);
    if (sc->loop_milli > 0.0) fprintf(f, "loop_milli = %.0f;\n", sc->loop_milli);
    if (sc->loop_cycles > 0.0) fprintf(f, "loop_cycles = %.0f;\n", sc->loop_cycles);
    fprintf(f, "\n");

    for (int i = 0; i < sc->setup_count; i++) {
        write_assign_rslab(f, &sc->setup[i]);
        fprintf(f, "\n");
    }
    if (sc->setup_count > 0) fprintf(f, "\n");

    for (int b = 0; b < sc->num_blocks; b++) {
        const ScriptBlock *blk = &sc->blocks[b];
        if (blk->trig_type == TRIG_EVERY) fprintf(f, "every ");
        if (blk->trig_cycles != 0.0 && blk->trig_beats == 0.0 && blk->trig_milli == 0.0) {
            fprintf(f, "cycle(%.0f) {", blk->trig_cycles);
        } else if (blk->trig_beats != 0.0 && blk->trig_milli != 0.0) {
            fprintf(f, "beat(%g) %c milli(%g) {",
                    blk->trig_beats,
                    blk->trig_milli >= 0.0 ? '+' : '-',
                    fabs(blk->trig_milli));
        } else if (blk->trig_beats != 0.0 || blk->trig_milli == 0.0) {
            fprintf(f, "beat(%g) {", blk->trig_beats);
        } else {
            fprintf(f, "milli(%g) {", blk->trig_milli);
        }
        for (int a = 0; a < blk->num_assigns; a++) {
            fprintf(f, " ");
            write_assign_rslab(f, &blk->assigns[a]);
        }
        fprintf(f, " }\n");
    }

    fclose(f);
    return true;
}
