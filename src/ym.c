#include "ym.h"
#include "sid.h"
#include <math.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

#define YM_CLOCK_OPN2 7670454.0 /* NTSC Genesis */

/* Helper: map 4-bit ADSR (0..15) to approximate seconds */
static const float ym_atk_sec[16] = {
    0.002f, 0.008f, 0.015f, 0.025f, 0.040f, 0.060f, 0.080f, 0.110f,
    0.150f, 0.250f, 0.450f, 0.700f, 1.000f, 2.000f, 4.000f, 6.000f
};
static const float ym_dec_sec[16] = {
    0.010f, 0.030f, 0.060f, 0.100f, 0.160f, 0.240f, 0.350f, 0.500f,
    0.750f, 1.200f, 1.800f, 2.600f, 3.800f, 6.000f, 9.000f, 14.00f
};

void ym_init(YmChip *ym, YmModel model, double sample_rate) {
    memset(ym, 0, sizeof(*ym));
    ym->model = model;
    ym->sample_rate = sample_rate > 0.0 ? sample_rate : 44100.0;
    ym_reset(ym);
}

void ym_reset(YmChip *ym) {
    memset(ym->regs, 0, sizeof(ym->regs));
    ym->master_vol = 15;
    ym->stereo = true;

    for (int ch = 0; ch < 6; ch++) {
        memset(&ym->fm[ch], 0, sizeof(ym->fm[ch]));
        ym->fm[ch].algo = 4;     /* Classic 2x2-op FM stack */
        ym->fm[ch].feedback = 4;
        ym->fm[ch].pan_lr = 0xC0; /* L+R center */
        for (int op = 0; op < 4; op++) {
            ym->fm[ch].ops[op].env_state = 3; /* REL */
            ym->fm[ch].ops[op].mul = (op == 0 || op == 2) ? 2 : 1;
            ym->fm[ch].ops[op].tl = (op == 1 || op == 3) ? 2 : 24;
            ym->fm[ch].ops[op].ar = 31;
            ym->fm[ch].ops[op].dr = 10;
            ym->fm[ch].ops[op].sl = 4;
            ym->fm[ch].ops[op].rr = 6;
        }
        ym_set_voice_freq_hz(ym, ch, 261.63);
    }

    for (int s = 0; s < 3; s++) {
        memset(&ym->ssg[s], 0, sizeof(ym->ssg[s]));
        ym->ssg[s].lfsr = 0x1FFFF;
        ym->ssg[s].env_state = 3;
        ym->ssg[s].tone_on = true;
        ym->ssg[s].vol = 15;
        ym->ssg[s].ar = 0;
        ym->ssg[s].dr = 4;
        ym->ssg[s].sl = 10;
        ym->ssg[s].rr = 4;
        ym->ssg[s].pan = 128;
        ym_set_voice_freq_hz(ym, 6 + s, 440.0);
    }
}

int ym_voice_count(const YmChip *ym) {
    return (ym->model == YM_TYPE_2608) ? 9 : 6;
}

