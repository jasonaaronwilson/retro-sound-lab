#include "script.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <math.h>

void script_init(SidScript *sc) {
    memset(sc, 0, sizeof(*sc));
    sc->bpm = 120.0;
}

static double block_time_sec(const SidScript *sc, const ScriptBlock *blk) {
    double bpm = sc->bpm > 0.0 ? sc->bpm : 120.0;
    return blk->trig_beats * (60.0 / bpm) + blk->trig_milli / 1000.0;
}

void script_reset_playback(SidScript *sc) {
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

static bool parse_atom_value(const char *s, BitfieldId field, uint32_t *out) {
    if (lookup_symbol(s, out)) return true;

    /* Note literal for freq/note fields (e.g. C4, A#3, Eb2) */
    if ((field == BF_FREQ) && isalpha((unsigned char)s[0])) {
        double hz = sid_note_to_hz(s);
        if (hz > 0.0) {
            double word = (hz * 16777216.0) / SID_CLOCK_PAL;
            if (word > 65535.0) word = 65535.0;
            *out = (uint32_t)(word + 0.5);
            return true;
        }
    }

    char *end = NULL;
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

static bool parse_value_expr(const char *expr, BitfieldId field, uint32_t *out) {
    char copy[128];
    snprintf(copy, sizeof(copy), "%s", expr);
    uint32_t acc = 0;
    char *p = copy;
    bool any = false;
    while (*p) {
        char *bar = strchr(p, '|');
        if (bar) *bar = '\0';
        /* trim whitespace */
        while (*p && isspace((unsigned char)*p)) p++;
        size_t len = strlen(p);
        while (len > 0 && isspace((unsigned char)p[len - 1])) p[--len] = '\0';
        if (*p) {
            uint32_t v = 0;
            if (!parse_atom_value(p, field, &v)) return false;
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
    const char *sub = name;
    if ((name[0] == 'v' || name[0] == 'V') && (name[1] >= '1' && name[1] <= '3') && name[2] == '.') {
        *out_voice = name[1] - '1';
        sub = name + 3;
        if (strcasecmp(sub, "freq") == 0 || strcasecmp(sub, "note") == 0) { *out_id = BF_FREQ; return true; }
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
        return false;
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
    if (strcasecmp(name, "bpm") == 0) { *out_id = BF_BPM; return true; }
    if (strcasecmp(name, "loop_beats") == 0) { *out_id = BF_LOOP_BEATS; return true; }
    if (strcasecmp(name, "loop_milli") == 0) { *out_id = BF_LOOP_MILLI; return true; }
    return false;
}

void script_apply_assign(SidChip *sid, const ScriptAssign *a) {
    int b = a->voice * 7;
    uint32_t v = a->value;

    switch (a->field) {
        case BF_VOL:
            sid_poke(sid, 0x18, (sid->regs[0x18] & 0xF0) | (uint8_t)(v & 0x0F));
            break;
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
        case BF_FILTER_CUTOFF:
            if (v > 2047) v = 2047;
            sid_poke(sid, 0x15, (uint8_t)(v & 0x07));
            sid_poke(sid, 0x16, (uint8_t)((v >> 3) & 0xFF));
            break;
        case BF_FILTER_RES:
            sid_poke(sid, 0x17, (sid->regs[0x17] & 0x0F) | (uint8_t)((v & 0x0F) << 4));
            break;
        case BF_FILTER_ROUTE:
            sid_poke(sid, 0x17, (sid->regs[0x17] & 0xF0) | (uint8_t)(v & 0x07));
            break;
        case BF_STEREO:
            sid_set_stereo(sid, v != 0);
            break;

        case BF_FREQ:
            sid_poke(sid, (uint16_t)(b + 0), (uint8_t)(v & 0xFF));
            sid_poke(sid, (uint16_t)(b + 1), (uint8_t)((v >> 8) & 0xFF));
            break;
        case BF_FREQ_LO:
            sid_poke(sid, (uint16_t)(b + 0), (uint8_t)(v & 0xFF));
            break;
        case BF_FREQ_HI:
            sid_poke(sid, (uint16_t)(b + 1), (uint8_t)(v & 0xFF));
            break;
        case BF_PW:
            sid_poke(sid, (uint16_t)(b + 2), (uint8_t)(v & 0xFF));
            sid_poke(sid, (uint16_t)(b + 3), (uint8_t)((v >> 8) & 0x0F));
            break;
        case BF_PW_LO:
            sid_poke(sid, (uint16_t)(b + 2), (uint8_t)(v & 0xFF));
            break;
        case BF_PW_HI:
            sid_poke(sid, (uint16_t)(b + 3), (uint8_t)(v & 0x0F));
            break;
        case BF_CTRL:
            sid_poke(sid, (uint16_t)(b + 4), (uint8_t)(v & 0xFF));
            break;
        case BF_WAVE:
            sid_poke(sid, (uint16_t)(b + 4), (sid->regs[b + 4] & 0x0F) | (uint8_t)((v & 0x0F) << 4));
            break;
        case BF_TRI:
            sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_TRI) : (sid->regs[b + 4] & ~SID_CTRL_TRI));
            break;
        case BF_SAW:
            sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_SAW) : (sid->regs[b + 4] & ~SID_CTRL_SAW));
            break;
        case BF_PULSE:
            sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_PULSE) : (sid->regs[b + 4] & ~SID_CTRL_PULSE));
            break;
        case BF_NOISE:
            sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_NOISE) : (sid->regs[b + 4] & ~SID_CTRL_NOISE));
            break;
        case BF_GATE:
            sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_GATE) : (sid->regs[b + 4] & ~SID_CTRL_GATE));
            break;
        case BF_SYNC:
            sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_SYNC) : (sid->regs[b + 4] & ~SID_CTRL_SYNC));
            break;
        case BF_RING:
            sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_RING) : (sid->regs[b + 4] & ~SID_CTRL_RING));
            break;
        case BF_TEST:
            sid_poke(sid, (uint16_t)(b + 4), v ? (sid->regs[b + 4] | SID_CTRL_TEST) : (sid->regs[b + 4] & ~SID_CTRL_TEST));
            break;
        case BF_ATTACK:
            sid_poke(sid, (uint16_t)(b + 5), (sid->regs[b + 5] & 0x0F) | (uint8_t)((v & 0x0F) << 4));
            break;
        case BF_DECAY:
            sid_poke(sid, (uint16_t)(b + 5), (sid->regs[b + 5] & 0xF0) | (uint8_t)(v & 0x0F));
            break;
        case BF_SUSTAIN:
            sid_poke(sid, (uint16_t)(b + 6), (sid->regs[b + 6] & 0x0F) | (uint8_t)((v & 0x0F) << 4));
            break;
        case BF_RELEASE:
            sid_poke(sid, (uint16_t)(b + 6), (sid->regs[b + 6] & 0xF0) | (uint8_t)(v & 0x0F));
            break;
        case BF_PAN:
            sid_set_pan(sid, a->voice, (uint8_t)(v & 0xFF));
            break;
        case BF_VOICE_FILT: {
            uint8_t bit = (uint8_t)(1 << a->voice);
            sid_poke(sid, 0x17, v ? (sid->regs[0x17] | bit) : (sid->regs[0x17] & ~bit));
            break;
        }
        default:
            break;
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

