#include "instrument.h"
#include <math.h>
#include <stdio.h>
#include <string.h>

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

static const uint16_t SID_ATK_MS[16] = {
    2, 8, 16, 24, 38, 56, 68, 80, 100, 250, 500, 800, 1000, 3000, 5000, 8000
};
static const uint16_t SID_DEC_MS[16] = {
    6, 24, 48, 72, 114, 168, 204, 240, 300, 750, 1500, 2400, 3000, 9000, 15000, 24000
};

void instr_unit_init_subtractive(InstrumentUnit *u) {
    memset(u, 0, sizeof(*u));
    u->enabled       = true;
    u->kind          = INSTR_UNIT_SUBTRACTIVE;
    u->delay_ms      = 0;
    u->pan           = 128;
    u->detune_cents  = 0;
    u->wave          = SID_CTRL_SAW;
    u->pw            = 2048;
    u->attack        = 1;
    u->decay         = 6;
    u->sustain       = 10;
    u->release       = 6;
    u->filter_on     = true;
    u->filter_mode   = SID_FILT_LP;
    u->filter_cutoff = 1100;
    u->filter_res    = 4;
    u->lfo_target    = INSTR_LFO_OFF;
    u->lfo_rate_hz   = 5.0f;
    u->lfo_depth     = 18;
    u->algo          = 4;
    u->fb            = 2;
    u->ops[0] = (InstrFmOp){1, 24, 31, 14, 4, 7, 2};
    u->ops[1] = (InstrFmOp){1, 0,  31, 10, 3, 6, 4};
    u->ops[2] = (InstrFmOp){2, 30, 31, 16, 5, 7, 1};
    u->ops[3] = (InstrFmOp){1, 8,  31, 11, 3, 6, 3};
}

void instr_unit_init_fm(InstrumentUnit *u) {
    instr_unit_init_subtractive(u);
    u->kind = INSTR_UNIT_FM;
    u->algo = 4;
    u->fb   = 2;
    u->ops[0] = (InstrFmOp){2, 26, 31, 14, 4, 7, 2};
    u->ops[1] = (InstrFmOp){1, 0,  31, 9,  4, 6, 4};
    u->ops[2] = (InstrFmOp){1, 34, 31, 16, 5, 7, 1};
    u->ops[3] = (InstrFmOp){1, 6,  31, 10, 4, 6, 3};
}

bool instr_fm_op_is_carrier(uint8_t algo, int op_idx) {
    if (op_idx < 0 || op_idx > 3) return false;
    switch (algo & 7) {
        case 0: case 1: case 2: case 3: return op_idx == 3;
        case 4: return op_idx == 1 || op_idx == 3;
        case 5: case 6: return op_idx == 1 || op_idx == 2 || op_idx == 3;
        case 7: return true;
        default: return op_idx == 3;
    }
}