void ym_poke(YmChip *ym, int port, uint8_t addr, uint8_t val) {
    if (port < 0 || port > 1) return;
    ym->regs[port][addr] = val;

    /* Global Port 0 Key-On/Off ($28) */
    if (port == 0 && addr == 0x28) {
        int ch = val & 0x07;
        if (ch >= 4) ch -= 1; /* OPN2 channels 0..2, 4..6 -> 0..5 */
        if (ch >= 0 && ch < 6) {
            uint8_t op_mask = (val >> 4) & 0x0F;
            ym->fm[ch].key_on = (op_mask != 0);
            for (int op = 0; op < 4; op++) {
                if (op_mask & (1 << op)) {
                    ym->fm[ch].ops[op].env_state = 0; /* ATK */
                } else {
                    ym->fm[ch].ops[op].env_state = 3; /* REL */
                }
            }
        }
        return;
    }

    /* Channel registers ($A0..$B6) */
    int ch_base = port * 3;
    if (addr >= 0xA0 && addr <= 0xA2) {
        int ch = ch_base + (addr - 0xA0);
        ym->fm[ch].fnum = (ym->fm[ch].fnum & 0x0700) | val;
    } else if (addr >= 0xA4 && addr <= 0xA6) {
        int ch = ch_base + (addr - 0xA4);
        ym->fm[ch].fnum = (ym->fm[ch].fnum & 0x00FF) | ((uint16_t)(val & 0x07) << 8);
        ym->fm[ch].block = (val >> 3) & 0x07;
    } else if (addr >= 0xB0 && addr <= 0xB2) {
        int ch = ch_base + (addr - 0xB0);
        ym->fm[ch].algo = val & 0x07;
        ym->fm[ch].feedback = (val >> 3) & 0x07;
    } else if (addr >= 0xB4 && addr <= 0xB6) {
        int ch = ch_base + (addr - 0xB4);
        ym->fm[ch].pan_lr = val & 0xC0;
    } else if (addr >= 0x30 && addr <= 0x8F) {
        /* Operator registers: slot = (addr - 0x30) / 0x10, op = ((addr>>2)&3), ch_off = addr&3 */
        int ch_off = addr & 0x03;
        if (ch_off < 3) {
            int ch = ch_base + ch_off;
            static const int op_map[4] = {0, 2, 1, 3}; /* YM operator order S1,S3,S2,S4 */
            int op = op_map[(addr >> 2) & 0x03];
            uint8_t grp = addr & 0xF0;
            if (grp == 0x30) ym->fm[ch].ops[op].mul = val & 0x0F;
            else if (grp == 0x40) ym->fm[ch].ops[op].tl = val & 0x7F;
            else if (grp == 0x50) ym->fm[ch].ops[op].ar = val & 0x1F;
            else if (grp == 0x60) ym->fm[ch].ops[op].dr = val & 0x1F;
            else if (grp == 0x80) {
                ym->fm[ch].ops[op].sl = (val >> 4) & 0x0F;
                ym->fm[ch].ops[op].rr = val & 0x0F;
            }
        }
    }
}

uint8_t ym_peek(const YmChip *ym, int port, uint8_t addr) {
    if (port < 0 || port > 1) return 0;
    return ym->regs[port][addr];
}

void ym_set_voice_freq_hz(YmChip *ym, int v, double hz) {
    if (v < 0 || v >= ym_voice_count(ym)) return;
    if (hz < 1.0) hz = 1.0;

    if (v < 6) {
        /* Convert Hz to OPN2 F-Num (11-bit) + Block (3-bit) */
        int block = 4;
        double fnum_f = (hz * 144.0 * (double)(1 << (20 - block))) / YM_CLOCK_OPN2;
        while (fnum_f >= 2048.0 && block < 7) {
            block++;
            fnum_f /= 2.0;
        }
        while (fnum_f < 512.0 && block > 0) {
            block--;
            fnum_f *= 2.0;
        }
        if (fnum_f > 2047.0) fnum_f = 2047.0;
        if (fnum_f < 0.0) fnum_f = 0.0;
        uint16_t fn = (uint16_t)(fnum_f + 0.5);
        ym->fm[v].fnum = fn;
        ym->fm[v].block = (uint8_t)block;

        int port = v / 3;
        int off = v % 3;
        ym->regs[port][0xA4 + off] = (uint8_t)(((block & 7) << 3) | ((fn >> 8) & 7));
        ym->regs[port][0xA0 + off] = (uint8_t)(fn & 0xFF);
    } else {
        int s = v - 6;
        double per = (YM_CLOCK_OPN2 / 64.0) / hz;
        if (per > 4095.0) per = 4095.0;
        if (per < 1.0) per = 1.0;
        ym->ssg[s].period = (uint16_t)(per + 0.5);
        ym->regs[0][s * 2 + 0] = (uint8_t)(ym->ssg[s].period & 0xFF);
        ym->regs[0][s * 2 + 1] = (uint8_t)((ym->ssg[s].period >> 8) & 0x0F);
    }
}

