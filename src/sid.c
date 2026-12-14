#include "sid.h"
#include <math.h>
#include <string.h>
#include <ctype.h>
#include <stdio.h>
#include <stdlib.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Authentic SID-inspired ADSR time tables (in seconds) */
static const float attack_times[16] = {
    0.002f, 0.008f, 0.016f, 0.024f,
    0.038f, 0.056f, 0.068f, 0.080f,
    0.100f, 0.250f, 0.500f, 0.800f,
    1.000f, 3.000f, 5.000f, 8.000f
};

static const float decay_release_times[16] = {
    0.006f, 0.024f, 0.048f, 0.072f,
    0.114f, 0.168f, 0.204f, 0.240f,
    0.300f, 0.750f, 1.500f, 2.400f,
    3.000f, 9.000f, 15.00f, 24.00f
};

static int map_addr(uint16_t addr) {
    if (addr < SID_NUM_REGS) {
        return (int)addr;
    }
    if (addr >= SID_BASE_ADDR && addr < SID_BASE_ADDR + SID_NUM_REGS) {
        return (int)(addr - SID_BASE_ADDR);
    }
    return -1;
}

void sid_init(SidChip *sid, double sample_rate) {
    memset(sid, 0, sizeof(*sid));
    sid->sample_rate = sample_rate > 0 ? sample_rate : 44100.0;
    sid_reset(sid);
}

void sid_reset(SidChip *sid) {
    memset(sid->regs, 0, sizeof(sid->regs));
    memset(sid->voices, 0, sizeof(sid->voices));
    for (int i = 0; i < 3; i++) {
        sid->voices[i].lfsr = 0x7FFFF8; /* Non-zero seed for 23-bit LFSR */
        sid->voices[i].env_state = ENV_RELEASE;
    }
    sid->filt_lp_l = sid->filt_bp_l = 0.0f;
    sid->filt_lp_r = sid->filt_bp_r = 0.0f;
    memset(sid->scope_l, 0, sizeof(sid->scope_l));
    memset(sid->scope_r, 0, sizeof(sid->scope_r));
    sid->scope_pos = 0;
    sid->demo_playing = false;
    sid->demo_timer = 0.0;
    sid->demo_step = 0;

    /* Default settings: Max volume, Stereo ON with nice L/C/R spread */
    sid->regs[0x18] = 0x0F; /* Volume 15 */
    sid->regs[0x1D] = 0x30; /* Voice 1 Pan: Left-ish */
    sid->regs[0x1E] = 0x80; /* Voice 2 Pan: Center */
    sid->regs[0x1F] = 0xCF; /* Voice 3 Pan: Right-ish */
    sid->regs[0x20] = 0x01; /* Stereo ON */

    /* Load a pleasant default patch on Voice 1 so user can play keys right away */
    sid_load_preset(sid, PRESET_LEAD);
}

void sid_poke(SidChip *sid, uint16_t addr, uint8_t val) {
    int idx = map_addr(addr);
    if (idx < 0) return;

    sid->regs[idx] = val;

    /* Handle gate transitions immediately for crisp response */
    if (idx == 0x04 || idx == 0x0B || idx == 0x12) {
        int v = idx / 7;
        uint8_t gate = val & SID_CTRL_GATE;
        if (gate && !sid->voices[v].prev_gate) {
            sid->voices[v].env_state = ENV_ATTACK;
        } else if (!gate && sid->voices[v].prev_gate) {
            sid->voices[v].env_state = ENV_RELEASE;
        }
        sid->voices[v].prev_gate = gate;
        if (val & SID_CTRL_TEST) {
            sid->voices[v].phase = 0;
        }
    }
}

uint8_t sid_peek(const SidChip *sid, uint16_t addr) {
    int idx = map_addr(addr);
    if (idx < 0) return 0;

    /* $D41B = OSC3 output, $D41C = ENV3 output (read-only SID registers) */
    if (idx == 0x1B) {
        return (uint8_t)((sid->voices[2].last_out * 0.5f + 0.5f) * 255.0f);
    }
    if (idx == 0x1C) {
        return (uint8_t)(sid->voices[2].env_level * 255.0f);
    }
    return sid->regs[idx];
}

