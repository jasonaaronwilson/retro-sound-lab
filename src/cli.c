#include "cli.h"
#include "fileio.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <ctype.h>
#include <sys/select.h>
#include <unistd.h>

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
        argv[argc++] = p;
        while (*p && !isspace((unsigned char)*p) && *p != ',') p++;
        if (*p) *p++ = '\0';
    }
    return argc;
}

void cli_print_help(void) {
    printf("\n=== RETRO SOUND LAB (Multi-Chip Rack: SID / YM2612 / YM2608) ===\n");
    printf("Commands (accepts $HEX, 0xHEX, or decimal):\n");
    printf("  rack                       Show configured chips, routing & voice map\n");
    printf("  chip <sid|ym2612|ym2608> [n]  Switch rack to 1 or n chips\n");
    printf("  poke <addr> <val>          Write SID register ($D400-$D420, 54272-54304, or 0-32)\n");
    printf("  peek <addr>                Read SID register value\n");
    printf("  dump                       Print rack & register status\n");
    printf("  note <v:1-N> <C4|A#3|off>  Set voice note & gate ON (or 'off')\n");
    printf("  wave <v:1-N> <tri|saw|pulse|noise|off> [pw]\n");
    printf("  adsr <v:1-N> <A> <D> <S> <R>  Set 4-bit ADSR (each 0-15)\n");
    printf("  filter <lp|bp|hp|off> <cutoff 0-2047> <res 0-15> [route 0-7]\n");
    printf("  vol <0-15>                 Set master volume\n");
    printf("  stereo <on|off>            Toggle stereo mode\n");
    printf("  pan <v:1-N> <0-255|L|C|R>  Set voice stereo pan\n");
    printf("  preset <list|0..6|name>    Load a SID sound preset\n");
    printf("  demo <play|stop>           Play/stop built-in demo (SID/YM2612/YM2608)\n");
    printf("  load <file.rslab|.sid>     Load & run a .rslab script or HVSC .sid file\n");
    printf("  loadsid <file.sid> [song] [secs]   Import HVSC .sid into .rslab and play\n");
    printf("  loadsidc <file.sid> [song] [secs]  Import .sid as cycle(N) stream and play\n");
    printf("  savesid <file.sid> [title]         Export loaded script as PSID v2 .sid\n");
    printf("  sid2rslab <in.sid> <out.rslab> [song] [secs]   Convert .sid -> .rslab file\n");
    printf("  sid2rslabc <in.sid> <out.rslab> [song] [secs]  Convert .sid -> cycle(N) .rslab\n");
    printf("  run / stop                 Start or stop loaded script\n");
    printf("  fields                     List all bitfields, rack syntax & symbols\n");
    printf("  reset                      Reset all chips in rack\n");
    printf("  help / quit                Show help or exit\n");
    printf("Examples:\n");
    printf("  chips = 2 * SID;           (6 channels: V1-V3 Left, V4-V6 Right)\n");
    printf("  chip = YM2612;             (6 FM channels)\n");
    printf("  vol = MAX_VOLUME; v1.wave = SAW; v1.freq = A4; v1.gate = ON;\n\n");
    fflush(stdout);
}

static void print_rack(const SoundRack *rack) {
    printf("\n--- SOUND RACK (%d chip%s, %d total voices) ---\n",
           rack->num_chips, rack->num_chips == 1 ? "" : "s", rack_total_voices(rack));
    int voff = 1;
    for (int i = 0; i < rack->num_chips; i++) {
        const ChipSlot *s = &rack->chips[i];
        int nv = (s->type == CHIP_SID) ? 3 : ym_voice_count(&s->ym);
        printf("  Chip %d: %-6s | Route: %-5s | Voices: v%d..v%d\n",
               i, chip_type_name(s->type), chip_route_name(s->route), voff, voff + nv - 1);
        voff += nv;
    }
    printf("-----------------------------------------------\n");
    fflush(stdout);
}

static void print_dump(const SoundRack *rack) {
    print_rack(rack);
    for (int c = 0; c < rack->num_chips; c++) {
        if (rack->chips[c].type == CHIP_SID) {
            const SidChip *sid = &rack->chips[c].sid;
            printf("Chip %d (SID $D400-$D420):\n", c);
            for (int i = 0; i < SID_NUM_REGS; i++) {
                printf(" $%04X=%02X", SID_BASE_ADDR + i, sid_peek(sid, (uint16_t)(SID_BASE_ADDR + i)));
                if (i == 6 || i == 13 || i == 20 || i == 24 || i == 28 || i == 32) printf("\n");
            }
        }
    }
    int tv = rack_total_voices(rack);
    for (int v = 0; v < tv; v++) {
        char nbuf[16];
        double hz = rack_get_voice_freq_hz(rack, v);
        sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));
        printf("  v%-2d: %7.2f Hz (%-3s) %s\n",
               v + 1, hz, nbuf, rack_get_voice_gate(rack, v) ? "GATE" : "off ");
    }
    fflush(stdout);
}