void instr_bank_init(InstrumentBank *bank) {
    memset(bank, 0, sizeof(*bank));

    /* 1. twin_violins (2 staggered subtractive units from RSLAB_SCRIPT.md) */
    {
        InstrumentDef *d = &bank->items[bank->count++];
        snprintf(d->id, sizeof(d->id), "twin_violins");
        d->unit_count = 2;

        instr_unit_init_subtractive(&d->units[0]);
        d->units[0].delay_ms      = 0;
        d->units[0].pan           = 64;
        d->units[0].detune_cents  = -6;
        d->units[0].wave          = SID_CTRL_SAW;
        d->units[0].attack        = 4;  /* ~38ms */
        d->units[0].decay         = 6;  /* ~204ms */
        d->units[0].sustain       = 12; /* 80% */
        d->units[0].release       = 7;  /* ~240ms */
        d->units[0].filter_on     = true;
        d->units[0].filter_mode   = SID_FILT_LP;
        d->units[0].filter_cutoff = 1100;
        d->units[0].filter_res    = 4;
        d->units[0].lfo_target    = INSTR_LFO_FREQ;
        d->units[0].lfo_rate_hz   = 5.2f;
        d->units[0].lfo_depth     = 18;

        instr_unit_init_subtractive(&d->units[1]);
        d->units[1].delay_ms      = 18;
        d->units[1].pan           = 192;
        d->units[1].detune_cents  = 6;
        d->units[1].wave          = SID_CTRL_PULSE;
        d->units[1].pw            = 1720; /* ~42% */
        d->units[1].attack        = 5;    /* ~56ms */
        d->units[1].decay         = 7;    /* ~240ms */
        d->units[1].sustain       = 11;   /* ~73% */
        d->units[1].release       = 8;    /* ~300ms */
        d->units[1].filter_on     = true;
        d->units[1].filter_mode   = SID_FILT_LP;
        d->units[1].filter_cutoff = 950;
        d->units[1].filter_res    = 3;
        d->units[1].lfo_target    = INSTR_LFO_FREQ;
        d->units[1].lfo_rate_hz   = 5.8f;
        d->units[1].lfo_depth     = 22;
    }

    /* 2. hybrid_bell_pad (Unit 1: FM handbell + Unit 2: Delayed Subtractive PWM pad) */
    {
        InstrumentDef *d = &bank->items[bank->count++];
        snprintf(d->id, sizeof(d->id), "hybrid_bell_pad");
        d->unit_count = 2;

        instr_unit_init_fm(&d->units[0]);
        d->units[0].delay_ms = 0;
        d->units[0].pan      = 128;
        d->units[0].algo     = 4;
        d->units[0].fb       = 0;
        d->units[0].ops[0]   = (InstrFmOp){3, 24, 31, 19, 15, 7, 0};
        d->units[0].ops[1]   = (InstrFmOp){1, 0,  31, 9,  15, 5, 4};
        d->units[0].ops[2]   = (InstrFmOp){7, 32, 31, 17, 15, 7, 0};
        d->units[0].ops[3]   = (InstrFmOp){2, 14, 31, 11, 15, 6, 3};

        instr_unit_init_subtractive(&d->units[1]);
        d->units[1].delay_ms      = 24;
        d->units[1].pan           = 128;
        d->units[1].wave          = SID_CTRL_PULSE;
        d->units[1].pw            = 2048;
        d->units[1].attack        = 7;  /* 80ms */
        d->units[1].decay         = 7;  /* 240ms */
        d->units[1].sustain       = 10; /* 67% */
        d->units[1].release       = 8;  /* 300ms */
        d->units[1].filter_on     = false;
        d->units[1].lfo_target    = INSTR_LFO_PW;
        d->units[1].lfo_rate_hz   = 1.5f;
        d->units[1].lfo_depth     = 400;
    }

    /* 3. warm_epiano */
    {
        InstrumentDef *d = &bank->items[bank->count++];
        snprintf(d->id, sizeof(d->id), "warm_epiano");
        d->unit_count = 1;
        instr_unit_init_fm(&d->units[0]);
        d->units[0].algo = 4;
        d->units[0].fb   = 2;
        d->units[0].ops[0] = (InstrFmOp){2, 28, 31, 14, 4, 7, 2};
        d->units[0].ops[1] = (InstrFmOp){1, 0,  31, 8,  4, 6, 4};
        d->units[0].ops[2] = (InstrFmOp){7, 42, 31, 18, 6, 8, 1};
        d->units[0].ops[3] = (InstrFmOp){1, 8,  31, 10, 4, 6, 3};
    }

    /* 4. handbell */
    {
        InstrumentDef *d = &bank->items[bank->count++];
        snprintf(d->id, sizeof(d->id), "handbell");
        d->unit_count = 1;
        instr_unit_init_fm(&d->units[0]);
        d->units[0].algo = 4;
        d->units[0].fb   = 0;
        d->units[0].ops[0] = (InstrFmOp){3, 24, 31, 19, 15, 7, 0};
        d->units[0].ops[1] = (InstrFmOp){1, 0,  31, 9,  15, 5, 4};
        d->units[0].ops[2] = (InstrFmOp){7, 32, 31, 17, 15, 7, 0};
        d->units[0].ops[3] = (InstrFmOp){2, 14, 31, 11, 15, 6, 3};
    }

    /* 5. synth_bass */
    {
        InstrumentDef *d = &bank->items[bank->count++];
        snprintf(d->id, sizeof(d->id), "synth_bass");
        d->unit_count = 1;
        instr_unit_init_subtractive(&d->units[0]);
        d->units[0].wave          = SID_CTRL_SAW;
        d->units[0].attack        = 0;
        d->units[0].decay         = 6;
        d->units[0].sustain       = 7;
        d->units[0].release       = 4;
        d->units[0].filter_on     = true;
        d->units[0].filter_mode   = SID_FILT_LP;
        d->units[0].filter_cutoff = 620;
        d->units[0].filter_res    = 7;
    }

    /* 6. chiptune_lead */
    {
        InstrumentDef *d = &bank->items[bank->count++];
        snprintf(d->id, sizeof(d->id), "chiptune_lead");
        d->unit_count = 1;
        instr_unit_init_subtractive(&d->units[0]);
        d->units[0].wave          = SID_CTRL_PULSE;
        d->units[0].pw            = 1024; /* 25% */
        d->units[0].attack        = 0;
        d->units[0].decay         = 4;
        d->units[0].sustain       = 11;
        d->units[0].release       = 5;
        d->units[0].filter_on     = false;
        d->units[0].lfo_target    = INSTR_LFO_FREQ;
        d->units[0].lfo_rate_hz   = 6.0f;
        d->units[0].lfo_depth     = 14;
    }
}

