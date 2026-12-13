#include "rack.h"
#include <string.h>
#include <math.h>

static void init_slot(ChipSlot *slot, ChipType type, ChipRoute route, double sr) {
    slot->type = type;
    slot->route = route;
    if (type == CHIP_SID) {
        sid_init(&slot->sid, sr);
    } else {
        ym_init(&slot->ym, (type == CHIP_YM2608) ? YM_TYPE_2608 : YM_TYPE_2612, sr);
    }
}

void rack_init(SoundRack *rack, double sample_rate) {
    memset(rack, 0, sizeof(*rack));
    rack->sample_rate = sample_rate > 0.0 ? sample_rate : 44100.0;
    rack->master_vol = 15;
    rack->stereo = true;
    rack_set_single(rack, CHIP_SID, CH_ROUTE_MONO);
}

void rack_reset(SoundRack *rack) {
    for (int i = 0; i < rack->num_chips; i++) {
        if (rack->chips[i].type == CHIP_SID) sid_reset(&rack->chips[i].sid);
        else ym_reset(&rack->chips[i].ym);
    }
    memset(rack->scope_l, 0, sizeof(rack->scope_l));
    memset(rack->scope_r, 0, sizeof(rack->scope_r));
    rack->scope_pos = 0;
}

void rack_set_single(SoundRack *rack, ChipType type, ChipRoute route) {
    rack->num_chips = 1;
    init_slot(&rack->chips[0], type, route, rack->sample_rate);
    rack_set_vol(rack, rack->master_vol);
    rack_set_stereo(rack, rack->stereo);
}

void rack_set_multi(SoundRack *rack, int count, ChipType type) {
    if (count < 1) count = 1;
    if (count > RACK_MAX_CHIPS) count = RACK_MAX_CHIPS;
    rack->num_chips = count;
    for (int i = 0; i < count; i++) {
        ChipRoute r = CH_ROUTE_MONO;
        if (count >= 2) {
            r = (i % 2 == 0) ? CH_ROUTE_LEFT : CH_ROUTE_RIGHT;
        }
        init_slot(&rack->chips[i], type, r, rack->sample_rate);
    }
    rack_set_vol(rack, rack->master_vol);
    rack_set_stereo(rack, rack->stereo);
}

void rack_set_slot(SoundRack *rack, int idx, ChipType type, ChipRoute route) {
    if (idx < 0 || idx >= RACK_MAX_CHIPS) return;
    if (idx >= rack->num_chips) {
        for (int i = rack->num_chips; i <= idx; i++) {
            init_slot(&rack->chips[i], type, route, rack->sample_rate);
        }
        rack->num_chips = idx + 1;
    } else {
        init_slot(&rack->chips[idx], type, route, rack->sample_rate);
    }
    rack_set_vol(rack, rack->master_vol);
    rack_set_stereo(rack, rack->stereo);
}

const char *chip_type_name(ChipType t) {
    switch (t) {
        case CHIP_SID:    return "SID";
        case CHIP_YM2612: return "YM2612";
        case CHIP_YM2608: return "YM2608";
        default:          return "UNKNOWN";
    }
}

const char *chip_route_name(ChipRoute r) {
    switch (r) {
        case CH_ROUTE_MONO:  return "MONO";
        case CH_ROUTE_LEFT:  return "LEFT";
        case CH_ROUTE_RIGHT: return "RIGHT";
        default:             return "MONO";
    }
}

static int slot_voices(const ChipSlot *s) {
    if (s->type == CHIP_SID) return 3;
    return ym_voice_count(&s->ym);
}

int rack_total_voices(const SoundRack *rack) {
    int total = 0;
    for (int i = 0; i < rack->num_chips; i++) {
        total += slot_voices(&rack->chips[i]);
    }
    return total;
}

bool rack_map_voice(const SoundRack *rack, int global_v, int *out_chip, int *out_local_v) {
    if (global_v < 0) return false;
    int off = 0;
    for (int i = 0; i < rack->num_chips; i++) {
        int nv = slot_voices(&rack->chips[i]);
        if (global_v < off + nv) {
            if (out_chip) *out_chip = i;
            if (out_local_v) *out_local_v = global_v - off;
            return true;
        }
        off += nv;
    }
    return false;
}

void rack_set_vol(SoundRack *rack, uint8_t vol) {
    rack->master_vol = vol & 0x0F;
    for (int i = 0; i < rack->num_chips; i++) {
        if (rack->chips[i].type == CHIP_SID) {
            uint8_t r = (rack->chips[i].sid.regs[0x18] & 0xF0) | rack->master_vol;
            sid_poke(&rack->chips[i].sid, 0x18, r);
        } else {
            rack->chips[i].ym.master_vol = rack->master_vol;
        }
    }
}