static bool parse_assignment(const char **pp, SidScript *sc, SidChip *sid, ScriptBlock *blk, char *err_buf, int err_len) {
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
    p++; /* skip '=' */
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
    if (!parse_value_expr(rhs, fid, &val)) {
        snprintf(err_buf, err_len, "Invalid value '%s' for '%s'", rhs, lhs);
        return false;
    }

    if (fid == BF_BPM) {
        if (val > 0 && val <= 400) sc->bpm = (double)val;
    } else if (fid == BF_LOOP_BEATS) {
        sc->loop_beats = (double)val;
    } else if (fid == BF_LOOP_MILLI) {
        sc->loop_milli = (double)val;
    } else {
        ScriptAssign a = { fid, voice, val };
        if (blk) {
            if (blk->num_assigns >= SCRIPT_MAX_ASSIGNS_PER_BLOCK) {
                snprintf(err_buf, err_len, "Too many assignments in block");
                return false;
            }
            blk->assigns[blk->num_assigns++] = a;
        } else if (sid) {
            script_apply_assign(sid, &a);
        }
    }

    *pp = p;
    return true;
}

static bool parse_time_term(const char **pp, double *out_beats, double *out_milli, char *err_buf, int err_len) {
    const char *p = skip_ws_and_comments(*pp);
    bool is_beat = (strncasecmp(p, "beat", 4) == 0 && (p[4] == '(' || isspace((unsigned char)p[4])));
    bool is_milli = (strncasecmp(p, "milli", 5) == 0 && (p[5] == '(' || isspace((unsigned char)p[5])));

    if (!is_beat && !is_milli) {
        snprintf(err_buf, err_len, "Expected 'beat(...)' or 'milli(...)'");
        return false;
    }

    p += is_beat ? 4 : 5;
    p = skip_ws_and_comments(p);
    if (*p != '(') {
        snprintf(err_buf, err_len, "Expected '(' after %s", is_beat ? "beat" : "milli");
        return false;
    }
    p++;
    char *end = NULL;
    double param = strtod(p, &end);
    if (end == p) {
        snprintf(err_buf, err_len, "Expected number inside %s(...)", is_beat ? "beat" : "milli");
        return false;
    }
    p = skip_ws_and_comments(end);
    if (*p != ')') {
        snprintf(err_buf, err_len, "Expected ')'");
        return false;
    }
    p++;

    *out_beats = is_beat ? param : 0.0;
    *out_milli = is_milli ? param : 0.0;
    *pp = p;
    return true;
}