double ym_get_voice_freq_hz(const YmChip *ym, int v) {
    if (v < 0 || v >= ym_voice_count(ym)) return 0.0;
    if (v < 6) {
        uint16_t fn = ym->fm[v].fnum;
        uint8_t blk = ym->fm[v].block;
        return ((double)fn * YM_CLOCK_OPN2) / (144.0 * (double)(1 << (20 - blk)));
    } else {
        int s = v - 6;
        if (ym->ssg[s].period == 0) return 0.0;
        return (YM_CLOCK_OPN2 / 64.0) / (double)ym->ssg[s].period;
    }
}

void ym_set_voice_gate(YmChip *ym, int v, bool on) {
    if (v < 0 || v >= ym_voice_count(ym)) return;
    if (v < 6) {
        ym->fm[v].key_on = on;
        for (int op = 0; op < 4; op++) {
            ym->fm[v].ops[op].env_state = on ? 0 : 3;
        }
    } else {
        int s = v - 6;
        ym->ssg[s].gate = on;
        ym->ssg[s].env_state = on ? 0 : 3;
    }
}

bool ym_get_voice_gate(const YmChip *ym, int v) {
    if (v < 0 || v >= ym_voice_count(ym)) return false;
    return (v < 6) ? ym->fm[v].key_on : ym->ssg[v - 6].gate;
}

void ym_set_voice_wave(YmChip *ym, int v, uint8_t sid_wave_bits) {
    if (v < 0 || v >= ym_voice_count(ym)) return;
    if (v < 6) {
        /* Map abstract SID waveforms to characteristic 4-op FM timbres */
        if (sid_wave_bits & SID_CTRL_NOISE) {
            ym->fm[v].algo = 0;
            ym->fm[v].feedback = 7;
            ym->fm[v].ops[0].mul = 7; ym->fm[v].ops[0].tl = 8;
            ym->fm[v].ops[1].mul = 11; ym->fm[v].ops[1].tl = 12;
            ym->fm[v].ops[2].mul = 5; ym->fm[v].ops[2].tl = 14;
            ym->fm[v].ops[3].mul = 1; ym->fm[v].ops[3].tl = 10;
        } else if (sid_wave_bits & SID_CTRL_SAW) {
            /* Bright FM Brass / Sawtooth */
            ym->fm[v].algo = 4;
            ym->fm[v].feedback = 6;
            ym->fm[v].ops[0].mul = 1; ym->fm[v].ops[0].tl = 20;
            ym->fm[v].ops[1].mul = 1; ym->fm[v].ops[1].tl = 8;
            ym->fm[v].ops[2].mul = 2; ym->fm[v].ops[2].tl = 26;
            ym->fm[v].ops[3].mul = 1; ym->fm[v].ops[3].tl = 10;
        } else if (sid_wave_bits & SID_CTRL_PULSE) {
            /* Hollow Woody / Square FM */
            ym->fm[v].algo = 4;
            ym->fm[v].feedback = 3;
            ym->fm[v].ops[0].mul = 2; ym->fm[v].ops[0].tl = 22;
            ym->fm[v].ops[1].mul = 1; ym->fm[v].ops[1].tl = 8;
            ym->fm[v].ops[2].mul = 4; ym->fm[v].ops[2].tl = 34;
            ym->fm[v].ops[3].mul = 1; ym->fm[v].ops[3].tl = 12;
        } else if (sid_wave_bits & SID_CTRL_TRI) {
            /* Warm Flute / E-Piano FM */
            ym->fm[v].algo = 4;
            ym->fm[v].feedback = 0;
            ym->fm[v].ops[0].mul = 2; ym->fm[v].ops[0].tl = 38;
            ym->fm[v].ops[1].mul = 1; ym->fm[v].ops[1].tl = 8;
            ym->fm[v].ops[2].mul = 3; ym->fm[v].ops[2].tl = 45;
            ym->fm[v].ops[3].mul = 1; ym->fm[v].ops[3].tl = 12;
        }
    } else {
        int s = v - 6;
        ym->ssg[s].noise_on = (sid_wave_bits & SID_CTRL_NOISE) != 0;
        ym->ssg[s].tone_on = ((sid_wave_bits & (SID_CTRL_TRI | SID_CTRL_SAW | SID_CTRL_PULSE)) != 0) || !ym->ssg[s].noise_on;
    }
}