int instr_bank_add_new(InstrumentBank *bank, const char *base_id) {
    if (bank->count >= INSTR_MAX_BANK) return -1;
    int idx = bank->count++;
    InstrumentDef *d = &bank->items[idx];
    memset(d, 0, sizeof(*d));
    snprintf(d->id, sizeof(d->id), "%s_%d", (base_id && base_id[0]) ? base_id : "custom", idx + 1);
    d->unit_count = 1;
    instr_unit_init_subtractive(&d->units[0]);
    return idx;
}

int instr_bank_duplicate(InstrumentBank *bank, int idx) {
    if (bank->count >= INSTR_MAX_BANK || idx < 0 || idx >= bank->count) return -1;
    int nidx = bank->count++;
    bank->items[nidx] = bank->items[idx];
    snprintf(bank->items[nidx].id, sizeof(bank->items[nidx].id), "%.38s_copy", bank->items[idx].id);
    return nidx;
}

bool instr_bank_delete(InstrumentBank *bank, int idx) {
    if (bank->count <= 1 || idx < 0 || idx >= bank->count) return false;
    for (int i = idx; i < bank->count - 1; i++) {
        bank->items[i] = bank->items[i + 1];
    }
    bank->count--;
    return true;
}

static const char *wave_name_str(uint8_t wave) {
    if (wave & SID_CTRL_NOISE) return "NOISE";
    if (wave & SID_CTRL_PULSE) return "PULSE";
    if (wave & SID_CTRL_SAW)   return "SAW";
    return "TRI";
}

static const char *filt_mode_str(uint8_t m) {
    if (m & SID_FILT_HP) return "HP";
    if (m & SID_FILT_BP) return "BP";
    return "LP";
}

static const char *lfo_target_str(uint8_t t) {
    switch (t) {
        case INSTR_LFO_FREQ:   return "FREQ";
        case INSTR_LFO_PW:     return "PW";
        case INSTR_LFO_CUTOFF: return "CUTOFF";
        default:               return "OFF";
    }
}