void sid_set_stereo(SidChip *sid, bool enabled) {
    if (enabled) {
        sid->regs[0x20] |= 0x01;
    } else {
        sid->regs[0x20] &= ~0x01;
    }
}

bool sid_is_stereo(const SidChip *sid) {
    return (sid->regs[0x20] & 0x01) != 0;
}

void sid_set_pan(SidChip *sid, int voice_idx, uint8_t pan) {
    if (voice_idx >= 0 && voice_idx < 3) {
        sid->regs[0x1D + voice_idx] = pan;
    }
}

void sid_set_voice_freq_hz(SidChip *sid, int voice_idx, double hz) {
    if (voice_idx < 0 || voice_idx >= 3) return;
    if (hz < 0.0) hz = 0.0;
    double word = (hz * 16777216.0) / SID_CLOCK_PAL;
    if (word > 65535.0) word = 65535.0;
    uint16_t f = (uint16_t)(word + 0.5);
    int base = voice_idx * 7;
    sid->regs[base + 0] = (uint8_t)(f & 0xFF);
    sid->regs[base + 1] = (uint8_t)((f >> 8) & 0xFF);
}

double sid_get_voice_freq_hz(const SidChip *sid, int voice_idx) {
    if (voice_idx < 0 || voice_idx >= 3) return 0.0;
    int base = voice_idx * 7;
    uint16_t f = (uint16_t)sid->regs[base + 0] | ((uint16_t)sid->regs[base + 1] << 8);
    return ((double)f * SID_CLOCK_PAL) / 16777216.0;
}

const char *sid_preset_name(SidPreset p) {
    switch (p) {
        case PRESET_INIT:       return "Init";
        case PRESET_LEAD:       return "C64 Lead";
        case PRESET_BASS:       return "Fat Bass";
        case PRESET_PAD:        return "PWM Pad";
        case PRESET_ARP:        return "3-Voice Arp";
        case PRESET_LASER:      return "Sci-Fi";
        case PRESET_NOISE_DRUM: return "Noise/Perc";
        default:                return "Unknown";
    }
}