void ym_set_voice_adsr(YmChip *ym, int v, uint8_t a, uint8_t d, uint8_t s, uint8_t r) {
    if (v < 0 || v >= ym_voice_count(ym)) return;
    if (v < 6) {
        uint8_t ar = (uint8_t)(31 - (a & 0x0F) * 2);
        uint8_t dr = (uint8_t)(31 - (d & 0x0F) * 2);
        uint8_t sl = (uint8_t)(15 - (s & 0x0F)); /* YM SL: 0=max, 15=min */
        uint8_t rr = (uint8_t)(15 - (r & 0x0F));
        for (int op = 0; op < 4; op++) {
            ym->fm[v].ops[op].ar = ar;
            ym->fm[v].ops[op].dr = dr;
            ym->fm[v].ops[op].sl = sl;
            ym->fm[v].ops[op].rr = rr;
        }
    } else {
        int idx = v - 6;
        ym->ssg[idx].ar = a & 0x0F;
        ym->ssg[idx].dr = d & 0x0F;
        ym->ssg[idx].sl = s & 0x0F;
        ym->ssg[idx].rr = r & 0x0F;
    }
}

void ym_set_voice_pan(YmChip *ym, int v, uint8_t pan) {
    if (v < 0 || v >= ym_voice_count(ym)) return;
    if (v < 6) {
        if (pan < 85) ym->fm[v].pan_lr = 0x80;       /* L */
        else if (pan > 170) ym->fm[v].pan_lr = 0x40; /* R */
        else ym->fm[v].pan_lr = 0xC0;                /* L+R */
    } else {
        ym->ssg[v - 6].pan = pan;
    }
}

void ym_set_algo(YmChip *ym, int v, uint8_t algo) {
    if (v >= 0 && v < 6) ym->fm[v].algo = algo & 0x07;
}

void ym_set_feedback(YmChip *ym, int v, uint8_t fb) {
    if (v >= 0 && v < 6) ym->fm[v].feedback = fb & 0x07;
}