static bool parse_time_expr(const char **pp, double *out_beats, double *out_milli, char *err_buf, int err_len) {
    double b = 0.0, m = 0.0;
    if (!parse_time_term(pp, &b, &m, err_buf, err_len)) return false;

    double total_b = b;
    double total_m = m;
    for (;;) {
        const char *p = skip_ws_and_comments(*pp);
        if (*p != '+' && *p != '-') {
            *pp = p;
            break;
        }
        char op = *p++;
        *pp = p;
        if (!parse_time_term(pp, &b, &m, err_buf, err_len)) return false;
        if (op == '+') {
            total_b += b;
            total_m += m;
        } else {
            total_b -= b;
            total_m -= m;
        }
    }

    *out_beats = total_b;
    *out_milli = total_m;
    return true;
}

bool script_parse_text(SidScript *sc, SidChip *sid, const char *text, char *err_buf, int err_len) {
    const char *p = text;
    while (*(p = skip_ws_and_comments(p))) {
        bool is_every = false;
        if (strncasecmp(p, "every", 5) == 0 && isspace((unsigned char)p[5])) {
            is_every = true;
            p = skip_ws_and_comments(p + 5);
        }

        bool is_beat = (strncasecmp(p, "beat", 4) == 0 && (p[4] == '(' || isspace((unsigned char)p[4])));
        bool is_milli = (strncasecmp(p, "milli", 5) == 0 && (p[5] == '(' || isspace((unsigned char)p[5])));

        if (is_beat || is_milli) {
            double trig_b = 0.0, trig_m = 0.0;
            if (!parse_time_expr(&p, &trig_b, &trig_m, err_buf, err_len)) return false;

            if (sc->num_blocks >= SCRIPT_MAX_BLOCKS) {
                snprintf(err_buf, err_len, "Too many timed blocks (max %d)", SCRIPT_MAX_BLOCKS);
                return false;
            }
            ScriptBlock *blk = &sc->blocks[sc->num_blocks++];
            memset(blk, 0, sizeof(*blk));
            blk->trig_type = is_every ? TRIG_EVERY : TRIG_AT;
            blk->trig_beats = trig_b;
            blk->trig_milli = trig_m;
            blk->next_fire_sec = block_time_sec(sc, blk);

            if (*p == '{') {
                p++;
                while (*(p = skip_ws_and_comments(p)) && *p != '}') {
                    if (!parse_assignment(&p, sc, sid, blk, err_buf, err_len)) return false;
                }
                if (*p != '}') {
                    snprintf(err_buf, err_len, "Missing '}'");
                    return false;
                }
                p++;
            } else if (*p == ':') {
                p++;
                /* Parse single-line assignments after ':' until newline */
                while (*p && *p != '\n') {
                    while (*p && (*p == ' ' || *p == '\t')) p++;
                    if (!*p || *p == '\n' || (p[0] == '/' && p[1] == '/')) break;
                    if (!parse_assignment(&p, sc, sid, blk, err_buf, err_len)) return false;
                }
            } else {
                snprintf(err_buf, err_len, "Expected '{' or ':' after condition");
                return false;
            }
        } else {
            /* Top-level immediate assignment */
            if (!parse_assignment(&p, sc, sid, NULL, err_buf, err_len)) return false;
        }
    }
    return true;
}