void rack_set_stereo(SoundRack *rack, bool enabled) {
    rack->stereo = enabled;
    for (int i = 0; i < rack->num_chips; i++) {
        if (rack->chips[i].type == CHIP_SID) {
            sid_set_stereo(&rack->chips[i].sid, enabled);
        } else {
            rack->chips[i].ym.stereo = enabled;
        }
    }
}

void rack_set_voice_freq_hz(SoundRack *rack, int global_v, double hz) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return;
    if (rack->chips[c].type == CHIP_SID) {
        sid_set_voice_freq_hz(&rack->chips[c].sid, lv, hz);
    } else {
        ym_set_voice_freq_hz(&rack->chips[c].ym, lv, hz);
    }
}

double rack_get_voice_freq_hz(const SoundRack *rack, int global_v) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return 0.0;
    if (rack->chips[c].type == CHIP_SID) {
        return sid_get_voice_freq_hz(&rack->chips[c].sid, lv);
    }
    return ym_get_voice_freq_hz(&rack->chips[c].ym, lv);
}

void rack_set_voice_gate(SoundRack *rack, int global_v, bool on) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return;
    if (rack->chips[c].type == CHIP_SID) {
        uint16_t addr = (uint16_t)(lv * 7 + 4);
        uint8_t ctrl = rack->chips[c].sid.regs[addr];
        if (on) {
            if ((ctrl & 0xF0) == 0) ctrl |= SID_CTRL_PULSE;
            sid_poke(&rack->chips[c].sid, addr, ctrl | SID_CTRL_GATE);
        } else {
            sid_poke(&rack->chips[c].sid, addr, ctrl & ~SID_CTRL_GATE);
        }
    } else {
        ym_set_voice_gate(&rack->chips[c].ym, lv, on);
    }
}

bool rack_get_voice_gate(const SoundRack *rack, int global_v) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return false;
    if (rack->chips[c].type == CHIP_SID) {
        return (rack->chips[c].sid.regs[lv * 7 + 4] & SID_CTRL_GATE) != 0;
    }
    return ym_get_voice_gate(&rack->chips[c].ym, lv);
}

void rack_set_voice_wave(SoundRack *rack, int global_v, uint8_t sid_wave_bits) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return;
    if (rack->chips[c].type == CHIP_SID) {
        uint16_t addr = (uint16_t)(lv * 7 + 4);
        sid_poke(&rack->chips[c].sid, addr, (rack->chips[c].sid.regs[addr] & 0x0F) | (sid_wave_bits & 0xF0));
    } else {
        ym_set_voice_wave(&rack->chips[c].ym, lv, sid_wave_bits);
    }
}

void rack_set_voice_adsr(SoundRack *rack, int global_v, uint8_t a, uint8_t d, uint8_t s, uint8_t r) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return;
    if (rack->chips[c].type == CHIP_SID) {
        sid_poke(&rack->chips[c].sid, (uint16_t)(lv * 7 + 5), (uint8_t)(((a & 0xF) << 4) | (d & 0xF)));
        sid_poke(&rack->chips[c].sid, (uint16_t)(lv * 7 + 6), (uint8_t)(((s & 0xF) << 4) | (r & 0xF)));
    } else {
        ym_set_voice_adsr(&rack->chips[c].ym, lv, a, d, s, r);
    }
}

void rack_set_voice_pan(SoundRack *rack, int global_v, uint8_t pan) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return;
    if (rack->chips[c].type == CHIP_SID) {
        sid_set_pan(&rack->chips[c].sid, lv, pan);
    } else {
        ym_set_voice_pan(&rack->chips[c].ym, lv, pan);
    }
}

void rack_set_voice_muted(SoundRack *rack, int global_v, bool muted) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return;
    if (rack->chips[c].type == CHIP_SID) {
        if (lv >= 0 && lv < 3) rack->chips[c].sid.voice_muted[lv] = muted;
    } else {
        if (lv >= 0 && lv < 9) rack->chips[c].ym.voice_muted[lv] = muted;
    }
}

bool rack_is_voice_muted(const SoundRack *rack, int global_v) {
    int c, lv;
    if (!rack_map_voice(rack, global_v, &c, &lv)) return false;
    if (rack->chips[c].type == CHIP_SID) {
        return (lv >= 0 && lv < 3) ? rack->chips[c].sid.voice_muted[lv] : false;
    }
    return (lv >= 0 && lv < 9) ? rack->chips[c].ym.voice_muted[lv] : false;
}