int instr_format_rslab(const InstrumentDef *def, char *buf, int buf_size) {
    int pos = 0;
    pos += snprintf(buf + pos, (size_t)(buf_size - pos), "instrument \"%s\" {\n", def->id);
    for (int i = 0; i < def->unit_count && pos < buf_size - 64; i++) {
        const InstrumentUnit *u = &def->units[i];
        if (!u->enabled) {
            pos += snprintf(buf + pos, (size_t)(buf_size - pos), "    // unit %d (muted)\n", i + 1);
            continue;
        }
        pos += snprintf(buf + pos, (size_t)(buf_size - pos), "    unit %d {\n", i + 1);
        pos += snprintf(buf + pos, (size_t)(buf_size - pos), "        kind   = %s;\n",
                        u->kind == INSTR_UNIT_FM ? "FM" : "SUBTRACTIVE");
        if (u->delay_ms > 0) {
            pos += snprintf(buf + pos, (size_t)(buf_size - pos), "        delay  = %dms;\n", u->delay_ms);
        }
        if (u->pan != 128) {
            pos += snprintf(buf + pos, (size_t)(buf_size - pos), "        pan    = %u;\n", (unsigned)u->pan);
        }
        if (u->detune_cents != 0) {
            pos += snprintf(buf + pos, (size_t)(buf_size - pos), "        detune = %+d;\n", (int)u->detune_cents);
        }

        if (u->kind == INSTR_UNIT_SUBTRACTIVE) {
            int pw_pct = (u->pw * 100 + 2047) / 4095;
            if (u->wave & SID_CTRL_PULSE) {
                pos += snprintf(buf + pos, (size_t)(buf_size - pos),
                                "        osc    { wave = PULSE; pw = %d%%; }\n", pw_pct);
            } else {
                pos += snprintf(buf + pos, (size_t)(buf_size - pos),
                                "        osc    { wave = %s; }\n", wave_name_str(u->wave));
            }
            int sus_pct = (u->sustain * 100 + 7) / 15;
            pos += snprintf(buf + pos, (size_t)(buf_size - pos),
                            "        env    { attack = %ums; decay = %ums; sustain = %d%%; release = %ums; }\n",
                            (unsigned)SID_ATK_MS[u->attack & 15],
                            (unsigned)SID_DEC_MS[u->decay & 15],
                            sus_pct,
                            (unsigned)SID_DEC_MS[u->release & 15]);
            if (u->filter_on) {
                pos += snprintf(buf + pos, (size_t)(buf_size - pos),
                                "        filter { mode = %s; cutoff = %u; res = %u; }\n",
                                filt_mode_str(u->filter_mode),
                                (unsigned)u->filter_cutoff,
                                (unsigned)u->filter_res);
            }
            if (u->lfo_target != INSTR_LFO_OFF) {
                pos += snprintf(buf + pos, (size_t)(buf_size - pos),
                                "        lfo    { target = %s; rate = %.1fHz; depth = %u; }\n",
                                lfo_target_str(u->lfo_target),
                                (double)u->lfo_rate_hz,
                                (unsigned)u->lfo_depth);
            }
        } else {
            pos += snprintf(buf + pos, (size_t)(buf_size - pos),
                            "        algo = %u; fb = %u;\n", (unsigned)u->algo, (unsigned)u->fb);
            for (int op = 0; op < 4 && pos < buf_size - 64; op++) {
                const InstrFmOp *o = &u->ops[op];
                if (o->vel_sens > 0) {
                    pos += snprintf(buf + pos, (size_t)(buf_size - pos),
                                    "        op %d { mul = %u; tl = %u; ar = %u; dr = %u; sl = %u; rr = %u; vel_sens = %u; }\n",
                                    op + 1, o->mul, o->tl, o->ar, o->dr, o->sl, o->rr, o->vel_sens);
                } else {
                    pos += snprintf(buf + pos, (size_t)(buf_size - pos),
                                    "        op %d { mul = %u; tl = %u; ar = %u; dr = %u; sl = %u; rr = %u; }\n",
                                    op + 1, o->mul, o->tl, o->ar, o->dr, o->sl, o->rr);
                }
            }
        }
        pos += snprintf(buf + pos, (size_t)(buf_size - pos), "    }\n");
    }
    pos += snprintf(buf + pos, (size_t)(buf_size - pos), "}\n");
    return pos;
}