bool script_load_file(SidScript *sc, SidChip *sid, const char *path, char *err_buf, int err_len) {
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err_buf, err_len, "Cannot open '%s'", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 262144) {
        fclose(f);
        snprintf(err_buf, err_len, "Invalid file size");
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
    snprintf(sc->filename, sizeof(sc->filename), "%s", path);
    bool ok = script_parse_text(sc, sid, buf, err_buf, err_len);
    free(buf);

    if (ok) {
        sc->loaded = true;
        sc->running = (sc->num_blocks > 0);
        script_reset_playback(sc);
    }
    return ok;
}

void script_tick(SidScript *sc, SidChip *sid, double dt) {
    if (!sc->running || sc->num_blocks == 0) return;

    sc->elapsed_sec += dt;
    double bpm = sc->bpm > 0.0 ? sc->bpm : 120.0;
    double loop_sec = 0.0;
    if (sc->loop_beats > 0.0) loop_sec += sc->loop_beats * (60.0 / bpm);
    if (sc->loop_milli > 0.0) loop_sec += sc->loop_milli / 1000.0;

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
                script_apply_assign(sid, &blk->assigns[a]);
            }
        }
    }
}

void script_print_fields(void) {
    printf("\n--- SID-C BITFIELDS & SYMBOLIC VALUES ---\n");
    printf("Global:  vol (ZERO_VOLUME, HALF_VOLUME, MAX_VOLUME), stereo (STEREO_ON, MONO)\n");
    printf("         bpm, loop_beats, loop_milli\n");
    printf("Filter:  filter.mode (FILTER_OFF, LP, BP, HP), filter.lp/bp/hp (ON/OFF)\n");
    printf("         filter.cutoff (CUTOFF_MIN..CUTOFF_MAX), filter.res (RES_NONE..RES_MAX)\n");
    printf("         filter.route (ROUTE_NONE, ROUTE_V1, ROUTE_V2, ROUTE_V3, ROUTE_ALL)\n");
    printf("Voice N: v1..v3 + .freq/.note (C4, A#3), .pw (PW_THIN..PW_WIDE)\n");
    printf("         .wave (WAVE_OFF, TRI, SAW, PULSE, NOISE), .tri/.saw/.pulse/.noise (ON/OFF)\n");
    printf("         .gate, .sync, .ring, .test (ON/OFF), .filter (ON/OFF)\n");
    printf("         .attack (ATK_INSTANT..ATK_MAX), .decay (DEC_FAST..DEC_SLOW)\n");
    printf("         .sustain (SUS_ZERO..SUS_MAX), .release (REL_FAST..REL_SLOW)\n");
    printf("         .pan (PAN_LEFT, PAN_CENTER, PAN_RIGHT)\n");
    printf("Timing:  beat(N) { ... } | every beat(N) { ... } | milli(MS) { ... } | every milli(MS) { ... }\n");
    printf("-----------------------------------------\n");
    fflush(stdout);
}