void sid_load_preset(SidChip *sid, SidPreset p) {
    uint8_t stereo_reg = sid->regs[0x20];
    uint8_t vol = sid->regs[0x18] & 0x0F;
    if (vol == 0) vol = 15;

    /* Clear voice & filter regs, keep stereo pans & mode */
    for (int i = 0; i <= 0x17; i++) sid->regs[i] = 0;
    sid->regs[0x18] = vol;
    sid->regs[0x20] = stereo_reg;

    /* Default stereo spread */
    sid->regs[0x1D] = 0x30;
    sid->regs[0x1E] = 0x80;
    sid->regs[0x1F] = 0xCF;

    switch (p) {
        case PRESET_INIT:
            sid_set_voice_freq_hz(sid, 0, 261.63);
            sid->regs[0x03] = 0x08; /* 50% PW */
            sid->regs[0x04] = SID_CTRL_PULSE;
            sid->regs[0x05] = 0x04;
            sid->regs[0x06] = 0xA4;
            break;

        case PRESET_LEAD:
            sid_set_voice_freq_hz(sid, 0, 440.0);
            sid->regs[0x02] = 0x00;
            sid->regs[0x03] = 0x05; /* ~31% pulse width */
            sid->regs[0x04] = SID_CTRL_PULSE;
            sid->regs[0x05] = 0x16; /* A=1, D=6 */
            sid->regs[0x06] = 0xB5; /* S=11, R=5 */
            /* Slight LP filter warmth */
            sid->regs[0x15] = 0x00;
            sid->regs[0x16] = 0xB0;
            sid->regs[0x17] = 0x41; /* Res=4, Filt1 */
            sid->regs[0x18] = vol | SID_FILT_LP;
            break;

        case PRESET_BASS:
            sid_set_voice_freq_hz(sid, 0, 110.0);
            sid->regs[0x04] = SID_CTRL_SAW;
            sid->regs[0x05] = 0x05; /* A=0, D=5 */
            sid->regs[0x06] = 0x84; /* S=8, R=4 */
            sid->regs[0x15] = 0x00;
            sid->regs[0x16] = 0x45; /* Punchy low cutoff */
            sid->regs[0x17] = 0x81; /* Res=8, Filt1 */
            sid->regs[0x18] = vol | SID_FILT_LP;
            break;

        case PRESET_PAD:
            sid_set_voice_freq_hz(sid, 0, 261.63);
            sid_set_voice_freq_hz(sid, 1, 329.63);
            sid_set_voice_freq_hz(sid, 2, 392.00);
            for (int v = 0; v < 3; v++) {
                int b = v * 7;
                sid->regs[b + 3] = (v == 1) ? 0x04 : 0x08;
                sid->regs[b + 4] = SID_CTRL_SAW | SID_CTRL_TRI;
                sid->regs[b + 5] = 0x88; /* Slow attack */
                sid->regs[b + 6] = 0xC9; /* High sustain, slow release */
            }
            sid->regs[0x16] = 0x68;
            sid->regs[0x17] = 0x57; /* Res=5, Filt 1+2+3 */
            sid->regs[0x18] = vol | SID_FILT_LP;
            break;

        case PRESET_ARP:
            sid_set_voice_freq_hz(sid, 0, 261.63);
            sid_set_voice_freq_hz(sid, 1, 329.63);
            sid_set_voice_freq_hz(sid, 2, 392.00);
            sid->regs[0x03] = 0x04;
            sid->regs[0x04] = SID_CTRL_PULSE;
            sid->regs[0x05] = 0x04;
            sid->regs[0x06] = 0xA4;
            sid->regs[0x0B] = SID_CTRL_SAW;
            sid->regs[0x0C] = 0x04;
            sid->regs[0x0D] = 0xA4;
            sid->regs[0x11] = 0x06;
            sid->regs[0x12] = SID_CTRL_PULSE;
            sid->regs[0x13] = 0x04;
            sid->regs[0x14] = 0xA4;
            break;

        case PRESET_LASER:
            /* Ring-modulated + synced triangle/saw */
            sid_set_voice_freq_hz(sid, 0, 660.0);
            sid_set_voice_freq_hz(sid, 2, 185.0);
            sid->regs[0x04] = SID_CTRL_TRI | SID_CTRL_RING | SID_CTRL_SYNC;
            sid->regs[0x05] = 0x06;
            sid->regs[0x06] = 0x45;
            sid->regs[0x12] = SID_CTRL_SAW;
            sid->regs[0x13] = 0x06;
            sid->regs[0x14] = 0x65;
            sid->regs[0x16] = 0x90;
            sid->regs[0x17] = 0xA1;
            sid->regs[0x18] = vol | SID_FILT_BP;
            break;

        case PRESET_NOISE_DRUM:
            sid_set_voice_freq_hz(sid, 0, 800.0);
            sid->regs[0x04] = SID_CTRL_NOISE;
            sid->regs[0x05] = 0x04; /* Snappy decay */
            sid->regs[0x06] = 0x03; /* Zero sustain */
            sid->regs[0x16] = 0x80;
            sid->regs[0x17] = 0x61;
            sid->regs[0x18] = vol | SID_FILT_HP | SID_FILT_BP;
            break;

        default:
            break;
    }

    /* Reset gate tracking to match cleared gate bits */
    for (int v = 0; v < 3; v++) {
        sid->voices[v].prev_gate = 0;
        sid->voices[v].env_state = ENV_RELEASE;
    }
}

/* Built-in 16-step C64-style demo tune */
static const double demo_bass_hz[16] = {
    110.00, 110.00, 220.00, 110.00,
    130.81, 130.81, 261.63, 130.81,
    146.83, 146.83, 293.66, 146.83,
    164.81, 146.83, 130.81, 110.00
};

static const double demo_lead_hz[16] = {
    440.00, 0.0,    523.25, 659.25,
    523.25, 0.0,    659.25, 783.99,
    587.33, 659.25, 783.99, 880.00,
    783.99, 659.25, 587.33, 523.25
};