void instr_ensure_rack_for_def(SoundRack *rack, const InstrumentDef *def) {
    bool need_sid = false, need_fm = false;
    int sid_units = 0;
    for (int i = 0; i < def->unit_count; i++) {
        if (!def->units[i].enabled) continue;
        if (def->units[i].kind == INSTR_UNIT_FM) need_fm = true;
        else { need_sid = true; sid_units++; }
    }
    int have_sid = 0, have_fm = 0;
    for (int c = 0; c < rack->num_chips; c++) {
        if (rack->chips[c].type == CHIP_SID) have_sid++;
        else have_fm++;
    }
    if ((need_sid && have_sid == 0) || (need_fm && have_fm == 0) || (sid_units > 1 && have_sid < 2 && !need_fm)) {
        rack->num_chips = 0;
        if (need_sid && need_fm) {
            rack_set_slot(rack, 0, CHIP_SID, CH_ROUTE_MONO);
            rack_set_slot(rack, 1, CHIP_YM2612, CH_ROUTE_MONO);
        } else if (need_fm) {
            rack_set_single(rack, CHIP_YM2612, CH_ROUTE_MONO);
        } else {
            rack_set_multi(rack, 2, CHIP_SID);
        }
        rack_set_stereo(rack, true);
        rack_set_vol(rack, 14);
    }
}

static bool alloc_voice_for_kind(const SoundRack *rack, const InstrAuditionState *aud,
                                 InstrumentUnitKind kind, int *out_chip, int *out_local_v) {
    int best_chip = -1, best_lv = -1;
    uint32_t oldest_ms = UINT32_MAX;

    for (int c = 0; c < rack->num_chips; c++) {
        bool is_fm = (rack->chips[c].type == CHIP_YM2612 || rack->chips[c].type == CHIP_YM2608);
        if (kind == INSTR_UNIT_FM && !is_fm) continue;
        if (kind == INSTR_UNIT_SUBTRACTIVE && is_fm) continue;
        int nvoices = (rack->chips[c].type == CHIP_SID) ? 3 : 6;
        for (int v = 0; v < nvoices; v++) {
            bool busy = false;
            uint32_t busy_start = 0;
            for (int s = 0; s < INSTR_MAX_AUDITION_SLOTS; s++) {
                if (aud->slots[s].active && aud->slots[s].chip_idx == c && aud->slots[s].local_v == v) {
                    busy = true;
                    busy_start = aud->slots[s].start_ms;
                    break;
                }
            }
            if (!busy) {
                *out_chip = c;
                *out_local_v = v;
                return true;
            }
            if (busy_start < oldest_ms) {
                oldest_ms = busy_start;
                best_chip = c;
                best_lv = v;
            }
        }
    }
    if (best_chip >= 0) {
        *out_chip = best_chip;
        *out_local_v = best_lv;
        return true;
    }
    return false;
}