void ym_apply_patch(YmChip *ym, int v, int patch_id) {
    if (v < 0 || v >= 6) return;
    /* Note: ym->fm[v].ops[op] uses YM register polarity:
     * ar: 31=instant .. 0=slowest, dr: 31=fastest .. 0=slowest (wait: a4=(31-ar)>>1, d4=(31-dr)>>1)
     * sl: 0=max sustain .. 15=zero sustain, rr: 0=fastest .. 15=slowest (r4=15-rr) */
    if (patch_id == 1) {
        /* Handbell: pure crystalline FM bell (3:1 + 7:2), fast strike + long ~1.5s ring */
        ym->fm[v].algo = 4;
        ym->fm[v].feedback = 0;
        const uint8_t muls[4] = { 3, 1, 7, 2 };
        const uint8_t tls[4]  = { 24, 0, 32, 14 };
        const uint8_t drs[4]  = { 19, 9, 17, 11 };
        const uint8_t sls[4]  = { 15, 15, 15, 15 };
        const uint8_t rrs[4]  = { 7, 5, 7, 6 };
        for (int op = 0; op < 4; op++) {
            ym->fm[v].ops[op].mul = muls[op];
            ym->fm[v].ops[op].tl  = tls[op];
            ym->fm[v].ops[op].ar  = 31;
            ym->fm[v].ops[op].dr  = drs[op];
            ym->fm[v].ops[op].sl  = sls[op];
            ym->fm[v].ops[op].rr  = rrs[op];
        }
    } else if (patch_id == 2) {
        /* FM Bass: punchy attack transient settling into warm fundamental */
        ym->fm[v].algo = 4;
        ym->fm[v].feedback = 3;
        const uint8_t muls[4] = { 1, 1, 2, 1 };
        const uint8_t tls[4]  = { 20, 0, 26, 2 };
        const uint8_t drs[4]  = { 19, 15, 17, 15 };
        const uint8_t sls[4]  = { 12, 4, 14, 4 };
        const uint8_t rrs[4]  = { 8, 8, 8, 8 };
        for (int op = 0; op < 4; op++) {
            ym->fm[v].ops[op].mul = muls[op];
            ym->fm[v].ops[op].tl  = tls[op];
            ym->fm[v].ops[op].ar  = 31;
            ym->fm[v].ops[op].dr  = drs[op];
            ym->fm[v].ops[op].sl  = sls[op];
            ym->fm[v].ops[op].rr  = rrs[op];
        }
    } else if (patch_id == 3) {
        /* Synth Lead: bright Genesis/DX lead */
        ym->fm[v].algo = 4;
        ym->fm[v].feedback = 4;
        const uint8_t muls[4] = { 1, 1, 2, 1 };
        const uint8_t tls[4]  = { 22, 0, 28, 2 };
        const uint8_t drs[4]  = { 21, 23, 19, 23 };
        const uint8_t sls[4]  = { 5, 3, 7, 3 };
        const uint8_t rrs[4]  = { 8, 8, 8, 8 };
        for (int op = 0; op < 4; op++) {
            ym->fm[v].ops[op].mul = muls[op];
            ym->fm[v].ops[op].tl  = tls[op];
            ym->fm[v].ops[op].ar  = 31;
            ym->fm[v].ops[op].dr  = drs[op];
            ym->fm[v].ops[op].sl  = sls[op];
            ym->fm[v].ops[op].rr  = rrs[op];
        }
    } else {
        /* E-Piano: warm Rhodes body (1:1) + gentle chime tine (4:1, no high-freq aliasing) */
        ym->fm[v].algo = 4;
        ym->fm[v].feedback = 1;
        const uint8_t muls[4] = { 1, 1, 4, 1 };
        const uint8_t tls[4]  = { 26, 1, 30, 3 };
        const uint8_t drs[4]  = { 19, 15, 21, 15 };
        const uint8_t sls[4]  = { 13, 5, 15, 6 };
        const uint8_t rrs[4]  = { 8, 7, 8, 7 };
        for (int op = 0; op < 4; op++) {
            ym->fm[v].ops[op].mul = muls[op];
            ym->fm[v].ops[op].tl  = tls[op];
            ym->fm[v].ops[op].ar  = 31;
            ym->fm[v].ops[op].dr  = drs[op];
            ym->fm[v].ops[op].sl  = sls[op];
            ym->fm[v].ops[op].rr  = rrs[op];
        }
    }
}

static float step_ym_env(int *state, float *lvl, uint8_t a4, uint8_t d4, uint8_t s4, uint8_t r4, float dt) {
    float s_lvl = (float)s4 / 15.0f;
    switch (*state) {
        case 0: /* ATK */
            *lvl += dt / ym_atk_sec[a4 & 15];
            if (*lvl >= 1.0f) { *lvl = 1.0f; *state = 1; }
            break;
        case 1: { /* DEC */
            float coeff = expf(-dt / (ym_dec_sec[d4 & 15] * 0.35f));
            *lvl = s_lvl + (*lvl - s_lvl) * coeff;
            if (fabsf(*lvl - s_lvl) < 0.002f) { *lvl = s_lvl; *state = 2; }
            break;
        }
        case 2: /* SUS */
            *lvl = s_lvl;
            break;
        default: /* REL */
            *lvl *= expf(-dt / (ym_dec_sec[r4 & 15] * 0.35f));
            if (*lvl < 0.0005f) *lvl = 0.0f;
            break;
    }
    return *lvl;
}