void sid_demo_start(SidChip *sid) {
    sid->demo_playing = true;
    sid->demo_timer = 0.0;
    sid->demo_step = 0;

    /* Configure 3 voices for demo */
    sid->regs[0x1D] = 0x20; /* V1 (Lead) Left */
    sid->regs[0x1E] = 0x80; /* V2 (Bass) Center */
    sid->regs[0x1F] = 0xE0; /* V3 (Perc/Arp) Right */

    /* V1: Pulse Lead */
    sid->regs[0x02] = 0x00;
    sid->regs[0x03] = 0x04;
    sid->regs[0x05] = 0x05;
    sid->regs[0x06] = 0x84;

    /* V2: Saw Bass */
    sid->regs[0x0C] = 0x04;
    sid->regs[0x0D] = 0x63;

    /* V3: Noise Hi-Hat / Snare */
    sid_set_voice_freq_hz(sid, 2, 1800.0);
    sid->regs[0x13] = 0x03;
    sid->regs[0x14] = 0x02;

    /* Filter V2 (bass) + V1 */
    sid->regs[0x15] = 0x00;
    sid->regs[0x16] = 0x58;
    sid->regs[0x17] = 0x62; /* Res=6, Filt V2 */
    sid->regs[0x18] = (sid->regs[0x18] & 0x0F) | SID_FILT_LP;
    if ((sid->regs[0x18] & 0x0F) == 0) sid->regs[0x18] |= 0x0F;
}

void sid_demo_stop(SidChip *sid) {
    sid->demo_playing = false;
    sid_poke(sid, 0x04, sid->regs[0x04] & ~SID_CTRL_GATE);
    sid_poke(sid, 0x0B, sid->regs[0x0B] & ~SID_CTRL_GATE);
    sid_poke(sid, 0x12, sid->regs[0x12] & ~SID_CTRL_GATE);
}

static void demo_tick(SidChip *sid, double dt) {
    if (!sid->demo_playing) return;
    const double step_dur = 0.145; /* ~103 BPM 16th notes */

    if (sid->demo_timer <= 0.0) {
        int s = sid->demo_step % 16;

        /* Voice 2: Bass */
        sid_set_voice_freq_hz(sid, 1, demo_bass_hz[s]);
        sid_poke(sid, 0x0B, SID_CTRL_SAW | SID_CTRL_GATE);

        /* Voice 1: Lead */
        if (demo_lead_hz[s] > 0.0) {
            sid_set_voice_freq_hz(sid, 0, demo_lead_hz[s]);
            sid_poke(sid, 0x04, SID_CTRL_PULSE | SID_CTRL_GATE);
        } else {
            sid_poke(sid, 0x04, SID_CTRL_PULSE);
        }

        /* Voice 3: Snare on 4/12, Hi-hat on odd steps */
        if (s == 4 || s == 12) {
            sid_set_voice_freq_hz(sid, 2, 950.0);
            sid->regs[0x13] = 0x04;
            sid_poke(sid, 0x12, SID_CTRL_NOISE | SID_CTRL_GATE);
        } else if (s % 2 == 1) {
            sid_set_voice_freq_hz(sid, 2, 3200.0);
            sid->regs[0x13] = 0x01;
            sid_poke(sid, 0x12, SID_CTRL_NOISE | SID_CTRL_GATE);
        } else {
            sid_poke(sid, 0x12, SID_CTRL_NOISE);
        }

        /* Subtle filter sweep */
        uint8_t sweep = (uint8_t)(0x40 + (int)(28.0 * sin(sid->demo_step * 0.25)));
        sid->regs[0x16] = sweep;

        sid->demo_step++;
        sid->demo_timer += step_dur;
    }

    sid->demo_timer -= dt;
    /* Release gates halfway through step for staccato punch */
    if (sid->demo_timer < step_dur * 0.35) {
        sid_poke(sid, 0x0B, SID_CTRL_SAW);
        sid_poke(sid, 0x12, SID_CTRL_NOISE);
    }
}

