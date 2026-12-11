#include "cli.h"
#include "fileio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>

static bool parse_num(const char *s, long *out) {
    if (!s || !*s) return false;
    char *end = NULL;
    long v;
    if (s[0] == '$') {
        if (!s[1]) return false;
        v = strtol(s + 1, &end, 16);
    } else if (s[0] == '0' && (s[1] == 'x' || s[1] == 'X')) {
        if (!s[2]) return false;
        v = strtol(s + 2, &end, 16);
    } else {
        v = strtol(s, &end, 10);
    }
    if (end == s || *end != '\0') return false;
    *out = v;
    return true;
}

static void str_lower(char *s) {
    for (; *s; s++) *s = (char)tolower((unsigned char)*s);
}

static int tokenize(char *buf, char *argv[], int max_args) {
    int argc = 0;
    char *p = buf;
    while (*p && argc < max_args) {
        while (*p && (isspace((unsigned char)*p) || *p == ',')) p++;
        if (!*p) break;
        if (*p == '"') {
            p++;
            argv[argc++] = p;
            while (*p && *p != '"') p++;
            if (*p == '"') *p++ = '\0';
        } else {
            argv[argc++] = p;
            while (*p && !isspace((unsigned char)*p) && *p != ',') p++;
            if (*p) *p++ = '\0';
        }
    }
    return argc;
}