static void trigger_slot_hardware(SoundRack *rack, InstrAuditionSlot *slot) {
    if (slot->chip_idx < 0 || slot->chip_idx >= rack->num_chips) return;
    ChipSlot *cs = &rack->chips[slot->chip_idx];
    const InstrumentUnit *u = &slot->unit;
    double hz = slot->base_hz * pow(2.0, (double)u->detune_cents / 1200.0);

    if (cs->type == CHIP_SID && slot->local_v >= 0 && slot->local_v < 3) {
        SidChip *sid = &cs->sid;
        int v = slot->local_v;
        uint16_t base = (uint16_t)(v * 7);
        sid_set_pan(sid, v, u->pan);
        sid_set_voice_freq_hz(sid, v, hz);
        sid_poke(sid, base + 2, (uint8_t)(u->pw & 0xFF));
        sid_poke(sid, base + 3, (uint8_t)((u->pw >> 8) & 0x0F));
        sid_poke(sid, base + 5, (uint8_t)(((u->attack & 0x0F) << 4) | (u->decay & 0x0F)));
        sid_poke(sid, base + 6, (uint8_t)(((u->sustain & 0x0F) << 4) | (u->release & 0x0F)));

        uint8_t froute = sid_peek(sid, 0x17);
        if (u->filter_on) {
            sid_poke(sid, 0x15, (uint8_t)(u->filter_cutoff & 0x07));
            sid_poke(sid, 0x16, (uint8_t)((u->filter_cutoff >> 3) & 0xFF));
            froute = (uint8_t)((u->filter_res << 4) | (froute & 0x0F) | (1u << v));
            sid_poke(sid, 0x17, froute);
            uint8_t vol = sid_peek(sid, 0x18) & 0x0F;
            if (vol == 0) vol = rack->master_vol ? rack->master_vol : 14;
            sid_poke(sid, 0x18, (uint8_t)(u->filter_mode | vol));
        } else {
            froute &= (uint8_t)~(1u << v);
            sid_poke(sid, 0x17, froute);
            uint8_t m18 = sid_peek(sid, 0x18);
            if ((m18 & 0x0F) == 0) sid_poke(sid, 0x18, (uint8_t)((m18 & 0xF0) | (rack->master_vol ? rack->master_vol : 14)));
        }

        /* Gate off briefly to retrigger envelope cleanly, then gate on */
        sid_poke(sid, base + 4, (uint8_t)(u->wave & 0xF0));
        sid_poke(sid, base + 4, (uint8_t)((u->wave & 0xF0) | SID_CTRL_GATE));
    } else if ((cs->type == CHIP_YM2612 || cs->type == CHIP_YM2608) && slot->local_v >= 0 && slot->local_v < 6) {
        YmChip *ym = &cs->ym;
        int v = slot->local_v;
        ym_set_voice_gate(ym, v, false);
        ym_set_algo(ym, v, u->algo);
        ym_set_feedback(ym, v, u->fb);
        ym_set_voice_pan(ym, v, u->pan);
        int vel_att = (127 - (int)slot->velocity) / 8;
        for (int op = 0; op < 4; op++) {
            YmOp *dst = &ym->fm[v].ops[op];
            const InstrFmOp *src = &u->ops[op];
            dst->mul = src->mul;
            int tl = (int)src->tl + (vel_att * (int)src->vel_sens) / 4;
            if (tl < 0) tl = 0;
            if (tl > 127) tl = 127;
            dst->tl = (uint8_t)tl;
            dst->ar = src->ar;
            dst->dr = src->dr;
            dst->sl = src->sl;
            dst->rr = src->rr;
        }
        ym_set_voice_freq_hz(ym, v, hz);
        ym_set_voice_gate(ym, v, true);
    }
    slot->triggered = true;
}

static void release_slot_hardware(SoundRack *rack, InstrAuditionSlot *slot) {
    if (!slot->triggered || slot->chip_idx < 0 || slot->chip_idx >= rack->num_chips) return;
    ChipSlot *cs = &rack->chips[slot->chip_idx];
    if (cs->type == CHIP_SID && slot->local_v >= 0 && slot->local_v < 3) {
        uint16_t ctrl_reg = (uint16_t)(slot->local_v * 7 + 4);
        uint8_t cur = sid_peek(&cs->sid, ctrl_reg);
        sid_poke(&cs->sid, ctrl_reg, (uint8_t)(cur & ~SID_CTRL_GATE));
    } else if ((cs->type == CHIP_YM2612 || cs->type == CHIP_YM2608) && slot->local_v >= 0 && slot->local_v < 6) {
        ym_set_voice_gate(&cs->ym, slot->local_v, false);
    }
}

void instr_audition_note_on(InstrAuditionState *aud, SoundRack *rack, const InstrumentDef *def,
                            int midi_note, uint8_t velocity, uint32_t now_ms, uint32_t duration_ms) {
    instr_ensure_rack_for_def(rack, def);
    double base_hz = 440.0 * pow(2.0, ((double)midi_note - 69.0) / 12.0);

    for (int u = 0; u < def->unit_count; u++) {
        if (!def->units[u].enabled) continue;
        int chip_idx = -1, local_v = -1;
        if (!alloc_voice_for_kind(rack, aud, def->units[u].kind, &chip_idx, &local_v)) continue;

        int slot_idx = -1;
        for (int s = 0; s < INSTR_MAX_AUDITION_SLOTS; s++) {
            if (!aud->slots[s].active) { slot_idx = s; break; }
        }
        if (slot_idx < 0) {
            /* Steal slot matching same chip/voice or slot 0 */
            slot_idx = 0;
            for (int s = 0; s < INSTR_MAX_AUDITION_SLOTS; s++) {
                if (aud->slots[s].chip_idx == chip_idx && aud->slots[s].local_v == local_v) {
                    slot_idx = s;
                    break;
                }
            }
            release_slot_hardware(rack, &aud->slots[slot_idx]);
        }

        InstrAuditionSlot *sl = &aud->slots[slot_idx];
        memset(sl, 0, sizeof(*sl));
        sl->active      = true;
        sl->triggered   = false;
        sl->start_ms    = now_ms;
        sl->trigger_ms  = now_ms + (uint32_t)(def->units[u].delay_ms > 0 ? def->units[u].delay_ms : 0);
        sl->auto_off_ms = duration_ms > 0 ? (sl->trigger_ms + duration_ms) : 0;
        sl->midi_note   = midi_note;
        sl->chip_idx    = chip_idx;
        sl->local_v     = local_v;
        sl->base_hz     = base_hz;
        sl->velocity    = velocity;
        sl->unit        = def->units[u];

        if (sl->trigger_ms <= now_ms) {
            trigger_slot_hardware(rack, sl);
        }
    }
}