static float step_envelope(SidVoiceState *vs, uint8_t ad, uint8_t sr, float dt) {
    int a_idx = (ad >> 4) & 0x0F;
    int d_idx = ad & 0x0F;
    float s_lvl = (float)((sr >> 4) & 0x0F) / 15.0f;
    int r_idx = sr & 0x0F;

    switch (vs->env_state) {
        case ENV_ATTACK: {
            float rate = dt / attack_times[a_idx];
            vs->env_level += rate;
            if (vs->env_level >= 1.0f) {
                vs->env_level = 1.0f;
                vs->env_state = ENV_DECAY;
            }
            break;
        }
        case ENV_DECAY: {
            float tau = decay_release_times[d_idx] * 0.35f;
            float coeff = expf(-dt / tau);
            vs->env_level = s_lvl + (vs->env_level - s_lvl) * coeff;
            if (fabsf(vs->env_level - s_lvl) < 0.001f) {
                vs->env_level = s_lvl;
                vs->env_state = ENV_SUSTAIN;
            }
            break;
        }
        case ENV_SUSTAIN:
            vs->env_level = s_lvl;
            break;
        case ENV_RELEASE: {
            float tau = decay_release_times[r_idx] * 0.35f;
            float coeff = expf(-dt / tau);
            vs->env_level *= coeff;
            if (vs->env_level < 0.0005f) vs->env_level = 0.0f;
            break;
        }
    }
    return vs->env_level;
}