void ym_render_stereo(YmChip *ym, float *out_lr, int num_frames) {
    float dt = 1.0f / (float)ym->sample_rate;
    float mvol = (float)(ym->master_vol & 0x0F) / 15.0f;

    for (int i = 0; i < num_frames; i++) {
        float l = 0.0f, r = 0.0f;

        /* 6 FM channels */
        for (int ch = 0; ch < 6; ch++) {
            double hz = ym_get_voice_freq_hz(ym, ch);
            float op_out[4] = {0};

            /* Step operator phases & envelopes */
            float env[4];
            uint32_t ph[4];
            for (int op = 0; op < 4; op++) {
                YmOp *o = &ym->fm[ch].ops[op];
                float mult = (o->mul == 0) ? 0.5f : (float)o->mul;
                uint32_t inc = (uint32_t)(((hz * mult) / ym->sample_rate) * 16777216.0);
                o->phase = (o->phase + inc) & 0xFFFFFF;
                ph[op] = o->phase;

                uint8_t a4 = (uint8_t)((31 - (o->ar & 31)) >> 1);
                uint8_t d4 = (uint8_t)((31 - (o->dr & 31)) >> 1);
                uint8_t s4 = (uint8_t)(15 - (o->sl & 15));
                uint8_t r4 = (uint8_t)(15 - (o->rr & 15));
                float e = step_ym_env(&o->env_state, &o->env_level, a4, d4, s4, r4, dt);
                float tl_gain = powf(10.0f, -0.0375f * (float)(o->tl & 127));
                env[op] = e * tl_gain;
            }

            /* Op 1 with feedback */
            float fb_scale = (ym->fm[ch].feedback > 0) ? (float)(1 << (ym->fm[ch].feedback - 1)) * 0.08f : 0.0f;
            float fb_mod = 0.5f * (ym->fm[ch].fb_prev[0] + ym->fm[ch].fb_prev[1]) * fb_scale;
            float p0 = ((float)ph[0] / 16777216.0f) * (float)(2.0 * M_PI) + fb_mod;
            op_out[0] = sinf(p0) * env[0];
            ym->fm[ch].fb_prev[1] = ym->fm[ch].fb_prev[0];
            ym->fm[ch].fb_prev[0] = op_out[0];

            /* Helper macro for phase-modulated sine */
            #define OP_SIN(idx, mod) (sinf(((float)ph[idx] / 16777216.0f) * (float)(2.0 * M_PI) + (mod) * 4.5f) * env[idx])

            float ch_out = 0.0f;
            switch (ym->fm[ch].algo & 7) {
                case 0: /* 1->2->3->4 */
                    op_out[1] = OP_SIN(1, op_out[0]);
                    op_out[2] = OP_SIN(2, op_out[1]);
                    op_out[3] = OP_SIN(3, op_out[2]);
                    ch_out = op_out[3];
                    break;
                case 1: /* (1+2)->3->4 */
                    op_out[1] = OP_SIN(1, 0.0f);
                    op_out[2] = OP_SIN(2, op_out[0] + op_out[1]);
                    op_out[3] = OP_SIN(3, op_out[2]);
                    ch_out = op_out[3];
                    break;
                case 2: /* (1+(2->3))->4 */
                    op_out[1] = OP_SIN(1, 0.0f);
                    op_out[2] = OP_SIN(2, op_out[1]);
                    op_out[3] = OP_SIN(3, op_out[0] + op_out[2]);
                    ch_out = op_out[3];
                    break;
                case 3: /* ((1->2)+3)->4 */
                    op_out[1] = OP_SIN(1, op_out[0]);
                    op_out[2] = OP_SIN(2, 0.0f);
                    op_out[3] = OP_SIN(3, op_out[1] + op_out[2]);
                    ch_out = op_out[3];
                    break;
                case 4: /* (1->2) + (3->4) */
                    op_out[1] = OP_SIN(1, op_out[0]);
                    op_out[2] = OP_SIN(2, 0.0f);
                    op_out[3] = OP_SIN(3, op_out[2]);
                    ch_out = 0.5f * (op_out[1] + op_out[3]);
                    break;
                case 5: /* 1->(2+3+4) */
                    op_out[1] = OP_SIN(1, op_out[0]);
                    op_out[2] = OP_SIN(2, op_out[0]);
                    op_out[3] = OP_SIN(3, op_out[0]);
                    ch_out = 0.33f * (op_out[1] + op_out[2] + op_out[3]);
                    break;
                case 6: /* (1->2) + 3 + 4 */
                    op_out[1] = OP_SIN(1, op_out[0]);
                    op_out[2] = OP_SIN(2, 0.0f);
                    op_out[3] = OP_SIN(3, 0.0f);
                    ch_out = 0.33f * (op_out[1] + op_out[2] + op_out[3]);
                    break;
                case 7: /* 1 + 2 + 3 + 4 */
                    op_out[1] = OP_SIN(1, 0.0f);
                    op_out[2] = OP_SIN(2, 0.0f);
                    op_out[3] = OP_SIN(3, 0.0f);
                    ch_out = 0.25f * (op_out[0] + op_out[1] + op_out[2] + op_out[3]);
                    break;
            }
            #undef OP_SIN

            ym->scope_v[ch][ym->scope_pos] = ch_out;
            if (!ym->voice_muted[ch]) {
                float gl = (ym->fm[ch].pan_lr & 0x80) ? 1.0f : 0.0f;
                float gr = (ym->fm[ch].pan_lr & 0x40) ? 1.0f : 0.0f;
                if (!ym->stereo) { gl = 0.7071f; gr = 0.7071f; }
                l += ch_out * 0.38f * gl;
                r += ch_out * 0.38f * gr;
            }
        }

        /* 3 SSG channels for YM2608 */
        if (ym->model == YM_TYPE_2608) {
            for (int s = 0; s < 3; s++) {
                double hz = ym_get_voice_freq_hz(ym, 6 + s);
                uint32_t old_ph = ym->ssg[s].phase;
                uint32_t inc = (uint32_t)((hz / ym->sample_rate) * 16777216.0);
                ym->ssg[s].phase = (ym->ssg[s].phase + inc) & 0xFFFFFF;
                if (!(old_ph & 0x800000) && (ym->ssg[s].phase & 0x800000)) {
                    uint32_t r17 = ym->ssg[s].lfsr;
                    uint32_t bit = ((r17 >> 16) ^ (r17 >> 13)) & 1;
                    ym->ssg[s].lfsr = ((r17 << 1) | bit) & 0x1FFFF;
                    if (ym->ssg[s].lfsr == 0) ym->ssg[s].lfsr = 0x1FFFF;
                }
                float env = step_ym_env(&ym->ssg[s].env_state, &ym->ssg[s].env_level,
                                        ym->ssg[s].ar, ym->ssg[s].dr, ym->ssg[s].sl, ym->ssg[s].rr, dt);
                float tone = (ym->ssg[s].phase & 0x800000) ? 1.0f : -1.0f;
                float nz = (ym->ssg[s].lfsr & 1) ? 1.0f : -1.0f;
                float sig = 0.0f;
                if (ym->ssg[s].tone_on && ym->ssg[s].noise_on) sig = 0.5f * (tone + nz);
                else if (ym->ssg[s].noise_on) sig = nz;
                else if (ym->ssg[s].tone_on) sig = tone;

                ym->scope_v[6 + s][ym->scope_pos] = sig * env;
                if (!ym->voice_muted[6 + s]) {
                    float sv = sig * env * ((float)ym->ssg[s].vol / 15.0f) * 0.14f;
                    float gl = 0.7071f, gr = 0.7071f;
                    if (ym->stereo) {
                        float pan = (float)ym->ssg[s].pan / 255.0f;
                        gl = cosf(pan * (float)(M_PI * 0.5));
                        gr = sinf(pan * (float)(M_PI * 0.5));
                    }
                    l += sv * gl;
                    r += sv * gr;
                }
            }
        }

        ym->scope_pos = (ym->scope_pos + 1) % 1024;
        out_lr[i * 2 + 0] = l * mvol;
        out_lr[i * 2 + 1] = r * mvol;
    }
}