void instr_audition_note_off(InstrAuditionState *aud, SoundRack *rack, int midi_note) {
    for (int s = 0; s < INSTR_MAX_AUDITION_SLOTS; s++) {
        InstrAuditionSlot *sl = &aud->slots[s];
        if (!sl->active || sl->midi_note != midi_note) continue;
        release_slot_hardware(rack, sl);
        sl->active = false;
    }
}

void instr_audition_tick(InstrAuditionState *aud, SoundRack *rack, uint32_t now_ms) {
    for (int s = 0; s < INSTR_MAX_AUDITION_SLOTS; s++) {
        InstrAuditionSlot *sl = &aud->slots[s];
        if (!sl->active) continue;

        if (!sl->triggered && now_ms >= sl->trigger_ms) {
            trigger_slot_hardware(rack, sl);
        }

        if (sl->triggered && sl->auto_off_ms > 0 && now_ms >= sl->auto_off_ms) {
            release_slot_hardware(rack, sl);
            sl->active = false;
            continue;
        }

        /* Live LFO modulation for active subtractive audition slots */
        if (sl->triggered && sl->unit.kind == INSTR_UNIT_SUBTRACTIVE &&
            sl->unit.lfo_target != INSTR_LFO_OFF && sl->chip_idx >= 0 && sl->chip_idx < rack->num_chips &&
            rack->chips[sl->chip_idx].type == CHIP_SID) {
            SidChip *sid = &rack->chips[sl->chip_idx].sid;
            int v = sl->local_v;
            double dt = (double)(now_ms - sl->trigger_ms) / 1000.0;
            double lfo = sin(2.0 * M_PI * (double)sl->unit.lfo_rate_hz * dt);
            if (sl->unit.lfo_target == INSTR_LFO_FREQ) {
                double cents = (double)sl->unit.detune_cents + lfo * (double)sl->unit.lfo_depth;
                double hz = sl->base_hz * pow(2.0, cents / 1200.0);
                sid_set_voice_freq_hz(sid, v, hz);
            } else if (sl->unit.lfo_target == INSTR_LFO_PW) {
                int pw = (int)sl->unit.pw + (int)(lfo * (double)sl->unit.lfo_depth);
                if (pw < 128) pw = 128;
                if (pw > 3968) pw = 3968;
                uint16_t base = (uint16_t)(v * 7);
                sid_poke(sid, base + 2, (uint8_t)(pw & 0xFF));
                sid_poke(sid, base + 3, (uint8_t)((pw >> 8) & 0x0F));
            } else if (sl->unit.lfo_target == INSTR_LFO_CUTOFF) {
                int fc = (int)sl->unit.filter_cutoff + (int)(lfo * (double)sl->unit.lfo_depth);
                if (fc < 20) fc = 20;
                if (fc > 2047) fc = 2047;
                sid_poke(sid, 0x15, (uint8_t)(fc & 0x07));
                sid_poke(sid, 0x16, (uint8_t)((fc >> 3) & 0xFF));
            }
        }
    }
}

void instr_audition_stop_all(InstrAuditionState *aud, SoundRack *rack) {
    for (int s = 0; s < INSTR_MAX_AUDITION_SLOTS; s++) {
        if (aud->slots[s].active) {
            release_slot_hardware(rack, &aud->slots[s]);
            aud->slots[s].active = false;
        }
    }
}