void sid_render_stereo(SidChip *sid, float *out_lr, int num_frames) {
    float dt = 1.0f / (float)sid->sample_rate;
    double clk_per_sample = SID_CLOCK_PAL / sid->sample_rate;

    /* Filter parameters */
    uint16_t fc_raw = ((uint16_t)sid->regs[0x16] << 3) | (sid->regs[0x15] & 0x07);
    /* Map 11-bit cutoff (0..2047) to ~30 Hz .. 12000 Hz */
    float fc_hz = 30.0f + ((float)fc_raw / 2047.0f) * 11970.0f;
    /* Oversample SVF 2x so f stays well below Nyquist */
    float f = 2.0f * sinf((float)M_PI * fc_hz / ((float)sid->sample_rate * 2.0f));
    if (f > 0.85f) f = 0.85f;
    float res_nibble = (float)((sid->regs[0x17] >> 4) & 0x0F);
    float q = 1.0f - (res_nibble / 15.0f) * 0.88f; /* Damping: lower = more resonance */
    if (q < 0.10f) q = 0.10f;

    uint8_t filt_route = sid->regs[0x17] & 0x07;
    uint8_t mode_vol = sid->regs[0x18];
    float master_vol = (float)(mode_vol & 0x0F) / 15.0f;
    bool stereo_on = sid_is_stereo(sid);

    for (int i = 0; i < num_frames; i++) {
        demo_tick(sid, (double)dt);

        float v_out[3] = {0.0f, 0.0f, 0.0f};
        uint8_t msb_now[3];

        /* 1. Advance phases and compute MSB for sync/ring */
        for (int v = 0; v < 3; v++) {
            int b = v * 7;
            uint16_t freq = (uint16_t)sid->regs[b + 0] | ((uint16_t)sid->regs[b + 1] << 8);
            uint8_t ctrl = sid->regs[b + 4];
            SidVoiceState *vs = &sid->voices[v];

            if (!(ctrl & SID_CTRL_TEST)) {
                uint32_t old_phase = vs->phase;
                uint32_t inc = (uint32_t)((double)freq * clk_per_sample);
                vs->phase = (vs->phase + inc) & 0xFFFFFF;

                /* Clock 23-bit LFSR when bit 19 rises */
                if (!(old_phase & 0x080000) && (vs->phase & 0x080000)) {
                    uint32_t r = vs->lfsr;
                    uint32_t bit = ((r >> 22) ^ (r >> 17)) & 1;
                    vs->lfsr = ((r << 1) | bit) & 0x7FFFFF;
                    if (vs->lfsr == 0) sid->voices[v].lfsr = 0x7FFFF8;
                }
            }
            msb_now[v] = (vs->phase >> 23) & 1;
        }

        /* 2. Apply Hard Sync (voice v synced to modulator mod_v) */
        for (int v = 0; v < 3; v++) {
            int mod_v = (v + 2) % 3; /* 0<-2, 1<-0, 2<-1 */
            uint8_t ctrl = sid->regs[v * 7 + 4];
            if ((ctrl & SID_CTRL_SYNC) && sid->voices[mod_v].prev_msb && !msb_now[mod_v]) {
                sid->voices[v].phase = 0;
                msb_now[v] = 0;
            }
        }
        for (int v = 0; v < 3; v++) {
            sid->voices[v].prev_msb = msb_now[v];
        }

        /* 3. Generate waveforms + ADSR */
        for (int v = 0; v < 3; v++) {
            int b = v * 7;
            int mod_v = (v + 2) % 3;
            uint8_t ctrl = sid->regs[b + 4];
            uint16_t pw = (uint16_t)sid->regs[b + 2] | ((uint16_t)(sid->regs[b + 3] & 0x0F) << 8);
            SidVoiceState *vs = &sid->voices[v];

            uint32_t p12 = (vs->phase >> 12) & 0xFFF; /* 0..4095 */
            uint8_t wave_bits = ctrl & 0xF0;

            float env = step_envelope(vs, sid->regs[b + 5], sid->regs[b + 6], dt);

            if (wave_bits == 0) {
                vs->last_out = 0.0f;
                v_out[v] = 0.0f;
                continue;
            }

            /* Compute each enabled waveform in [0.0 .. 1.0] so combined waves AND cleanly */
            float acc = 1.0f;
            if (wave_bits & SID_CTRL_TRI) {
                uint32_t tp = vs->phase;
                uint8_t msb = (tp >> 23) & 1;
                if (ctrl & SID_CTRL_RING) {
                    msb ^= msb_now[mod_v];
                }
                uint32_t tri_val = msb ? (~tp & 0x7FFFFF) : (tp & 0x7FFFFF);
                acc *= (float)tri_val / (float)0x7FFFFF;
            }
            if (wave_bits & SID_CTRL_SAW) {
                acc *= (float)p12 / 4095.0f;
            }
            if (wave_bits & SID_CTRL_PULSE) {
                acc *= (p12 >= pw) ? 1.0f : 0.0f;
            }
            if (wave_bits & SID_CTRL_NOISE) {
                /* Extract 8 bits from LFSR */
                uint32_t r = vs->lfsr;
                uint32_t n = ((r & 0x400000) >> 15) | ((r & 0x100000) >> 14) |
                             ((r & 0x010000) >> 11) | ((r & 0x002000) >> 9)  |
                             ((r & 0x000800) >> 8)  | ((r & 0x000080) >> 5)  |
                             ((r & 0x000010) >> 3)  | ((r & 0x000004) >> 2);
                acc *= (float)n / 255.0f;
            }

            float bipolar = (acc * 2.0f - 1.0f) * env;
            vs->last_out = bipolar;
            v_out[v] = bipolar;
        }

        /* 4. Route voices to Filtered / Direct buses with Stereo Panning */
        float filt_in_l = 0.0f, filt_in_r = 0.0f;
        float dir_l = 0.0f, dir_r = 0.0f;

        for (int v = 0; v < 3; v++) {
            if (sid->voice_muted[v]) continue;

            /* 3-OFF mutes voice 3 from direct output unless routed through filter */
            if (v == 2 && (mode_vol & SID_FILT_3OFF) && !(filt_route & (1 << v))) {
                continue;
            }

            float gl, gr;
            if (stereo_on) {
                float pan = (float)sid->regs[0x1D + v] / 255.0f; /* 0=L, 1=R */
                /* Equal-power-ish pan law */
                gl = cosf(pan * (float)(M_PI * 0.5));
                gr = sinf(pan * (float)(M_PI * 0.5));
            } else {
                gl = 0.7071f;
                gr = 0.7071f;
            }

            float s = v_out[v] * 0.33f;
            if (filt_route & (1 << v)) {
                filt_in_l += s * gl;
                filt_in_r += s * gr;
            } else {
                dir_l += s * gl;
                dir_r += s * gr;
            }
        }

        /* 5. 2x Oversampled State-Variable Filter (L & R) */
        float filt_out_l = 0.0f, filt_out_r = 0.0f;
        if (mode_vol & (SID_FILT_LP | SID_FILT_BP | SID_FILT_HP)) {
            for (int os = 0; os < 2; os++) {
                float hp_l = filt_in_l - sid->filt_lp_l - q * sid->filt_bp_l;
                sid->filt_bp_l += f * hp_l;
                sid->filt_lp_l += f * sid->filt_bp_l;

                float hp_r = filt_in_r - sid->filt_lp_r - q * sid->filt_bp_r;
                sid->filt_bp_r += f * hp_r;
                sid->filt_lp_r += f * sid->filt_bp_r;

                if (os == 1) {
                    if (mode_vol & SID_FILT_LP) { filt_out_l += sid->filt_lp_l; filt_out_r += sid->filt_lp_r; }
                    if (mode_vol & SID_FILT_BP) { filt_out_l += sid->filt_bp_l; filt_out_r += sid->filt_bp_r; }
                    if (mode_vol & SID_FILT_HP) { filt_out_l += hp_l;           filt_out_r += hp_r; }
                }
            }
        } else {
            filt_out_l = filt_in_l;
            filt_out_r = filt_in_r;
        }

        float l = (dir_l + filt_out_l) * master_vol;
        float r = (dir_r + filt_out_r) * master_vol;

        /* Soft clip */
        if (l > 1.0f) l = 1.0f; else if (l < -1.0f) l = -1.0f;
        if (r > 1.0f) r = 1.0f; else if (r < -1.0f) r = -1.0f;

        if (!stereo_on) {
            float m = 0.5f * (l + r);
            l = m;
            r = m;
        }

        out_lr[i * 2 + 0] = l;
        out_lr[i * 2 + 1] = r;

        /* Record to oscilloscope ring buffer */
        for (int v = 0; v < 3; v++) {
            sid->scope_v[v][sid->scope_pos] = v_out[v];
        }
        sid->scope_l[sid->scope_pos] = l;
        sid->scope_r[sid->scope_pos] = r;
        sid->scope_pos = (sid->scope_pos + 1) % SID_SCOPE_LEN;
    }
}