bool cli_execute(CliContext *ctx, const char *line, char *out_buf, int out_len) {
    char copy[256];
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
        cli_print_help();
        if (out_buf) snprintf(out_buf, out_len, "Help printed to terminal.");
        return true;
    }

    /* Direct SID-C bitfield assignment, chip/rack config, or timed block */
    if (strchr(line, '=') != NULL ||
        strncasecmp(cmd, "beat", 4) == 0 ||
        strncasecmp(cmd, "milli", 5) == 0 ||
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

    if (strcmp(cmd, "rack") == 0) {
        SDL_LockMutex(ctx->lock);
        print_rack(ctx->rack);
        int nc = ctx->rack->num_chips;
        int tv = rack_total_voices(ctx->rack);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Rack: %d chip(s), %d voices (details in terminal).", nc, tv);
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

    if (strcmp(cmd, "dump") == 0) {
        SDL_LockMutex(ctx->lock);
        print_dump(ctx->rack);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Rack & register dump printed to terminal.");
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
            printf("Presets: 0=Init, 1=C64 Lead, 2=Fat Bass, 3=PWM Pad, 4=3-Voice Arp, 5=Sci-Fi, 6=Noise/Perc\n");
            fflush(stdout);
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
        long song = 0, secs = 60;
        if (argc >= 3) parse_num(argv[2], &song);
        if (argc >= 4) parse_num(argv[3], &secs);

        char *rslab_txt = NULL;
        SidFileInfo info;
        Cpu6502Stats *stats = (Cpu6502Stats *)calloc(1, sizeof(Cpu6502Stats));
        char err[160] = {0};
        bool imported = is_loadsidc
            ? sidfile_import_cycles_to_rslab(argv[1], (int)song, (int)secs, &rslab_txt, &info, stats, err, sizeof(err))
            : sidfile_import_auto_to_rslab(argv[1], (int)song, (int)secs, &rslab_txt, &info, stats, err, sizeof(err));
        if (!imported) {
            free(stats);
            if (out_buf) snprintf(out_buf, out_len, "SID error: %s", err);
            return true;
        }

        uint8_t *raw_bytes = NULL;
        size_t raw_len = 0;
        fileio_read_bytes(argv[1], &raw_bytes, &raw_len);

        SDL_LockMutex(ctx->lock);
        script_stop_demo(ctx->script, ctx->rack);
        script_init(ctx->script);
        ctx->script->sid_raw = raw_bytes;
        ctx->script->sid_raw_len = raw_len;
        ctx->script->sid_stats = stats;
        snprintf(ctx->script->filename, sizeof(ctx->script->filename), "%s", argv[1]);
        snprintf(ctx->script->title, sizeof(ctx->script->title), "%s", info.name[0] ? info.name : argv[1]);
        bool ok = script_parse_text(ctx->script, ctx->rack, rslab_txt, err, sizeof(err));
        if (ok) {
            ctx->script->loaded = true;
            ctx->script->running = (ctx->script->num_blocks > 0);
            script_reset_playback(ctx->script);
        }
        int nblk = ctx->script->num_blocks;
        SDL_UnlockMutex(ctx->lock);
        if (ok) {
            printf("\n%s\n", rslab_txt);
            fflush(stdout);
        }
        free(rslab_txt);

        if (ok) {
            if (out_buf) snprintf(out_buf, out_len, "SID '%s' by %s (%d frames -> .rslab)",
                                  info.name[0] ? info.name : argv[1],
                                  info.author[0] ? info.author : "Unknown", nblk);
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
        char err[160] = {0};
        SDL_LockMutex(ctx->lock);
        bool ok = sidfile_export_from_script(ctx->script, argv[1], title, author, err, sizeof(err));
        SDL_UnlockMutex(ctx->lock);
        if (ok) {
            if (out_buf) snprintf(out_buf, out_len, "Exported PSID v2 to '%s'", argv[1]);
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
        long song = 0, secs = 60;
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

    if (strcmp(cmd, "load") == 0) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: load <file.rslab|.sid>");
            return true;
        }
        char err[160] = {0};
        SDL_LockMutex(ctx->lock);
        if (ctx->rack->chips[0].type == CHIP_SID) sid_demo_stop(&ctx->rack->chips[0].sid);
        bool ok = script_load_file(ctx->script, ctx->rack, argv[1], err, sizeof(err));
        int nblk = ctx->script->num_blocks;
        double bpm = ctx->script->bpm;
        SDL_UnlockMutex(ctx->lock);
        if (ok) {
            if (out_buf) snprintf(out_buf, out_len, "Loaded '%s' (%d timed blocks, %.0f BPM)", argv[1], nblk, bpm);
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
        script_print_fields();
        if (out_buf) snprintf(out_buf, out_len, "Bitfields & rack syntax printed to terminal.");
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

int cli_thread_func(void *userdata) {
    CliContext *ctx = (CliContext *)userdata;
    char line[256];
    char reply[256];

    cli_print_help();
    printf("SID> ");
    fflush(stdout);

    for (;;) {
        SDL_LockMutex(ctx->lock);
        bool done = *ctx->quit_flag;
        SDL_UnlockMutex(ctx->lock);
        if (done) break;

        fd_set rfds;
        FD_ZERO(&rfds);
        FD_SET(STDIN_FILENO, &rfds);
        struct timeval tv = {0, 100000};
        int sel = select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv);
        if (sel <= 0) continue;

        if (fgets(line, sizeof(line), stdin) == NULL) break;

        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\n' || line[len - 1] == '\r')) {
            line[--len] = '\0';
        }
        if (len > 0) {
            bool cont = cli_execute(ctx, line, reply, sizeof(reply));
            if (reply[0]) {
                printf("%s\n", reply);
            }
            if (!cont) break;
        }
        printf("SID> ");
        fflush(stdout);
    }
    return 0;
}