void rack_silence_all(SoundRack *rack) {
    for (int c = 0; c < rack->num_chips; c++) {
        if (rack->chips[c].type == CHIP_SID) {
            SidChip *sid = &rack->chips[c].sid;
            for (int v = 0; v < 3; v++) {
                uint16_t addr = (uint16_t)(v * 7 + 4);
                sid_poke(sid, addr, sid->regs[addr] & ~SID_CTRL_GATE);
                sid->voices[v].env_level = 0.0f;
                sid->voices[v].env_state = ENV_RELEASE;
                sid->voices[v].last_out = 0.0f;
            }
            sid->filt_lp_l = sid->filt_bp_l = 0.0f;
            sid->filt_lp_r = sid->filt_bp_r = 0.0f;
        } else {
            YmChip *ym = &rack->chips[c].ym;
            for (int ch = 0; ch < 6; ch++) {
                ym->fm[ch].key_on = false;
                ym->fm[ch].fb_prev[0] = ym->fm[ch].fb_prev[1] = 0.0f;
                for (int op = 0; op < 4; op++) {
                    ym->fm[ch].ops[op].env_level = 0.0f;
                    ym->fm[ch].ops[op].env_state = 3;
                    ym->fm[ch].ops[op].last_out = 0.0f;
                }
            }
            for (int s = 0; s < 3; s++) {
                ym->ssg[s].gate = false;
                ym->ssg[s].env_level = 0.0f;
                ym->ssg[s].env_state = 3;
            }
        }
    }
}

void rack_trigger_metronome(SoundRack *rack, bool accent) {
    rack->metro_freq = accent ? 1320.0 : 880.0;
    rack->metro_phase = 0.0;
    rack->metro_env = accent ? 0.35f : 0.24f;
}

void rack_render_stereo(SoundRack *rack, float *out_lr, int num_frames) {
    float tmp[2048];
    int chunk = num_frames;
    if (chunk > 1024) chunk = 1024;

    for (int i = 0; i < num_frames * 2; i++) out_lr[i] = 0.0f;

    float scale = (rack->num_chips > 1) ? (1.0f / sqrtf((float)rack->num_chips)) : 1.0f;

    for (int c = 0; c < rack->num_chips; c++) {
        ChipSlot *slot = &rack->chips[c];
        int done = 0;
        while (done < num_frames) {
            int n = num_frames - done;
            if (n > chunk) n = chunk;

            if (slot->type == CHIP_SID) {
                sid_render_stereo(&slot->sid, tmp, n);
            } else {
                ym_render_stereo(&slot->ym, tmp, n);
            }

            for (int i = 0; i < n; i++) {
                float sl = tmp[i * 2 + 0] * scale;
                float sr = tmp[i * 2 + 1] * scale;
                float mono = 0.5f * (sl + sr);
                if (!rack->stereo) {
                    out_lr[(done + i) * 2 + 0] += mono;
                    out_lr[(done + i) * 2 + 1] += mono;
                } else if (slot->route == CH_ROUTE_LEFT) {
                    out_lr[(done + i) * 2 + 0] += mono * 1.15f;
                } else if (slot->route == CH_ROUTE_RIGHT) {
                    out_lr[(done + i) * 2 + 1] += mono * 1.15f;
                } else {
                    out_lr[(done + i) * 2 + 0] += sl;
                    out_lr[(done + i) * 2 + 1] += sr;
                }
            }
            done += n;
        }
    }

    double sr = rack->sample_rate > 0.0 ? rack->sample_rate : 44100.0;
    double metro_decay = exp(-1.0 / (0.014 * sr));
    for (int i = 0; i < num_frames; i++) {
        float mclick = 0.0f;
        if (rack->metro_env > 0.0005f) {
            mclick = sinf((float)(6.28318530717958647692 * rack->metro_phase)) * rack->metro_env;
            rack->metro_phase += rack->metro_freq / sr;
            if (rack->metro_phase >= 1.0) rack->metro_phase -= 1.0;
            rack->metro_env *= (float)metro_decay;
        }
        float l = out_lr[i * 2 + 0] + mclick;
        float r = out_lr[i * 2 + 1] + mclick;
        if (l > 1.0f) l = 1.0f; else if (l < -1.0f) l = -1.0f;
        if (r > 1.0f) r = 1.0f; else if (r < -1.0f) r = -1.0f;
        out_lr[i * 2 + 0] = l;
        out_lr[i * 2 + 1] = r;

        rack->scope_l[rack->scope_pos] = l;
        rack->scope_r[rack->scope_pos] = r;
        rack->scope_pos = (rack->scope_pos + 1) % RACK_SCOPE_LEN;
    }
}