double sid_note_to_hz(const char *note_str) {
    if (!note_str || !note_str[0]) return 0.0;
    char c = (char)toupper((unsigned char)note_str[0]);
    int semi;
    switch (c) {
        case 'C': semi = 0; break;
        case 'D': semi = 2; break;
        case 'E': semi = 4; break;
        case 'F': semi = 5; break;
        case 'G': semi = 7; break;
        case 'A': semi = 9; break;
        case 'B': semi = 11; break;
        default: return 0.0;
    }
    int pos = 1;
    if (note_str[pos] == '#' || note_str[pos] == '+') {
        semi++;
        pos++;
    } else if (note_str[pos] == 'b' || note_str[pos] == 'B' || note_str[pos] == '-') {
        semi--;
        pos++;
    }
    if (!isdigit((unsigned char)note_str[pos])) return 0.0;
    int octave = note_str[pos] - '0';
    int midi = (octave + 1) * 12 + semi;
    return 440.0 * pow(2.0, (midi - 69) / 12.0);
}

const char *sid_hz_to_note_name(double hz, char *buf, int buf_len) {
    static const char *names[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    if (hz < 15.0) {
        snprintf(buf, buf_len, "---");
        return buf;
    }
    double midi_f = 69.0 + 12.0 * log2(hz / 440.0);
    int midi = (int)(midi_f + (midi_f >= 0 ? 0.5 : -0.5));
    if (midi < 0 || midi > 127) {
        snprintf(buf, buf_len, "---");
        return buf;
    }
    int note = midi % 12;
    int oct = (midi / 12) - 1;
    snprintf(buf, buf_len, "%s%d", names[note], oct);
    return buf;
}