bool cli_execute(CliContext *ctx, const char *line, char *out_buf, int out_len) {
    char copy[1024];
    snprintf(copy, sizeof(copy), "%s", line ? line : "");

    char *argv[8];
    int argc = tokenize(copy, argv, 8);
    if (argc == 0) {
        if (out_buf && out_len > 0) out_buf[0] = '\0';
        return true;
    }

    char cmd[32];
    snprintf(cmd, sizeof(cmd), "%s", argv[0]);
    str_lower(cmd);

    if (strcmp(cmd, "quit") == 0 || strcmp(cmd, "exit") == 0 || strcmp(cmd, "q") == 0) {
        SDL_LockMutex(ctx->lock);
        *ctx->quit_flag = true;
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Exiting...");
        return false;
    }

    if (strcmp(cmd, "help") == 0 || strcmp(cmd, "?") == 0) {
        if (out_buf) snprintf(out_buf, out_len,
                              "Cmds: rack, mem, chip, poke, peek, note, wave, adsr, filter, vol, stereo, pan, load, save, run, stop, fields, reset, quit");
        return true;
    }

    /* Direct SID-C bitfield assignment, chip/rack config, or timed block */
    if (strchr(line, '=') != NULL ||
        strncasecmp(cmd, "beat", 4) == 0 ||
        strncasecmp(cmd, "milli", 5) == 0 ||
        strncasecmp(cmd, "cycle", 5) == 0 ||
        strcmp(cmd, "every") == 0) {
        char err[160] = {0};
        SDL_LockMutex(ctx->lock);
        bool ok = script_parse_text(ctx->script, ctx->rack, line, err, sizeof(err));
        if (ok && ctx->script->num_blocks > 0 && !ctx->script->running) {
            ctx->script->loaded = true;
            ctx->script->running = true;
        }
        SDL_UnlockMutex(ctx->lock);
        if (ok) {
            if (out_buf) snprintf(out_buf, out_len, "OK: %s", line);
        } else {
            if (out_buf) snprintf(out_buf, out_len, "Syntax error: %s", err);
        }
        return true;
    }

    if (strcmp(cmd, "rack") == 0 || strcmp(cmd, "dump") == 0) {
        SDL_LockMutex(ctx->lock);
        int nc = ctx->rack->num_chips;
        int tv = rack_total_voices(ctx->rack);
        const char *ct = nc > 0 ? chip_type_name(ctx->rack->chips[0].type) : "NONE";
        bool st = ctx->rack->stereo;
        uint8_t mv = ctx->rack->master_vol;
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Rack: %dx %s (%d voices, %s, vol=%u)",
                              nc, ct, tv, st ? "STEREO" : "MONO", mv);
        return true;
    }

    if (strcmp(cmd, "mem") == 0 || strcmp(cmd, "memmap") == 0 || strcmp(cmd, "memory") == 0) {
        if (out_buf && out_len > 0) {
            size_t pos = 0;
            size_t cap = (size_t)out_len;
            out_buf[0] = '\0';
            SDL_LockMutex(ctx->lock);
            int nc = ctx->rack->num_chips;
            bool st = ctx->rack->stereo;
            int vbase = 1;
            int n = snprintf(out_buf + pos, cap - pos,
                             "MEMORY LAYOUT (%d chip%s, %s):",
                             nc, nc == 1 ? "" : "s", st ? "STEREO_ON" : "MONO");
            if (n > 0) pos += ((size_t)n < cap - pos) ? (size_t)n : (cap - pos - 1);
            for (int c = 0; c < nc && pos + 1 < cap; c++) {
                const ChipSlot *cs = &ctx->rack->chips[c];
                int nv = (cs->type == CHIP_SID) ? 3 : ym_voice_count(&cs->ym);
                if (cs->type == CHIP_SID) {
                    uint16_t base = (uint16_t)(0xD400 + c * 0x20);
                    n = snprintf(out_buf + pos, cap - pos,
                                 "\n  SLOT %d: %-6s %-6s v%d..v%d  $%04X-$%04X (V1..3) $%04X-$%04X (Flt) $%04X-$%04X (Ext)",
                                 c, chip_type_name(cs->type), chip_route_name(cs->route),
                                 vbase, vbase + nv - 1,
                                 base, base + 0x14, base + 0x15, base + 0x18, base + 0x19, base + 0x20);
                } else {
                    n = snprintf(out_buf + pos, cap - pos,
                                 "\n  SLOT %d: %-6s %-6s v%d..v%d  $4000/$4001 (P0) $4002/$4003 (P1)",
                                 c, chip_type_name(cs->type), chip_route_name(cs->route),
                                 vbase, vbase + nv - 1);
                }
                if (n > 0) pos += ((size_t)n < cap - pos) ? (size_t)n : (cap - pos - 1);
                vbase += nv;
            }
            SDL_UnlockMutex(ctx->lock);
        }
        return true;
    }

    if (strcmp(cmd, "chip") == 0) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: chip <sid|ym2612|ym2608> [count]");
            return true;
        }
        ChipType ct = CHIP_SID;
        if (strcasecmp(argv[1], "sid") == 0) ct = CHIP_SID;
        else if (strcasecmp(argv[1], "ym2612") == 0 || strcasecmp(argv[1], "opn2") == 0) ct = CHIP_YM2612;
        else if (strcasecmp(argv[1], "ym2608") == 0 || strcasecmp(argv[1], "opna") == 0) ct = CHIP_YM2608;
        else {
            if (out_buf) snprintf(out_buf, out_len, "Unknown chip '%s'. Use sid, ym2612, or ym2608.", argv[1]);
            return true;
        }
        long cnt = 1;
        if (argc >= 3) parse_num(argv[2], &cnt);
        if (cnt < 1) cnt = 1; if (cnt > RACK_MAX_CHIPS) cnt = RACK_MAX_CHIPS;

        SDL_LockMutex(ctx->lock);
        ctx->script->running = false;
        if (cnt > 1) rack_set_multi(ctx->rack, (int)cnt, ct);
        else rack_set_single(ctx->rack, ct, CH_ROUTE_MONO);
        int tv = rack_total_voices(ctx->rack);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Rack: %ldx %s (%d voices)", cnt, chip_type_name(ct), tv);
        return true;
    }

    if (strcmp(cmd, "poke") == 0) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: poke <addr> <val>");
            return true;
        }
        long addr = 0, val = 0;
        if (!parse_num(argv[1], &addr) || !parse_num(argv[2], &val)) {
            if (out_buf) snprintf(out_buf, out_len, "Invalid number. Use $HEX, 0xHEX, or decimal.");
            return true;
        }
        SDL_LockMutex(ctx->lock);
        if (ctx->rack->chips[0].type != CHIP_SID) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Chip 0 is not SID (use 'chip sid' or bitfields).");
            return true;
        }
        sid_poke(&ctx->rack->chips[0].sid, (uint16_t)addr, (uint8_t)(val & 0xFF));
        SDL_UnlockMutex(ctx->lock);
        uint16_t norm = (addr < SID_NUM_REGS) ? (uint16_t)(SID_BASE_ADDR + addr) : (uint16_t)addr;
        if (out_buf) snprintf(out_buf, out_len, "POKE $%04X, $%02X (%ld)", norm, (uint8_t)(val & 0xFF), val & 0xFF);
        return true;
    }

    if (strcmp(cmd, "peek") == 0) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: peek <addr>");
            return true;
        }
        long addr = 0;
        if (!parse_num(argv[1], &addr)) {
            if (out_buf) snprintf(out_buf, out_len, "Invalid address.");
            return true;
        }
        SDL_LockMutex(ctx->lock);
        if (ctx->rack->chips[0].type != CHIP_SID) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Chip 0 is not SID.");
            return true;
        }
        uint8_t v = sid_peek(&ctx->rack->chips[0].sid, (uint16_t)addr);
        SDL_UnlockMutex(ctx->lock);
        uint16_t norm = (addr < SID_NUM_REGS) ? (uint16_t)(SID_BASE_ADDR + addr) : (uint16_t)addr;
        if (out_buf) snprintf(out_buf, out_len, "PEEK $%04X = $%02X (%d)", norm, v, v);
        return true;
    }

    if (strcmp(cmd, "stereo") == 0) {
        if (argc < 2) {
            SDL_LockMutex(ctx->lock);
            bool st = ctx->rack->stereo;
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Stereo is %s", st ? "ON" : "OFF");
            return true;
        }
        char arg[16];
        snprintf(arg, sizeof(arg), "%s", argv[1]);
        str_lower(arg);
        bool en = (strcmp(arg, "on") == 0 || strcmp(arg, "1") == 0 || strcmp(arg, "true") == 0);
        SDL_LockMutex(ctx->lock);
        rack_set_stereo(ctx->rack, en);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Stereo: %s", en ? "ON" : "OFF");
        return true;
    }

    if (strcmp(cmd, "pan") == 0) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: pan <voice 1-N> <0-255|L|C|R>");
            return true;
        }
        long v = 0;
        SDL_LockMutex(ctx->lock);
        int tv = rack_total_voices(ctx->rack);
        if (!parse_num(argv[1], &v) || v < 1 || v > tv) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Voice must be 1..%d.", tv);
            return true;
        }
        char arg[16];
        snprintf(arg, sizeof(arg), "%s", argv[2]);
        str_lower(arg);
        long p = 128;
        if (strcmp(arg, "l") == 0 || strcmp(arg, "left") == 0) p = 0;
        else if (strcmp(arg, "c") == 0 || strcmp(arg, "center") == 0) p = 128;
        else if (strcmp(arg, "r") == 0 || strcmp(arg, "right") == 0) p = 255;
        else if (!parse_num(argv[2], &p) || p < 0 || p > 255) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Pan must be 0..255 or L/C/R.");
            return true;
        }
        rack_set_voice_pan(ctx->rack, (int)v - 1, (uint8_t)p);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Voice %ld Pan = %ld", v, p);
        return true;
    }

    if (strcmp(cmd, "vol") == 0) {
        long vol = 0;
        if (argc < 2 || !parse_num(argv[1], &vol) || vol < 0 || vol > 15) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: vol <0-15>");
            return true;
        }
        SDL_LockMutex(ctx->lock);
        rack_set_vol(ctx->rack, (uint8_t)vol);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Volume = %ld", vol);
        return true;
    }

    if (strcmp(cmd, "note") == 0) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: note <1-N> <C4|A#3|off>");
            return true;
        }
        long v = 0;
        SDL_LockMutex(ctx->lock);
        int tv = rack_total_voices(ctx->rack);
        if (!parse_num(argv[1], &v) || v < 1 || v > tv) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Voice must be 1..%d.", tv);
            return true;
        }
        int vi = (int)v - 1;
        if (strcasecmp(argv[2], "off") == 0) {
            rack_set_voice_gate(ctx->rack, vi, false);
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Voice %ld Gate OFF", v);
            return true;
        }
        double hz = sid_note_to_hz(argv[2]);
        if (hz <= 0.0) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Invalid note '%s'.", argv[2]);
            return true;
        }
        rack_set_voice_freq_hz(ctx->rack, vi, hz);
        rack_set_voice_gate(ctx->rack, vi, true);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Voice %ld -> %s (%.1f Hz) Gate ON", v, argv[2], hz);
        return true;
    }

    if (strcmp(cmd, "wave") == 0) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: wave <1-N> <tri|saw|pulse|noise|off>");
            return true;
        }
        long v = 0;
        SDL_LockMutex(ctx->lock);
        int tv = rack_total_voices(ctx->rack);
        if (!parse_num(argv[1], &v) || v < 1 || v > tv) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Voice must be 1..%d.", tv);
            return true;
        }
        char w[16];
        snprintf(w, sizeof(w), "%s", argv[2]);
        str_lower(w);
        uint8_t wbit = 0;
        if (strcmp(w, "tri") == 0) wbit = SID_CTRL_TRI;
        else if (strcmp(w, "saw") == 0) wbit = SID_CTRL_SAW;
        else if (strcmp(w, "pulse") == 0 || strcmp(w, "sq") == 0) wbit = SID_CTRL_PULSE;
        else if (strcmp(w, "noise") == 0) wbit = SID_CTRL_NOISE;
        else if (strcmp(w, "off") == 0) wbit = 0;
        else {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Unknown wave '%s'.", w);
            return true;
        }
        rack_set_voice_wave(ctx->rack, (int)v - 1, wbit);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Voice %ld Wave = %s", v, w);
        return true;
    }

    if (strcmp(cmd, "adsr") == 0) {
        if (argc < 6) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: adsr <1-N> <A> <D> <S> <R>");
            return true;
        }
        long v, a, d, s, r;
        SDL_LockMutex(ctx->lock);
        int tv = rack_total_voices(ctx->rack);
        if (!parse_num(argv[1], &v) || v < 1 || v > tv ||
            !parse_num(argv[2], &a) || !parse_num(argv[3], &d) ||
            !parse_num(argv[4], &s) || !parse_num(argv[5], &r)) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Invalid ADSR arguments.");
            return true;
        }
        rack_set_voice_adsr(ctx->rack, (int)v - 1, (uint8_t)a, (uint8_t)d, (uint8_t)s, (uint8_t)r);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Voice %ld ADSR = %ld/%ld/%ld/%ld", v, a, d, s, r);
        return true;
    }

    if (strcmp(cmd, "filter") == 0) {
        if (argc < 4) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: filter <lp|bp|hp|off> <cutoff 0-2047> <res 0-15> [route 0-7]");
            return true;
        }
        char m[16];
        snprintf(m, sizeof(m), "%s", argv[1]);
        str_lower(m);
        uint8_t mbit = 0;
        if (strcmp(m, "lp") == 0) mbit = SID_FILT_LP;
        else if (strcmp(m, "bp") == 0) mbit = SID_FILT_BP;
        else if (strcmp(m, "hp") == 0) mbit = SID_FILT_HP;
        long fc = 1024, res = 0, route = 7;
        parse_num(argv[2], &fc);
        parse_num(argv[3], &res);
        if (argc >= 5) parse_num(argv[4], &route);
        if (fc < 0) fc = 0; if (fc > 2047) fc = 2047;
        if (res < 0) res = 0; if (res > 15) res = 15;
        if (route < 0) route = 0; if (route > 7) route = 7;

        SDL_LockMutex(ctx->lock);
        for (int c = 0; c < ctx->rack->num_chips; c++) {
            if (ctx->rack->chips[c].type == CHIP_SID) {
                SidChip *sid = &ctx->rack->chips[c].sid;
                sid_poke(sid, 0x15, (uint8_t)(fc & 0x07));
                sid_poke(sid, 0x16, (uint8_t)((fc >> 3) & 0xFF));
                sid_poke(sid, 0x17, (uint8_t)(((res & 0x0F) << 4) | (route & 0x07)));
                uint8_t vol = sid->regs[0x18] & 0x0F;
                sid_poke(sid, 0x18, vol | mbit);
            }
        }
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Filter %s fc=%ld res=%ld route=%ld", m, fc, res, route);
        return true;
    }

    if (strcmp(cmd, "preset") == 0) {
        if (argc < 2 || strcasecmp(argv[1], "list") == 0) {
            if (out_buf) snprintf(out_buf, out_len, "Presets: 0:Init 1:Lead 2:Bass 3:Pad 4:Arp 5:Sci-Fi 6:Noise");
            return true;
        }
        long idx = -1;
        if (!parse_num(argv[1], &idx)) {
            char p[32];
            snprintf(p, sizeof(p), "%s", argv[1]);
            str_lower(p);
            if (strstr(p, "init")) idx = PRESET_INIT;
            else if (strstr(p, "lead")) idx = PRESET_LEAD;
            else if (strstr(p, "bass")) idx = PRESET_BASS;
            else if (strstr(p, "pad")) idx = PRESET_PAD;
            else if (strstr(p, "arp")) idx = PRESET_ARP;
            else if (strstr(p, "sci") || strstr(p, "laser")) idx = PRESET_LASER;
            else if (strstr(p, "noise") || strstr(p, "drum")) idx = PRESET_NOISE_DRUM;
        }
        if (idx < 0 || idx >= PRESET_COUNT) {
            if (out_buf) snprintf(out_buf, out_len, "Unknown preset. Use 'preset list'.");
            return true;
        }
        SDL_LockMutex(ctx->lock);
        if (ctx->rack->chips[0].type == CHIP_SID) {
            sid_demo_stop(&ctx->rack->chips[0].sid);
            sid_load_preset(&ctx->rack->chips[0].sid, (SidPreset)idx);
        }
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Loaded preset: %s", sid_preset_name((SidPreset)idx));
        return true;
    }

    if (strcmp(cmd, "demo") == 0) {
        bool play = true;
        SDL_LockMutex(ctx->lock);
        if (argc >= 2 && (strcasecmp(argv[1], "stop") == 0 || strcasecmp(argv[1], "off") == 0)) {
            play = false;
        } else if (argc < 2) {
            play = !script_is_demo_playing(ctx->script, ctx->rack);
        }
        if (play) script_start_demo_for_rack(ctx->script, ctx->rack);
        else script_stop_demo(ctx->script, ctx->rack);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Demo tune: %s", play ? "PLAYING" : "STOPPED");
        return true;
    }

    bool is_loadsidc = (strcmp(cmd, "loadsidc") == 0);
    if (strcmp(cmd, "loadsid") == 0 || is_loadsidc ||
        (strcmp(cmd, "load") == 0 && argc >= 2 && strlen(argv[1]) > 4 &&
         strcasecmp(argv[1] + strlen(argv[1]) - 4, ".sid") == 0)) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: %s <file.sid> [song] [secs]", is_loadsidc ? "loadsidc" : "loadsid");
            return true;
        }
        long song = 0, secs = 0;
        if (argc >= 3) parse_num(argv[2], &song);
        if (argc >= 4) parse_num(argv[3], &secs);

        uint8_t *raw_bytes = NULL;
        size_t raw_len = 0;
        fileio_read_bytes(argv[1], &raw_bytes, &raw_len);

        char *hdr_rep = NULL;
        char hdr_warn[256] = {0};
        SidFileInfo hdr_info = {0};
        if (raw_bytes) {
            sidfile_inspect_header(raw_bytes, raw_len, &hdr_info, &hdr_rep, hdr_warn, sizeof(hdr_warn));
        }

        char *rslab_txt = NULL;
        SidFileInfo info;
        Cpu6502Stats *stats = (Cpu6502Stats *)calloc(1, sizeof(Cpu6502Stats));
        char err[160] = {0};
        bool imported = is_loadsidc
            ? sidfile_import_cycles_to_rslab(argv[1], (int)song, (int)secs, &rslab_txt, &info, stats, err, sizeof(err))
            : sidfile_import_auto_to_rslab(argv[1], (int)song, (int)secs, &rslab_txt, &info, stats, err, sizeof(err));
        if (!imported) {
            free(stats);
            if (raw_bytes) {
                SDL_LockMutex(ctx->lock);
                script_stop_demo(ctx->script, ctx->rack);
                script_init(ctx->script);
                ctx->script->sid_raw = raw_bytes;
                ctx->script->sid_raw_len = raw_len;
                ctx->script->sid_header_report = hdr_rep;
                snprintf(ctx->script->sid_warning, sizeof(ctx->script->sid_warning), "%s%s%s",
                         err, hdr_warn[0] ? " | " : "", hdr_warn);
                snprintf(ctx->script->filename, sizeof(ctx->script->filename), "%s", argv[1]);
                snprintf(ctx->script->title, sizeof(ctx->script->title), "%s",
                         hdr_info.name[0] ? hdr_info.name : argv[1]);
                ctx->script->doc_gen++;
                SDL_UnlockMutex(ctx->lock);
            } else {
                free(hdr_rep);
            }
            if (out_buf) snprintf(out_buf, out_len, "SID error: %s", err);
            return true;
        }

        SDL_LockMutex(ctx->lock);
        script_stop_demo(ctx->script, ctx->rack);
        script_init(ctx->script);
        rack_set_single(ctx->rack, CHIP_SID, CH_ROUTE_MONO);
        ctx->script->sid_raw = raw_bytes;
        ctx->script->sid_raw_len = raw_len;
        ctx->script->sid_stats = stats;
        ctx->script->sid_header_report = hdr_rep;
        snprintf(ctx->script->sid_warning, sizeof(ctx->script->sid_warning), "%s", hdr_warn);
        snprintf(ctx->script->filename, sizeof(ctx->script->filename), "%s", argv[1]);
        snprintf(ctx->script->title, sizeof(ctx->script->title), "%s", info.name[0] ? info.name : argv[1]);
        snprintf(ctx->script->sid_author, sizeof(ctx->script->sid_author), "%s", info.author);
        snprintf(ctx->script->sid_released, sizeof(ctx->script->sid_released), "%s", info.released);
        ctx->script->sid_songs = info.songs > 0 ? info.songs : 1;
        int cur_s = (song > 0) ? (int)song : (info.start_song > 0 ? info.start_song : 1);
        if (cur_s > ctx->script->sid_songs) cur_s = 1;
        ctx->script->sid_current_song = cur_s;
        ctx->script->sid_is_ntsc = info.is_ntsc;
        bool ok = script_parse_text(ctx->script, ctx->rack, rslab_txt, err, sizeof(err));
        if (ok) {
            ctx->script->script_text = rslab_txt;
            ctx->script->doc_gen++;
            ctx->script->loaded = true;
            ctx->script->running = (ctx->script->num_blocks > 0);
            script_reset_playback(ctx->script);
        } else {
            free(rslab_txt);
        }
        int nblk = ctx->script->num_blocks;
        SDL_UnlockMutex(ctx->lock);

        if (ok) {
            if (out_buf) {
                double tot_s = info.fps > 0 ? (double)info.total_frames / info.fps : 0.0;
                snprintf(out_buf, out_len, "SID '%s' by %s (%d blks, %.1fs %s)",
                         info.name[0] ? info.name : argv[1],
                         info.author[0] ? info.author : "Unknown",
                         nblk, tot_s, info.loop_method[0] ? info.loop_method : "");
            }
        } else {
            if (out_buf) snprintf(out_buf, out_len, "Converted parse error: %s", err);
        }
        return true;
    }

    if (strcmp(cmd, "savesid") == 0) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: savesid <out.sid> [title] [author]");
            return true;
        }
        const char *title = (argc >= 3) ? argv[2] : "Retro Sound Lab Tune";
        const char *author = (argc >= 4) ? argv[3] : "Retro Sound Lab";
        char err[160] = {0}, warn[256] = {0};
        uint8_t *bytes = NULL;
        size_t len = 0;
        SDL_LockMutex(ctx->lock);
        bool ok = sidfile_build_from_script(ctx->script, title, author, &bytes, &len, NULL,
                                            warn, sizeof(warn), err, sizeof(err));
        SDL_UnlockMutex(ctx->lock);
        if (ok) {
            FILE *f = fopen(argv[1], "wb");
            if (!f) {
                free(bytes);
                if (out_buf) snprintf(out_buf, out_len, "Export error: Cannot write '%s'", argv[1]);
                return true;
            }
            fwrite(bytes, 1, len, f);
            fclose(f);
            free(bytes);
            if (out_buf) {
                if (warn[0]) {
                    snprintf(out_buf, out_len, "Exported PSID v2 to '%s' | WARNING: %s", argv[1], warn);
                } else {
                    snprintf(out_buf, out_len, "Exported PSID v2 to '%s'", argv[1]);
                }
            }
        } else {
            if (out_buf) snprintf(out_buf, out_len, "Export error: %s", err);
        }
        return true;
    }

    if (strcmp(cmd, "save") == 0) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: save <out.rslab>");
            return true;
        }
        char err[160] = {0};
        SDL_LockMutex(ctx->lock);
        bool ok = script_save_rslab(ctx->script, ctx->rack, argv[1], err, sizeof(err));
        SDL_UnlockMutex(ctx->lock);
        if (ok) {
            if (out_buf) snprintf(out_buf, out_len, "Saved .rslab to '%s'", argv[1]);
        } else {
            if (out_buf) snprintf(out_buf, out_len, "Save error: %s", err);
        }
        return true;
    }

    if (strcmp(cmd, "savewav") == 0) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: savewav <out.wav>");
            return true;
        }
        char err[160] = {0};
        SDL_LockMutex(ctx->lock);
        bool ok = sidfile_export_wav(ctx->script, ctx->rack, argv[1], err, sizeof(err));
        SDL_UnlockMutex(ctx->lock);
        if (ok) {
            if (out_buf) snprintf(out_buf, out_len, "Exported WAV to '%s'", argv[1]);
        } else {
            if (out_buf) snprintf(out_buf, out_len, "WAV export error: %s", err);
        }
        return true;
    }

    bool is_sid2c = (strcmp(cmd, "sid2rslabc") == 0);
    if (strcmp(cmd, "sid2rslab") == 0 || is_sid2c) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: %s <in.sid> <out.rslab> [song] [secs]",
                                  is_sid2c ? "sid2rslabc" : "sid2rslab");
            return true;
        }
        long song = 0, secs = 0;
        if (argc >= 4) parse_num(argv[3], &song);
        if (argc >= 5) parse_num(argv[4], &secs);
        char *rslab_txt = NULL;
        SidFileInfo info;
        char err[160] = {0};
        bool ok_conv = is_sid2c
            ? sidfile_import_cycles_to_rslab(argv[1], (int)song, (int)secs, &rslab_txt, &info, NULL, err, sizeof(err))
            : sidfile_import_auto_to_rslab(argv[1], (int)song, (int)secs, &rslab_txt, &info, NULL, err, sizeof(err));
        if (!ok_conv) {
            if (out_buf) snprintf(out_buf, out_len, "SID error: %s", err);
            return true;
        }
        FILE *f = fopen(argv[2], "wb");
        if (!f) {
            free(rslab_txt);
            if (out_buf) snprintf(out_buf, out_len, "Cannot write '%s'", argv[2]);
            return true;
        }
        fwrite(rslab_txt, 1, strlen(rslab_txt), f);
        fclose(f);
        free(rslab_txt);
        if (out_buf) snprintf(out_buf, out_len, "Converted '%s' -> '%s'", argv[1], argv[2]);
        return true;
    }

    if (strcmp(cmd, "loadvgm") == 0 ||
        (strcmp(cmd, "load") == 0 && argc >= 2 && strlen(argv[1]) > 4 &&
         (strcasecmp(argv[1] + strlen(argv[1]) - 4, ".vgz") == 0 ||
          strcasecmp(argv[1] + strlen(argv[1]) - 4, ".vgm") == 0))) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: loadvgm <file.vgz|.vgm> [secs]");
            return true;
        }
        long secs = 0;
        if (argc >= 3) parse_num(argv[2], &secs);

        char *rslab_txt = NULL;
        char title[128] = {0}, err[160] = {0};
        if (!vgmfile_import_to_rslab(argv[1], (int)secs, &rslab_txt, title, sizeof(title), err, sizeof(err))) {
            if (out_buf) snprintf(out_buf, out_len, "VGM import failed: %s", err);
            return true;
        }

        SDL_LockMutex(ctx->lock);
        if (ctx->rack->chips[0].type == CHIP_SID) sid_demo_stop(&ctx->rack->chips[0].sid);
        rack_reset(ctx->rack);
        script_init(ctx->script);
        bool ok = script_parse_text(ctx->script, ctx->rack, rslab_txt, err, sizeof(err));
        if (ok) {
            ctx->script->script_text = rslab_txt;
            ctx->script->doc_gen++;
            ctx->script->loaded = true;
            ctx->script->running = (ctx->script->num_blocks > 0);
            snprintf(ctx->script->filename, sizeof(ctx->script->filename), "%s", argv[1]);
            snprintf(ctx->script->title, sizeof(ctx->script->title), "%s", title[0] ? title : argv[1]);
            script_reset_playback(ctx->script);
        } else {
            free(rslab_txt);
        }
        int nblk = ctx->script->num_blocks;
        SDL_UnlockMutex(ctx->lock);

        if (ok) {
            if (out_buf) snprintf(out_buf, out_len, "Imported VGM '%s' (%d events)", title[0] ? title : argv[1], nblk);
        } else {
            if (out_buf) snprintf(out_buf, out_len, "VGM script error: %s", err);
        }
        return true;
    }

    if (strcmp(cmd, "vgm2rslab") == 0) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: vgm2rslab <in.vgz|.vgm> <out.rslab> [secs]");
            return true;
        }
        long secs = 0;
        if (argc >= 4) parse_num(argv[3], &secs);
        char *rslab_txt = NULL;
        char title[128] = {0}, err[160] = {0};
        if (!vgmfile_import_to_rslab(argv[1], (int)secs, &rslab_txt, title, sizeof(title), err, sizeof(err))) {
            if (out_buf) snprintf(out_buf, out_len, "VGM import failed: %s", err);
            return true;
        }
        FILE *f = fopen(argv[2], "wb");
        if (!f) {
            free(rslab_txt);
            if (out_buf) snprintf(out_buf, out_len, "Cannot write '%s'", argv[2]);
            return true;
        }
        fwrite(rslab_txt, 1, strlen(rslab_txt), f);
        fclose(f);
        free(rslab_txt);
        if (out_buf) snprintf(out_buf, out_len, "Converted '%s' -> '%s'", argv[1], argv[2]);
        return true;
    }

    if (strcmp(cmd, "load") == 0) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: load <file.rslab|.sid>");
            return true;
        }
        char err[160] = {0}, warn[256] = {0};
        SDL_LockMutex(ctx->lock);
        if (ctx->rack->chips[0].type == CHIP_SID) sid_demo_stop(&ctx->rack->chips[0].sid);
        bool ok = script_load_file(ctx->script, ctx->rack, argv[1], err, sizeof(err));
        if (ok) {
            sidfile_attach_generated_sid(ctx->script, warn, sizeof(warn));
        }
        int nblk = ctx->script->num_blocks;
        double bpm = ctx->script->bpm;
        SDL_UnlockMutex(ctx->lock);
        if (ok) {
            if (out_buf) {
                if (warn[0]) {
                    snprintf(out_buf, out_len, "Loaded '%s' (%d blocks, %.0f BPM) | WARNING: %s", argv[1], nblk, bpm, warn);
                } else {
                    snprintf(out_buf, out_len, "Loaded '%s' (%d timed blocks, %.0f BPM)", argv[1], nblk, bpm);
                }
            }
        } else {
            if (out_buf) snprintf(out_buf, out_len, "Script error: %s", err);
        }
        return true;
    }

    if (strcmp(cmd, "run") == 0) {
        SDL_LockMutex(ctx->lock);
        if (!ctx->script->loaded) {
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "No script loaded. Use 'load <file.sidc>'.");
            return true;
        }
        if (ctx->rack->chips[0].type == CHIP_SID) sid_demo_stop(&ctx->rack->chips[0].sid);
        script_reset_playback(ctx->script);
        ctx->script->running = true;
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Script running.");
        return true;
    }

    if (strcmp(cmd, "stop") == 0) {
        SDL_LockMutex(ctx->lock);
        if (ctx->rack->chips[0].type == CHIP_SID) sid_demo_stop(&ctx->rack->chips[0].sid);
        ctx->script->running = false;
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Stopped script & demo.");
        return true;
    }

    if (strcmp(cmd, "fields") == 0) {
        if (out_buf) snprintf(out_buf, out_len,
                              "Fields: chip, vol, stereo, bpm, clock_hz, vN.{freq,pw,wave,ctrl,gate,attack,decay,sustain,release,pan}, filter.{mode,cutoff,res,route}");
        return true;
    }

    if (strcmp(cmd, "reset") == 0) {
        SDL_LockMutex(ctx->lock);
        ctx->script->running = false;
        rack_reset(ctx->rack);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Sound rack reset.");
        return true;
    }

    if (out_buf) snprintf(out_buf, out_len, "Unknown command '%s'. Type 'help'.", cmd);
    return true;
}
