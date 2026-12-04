#include "cli.h"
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
    printf("\n=== RETRO SOUND LAB (Stereo SID+ $D400-$D420) ===\n");
    printf("Commands (accepts $HEX, 0xHEX, or decimal):\n");
    printf("  poke <addr> <val>          Write register ($D400-$D420, 54272-54304, or 0-32)\n");
    printf("  peek <addr>                Read register value\n");
    printf("  dump                       Print full register map & voice status\n");
    printf("  note <v:1-3> <C4|A#3|off>  Set voice note & gate ON (or 'off' for gate OFF)\n");
    printf("  wave <v:1-3> <tri|saw|pulse|noise|off> [pw 0-4095]\n");
    printf("  adsr <v:1-3> <A> <D> <S> <R>  Set 4-bit ADSR (each 0-15)\n");
    printf("  filter <lp|bp|hp|off> <cutoff 0-2047> <res 0-15> [route 0-7]\n");
    printf("  vol <0-15>                 Set master volume\n");
    printf("  stereo <on|off>            Toggle stereo mode ($D420 bit 0)\n");
    printf("  pan <v:1-3> <0-255|L|C|R>  Set voice stereo pan ($D41D-$D41F)\n");
    printf("  preset <list|0..6|name>    Load a sound preset\n");
    printf("  demo <play|stop>           Play/stop built-in chiptune demo\n");
    printf("  load <file.sidc>           Load & run a Verilog/C-style SID script\n");
    printf("  run / stop                 Start or stop loaded SID script\n");
    printf("  fields                     List all bitfield names & symbolic values\n");
    printf("  reset                      Reset chip\n");
    printf("  help                       Show this help\n");
    printf("  quit / exit                Exit program\n");
    printf("Examples:\n");
    printf("  poke $D418 $0F             (Max volume)\n");
    printf("  vol = MAX_VOLUME; v1.wave = SAW; v1.freq = A4; v1.gate = ON;\n");
    printf("  beat(4): v1.gate = OFF;\n\n");
    fflush(stdout);
}

static void print_dump(const SidChip *sid) {
    printf("\n--- SID+ REGISTER DUMP ($D400-$D420) ---\n");
    for (int i = 0; i < SID_NUM_REGS; i++) {
        if (i % 7 == 0 && i < 21) {
            printf("V%d: ", (i / 7) + 1);
        } else if (i == 21) {
            printf("FLT:");
        } else if (i == 25) {
            printf("RO: ");
        } else if (i == 29) {
            printf("STR:");
        }
        printf(" $%04X=%02X", SID_BASE_ADDR + i, sid_peek(sid, (uint16_t)(SID_BASE_ADDR + i)));
        if (i == 6 || i == 13 || i == 20 || i == 24 || i == 28 || i == 32) {
            printf("\n");
        }
    }
    printf("Stereo: %s | Vol: %d | Pans: V1=%d V2=%d V3=%d\n",
           sid_is_stereo(sid) ? "ON" : "OFF",
           sid->regs[0x18] & 0x0F,
           sid->regs[0x1D], sid->regs[0x1E], sid->regs[0x1F]);
    for (int v = 0; v < 3; v++) {
        char nbuf[16];
        double hz = sid_get_voice_freq_hz(sid, v);
        sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));
        uint8_t ctrl = sid->regs[v * 7 + 4];
        printf("  Voice %d: %7.2f Hz (%-3s) Ctrl=$%02X [%c%c%c%c %s] Pan=%3d\n",
               v + 1, hz, nbuf, ctrl,
               (ctrl & SID_CTRL_NOISE) ? 'N' : '-',
               (ctrl & SID_CTRL_PULSE) ? 'P' : '-',
               (ctrl & SID_CTRL_SAW)   ? 'S' : '-',
               (ctrl & SID_CTRL_TRI)   ? 'T' : '-',
               (ctrl & SID_CTRL_GATE)  ? "GATE" : "off ",
               sid->regs[0x1D + v]);
    }
    printf("----------------------------------------\n");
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

    /* Direct SID-C bitfield assignment or timed block (e.g. "vol = MAX_VOLUME;" or "beat(4): v1.gate = OFF;") */
    if (strchr(line, '=') != NULL ||
        strncasecmp(cmd, "beat", 4) == 0 ||
        strncasecmp(cmd, "milli", 5) == 0 ||
        strcmp(cmd, "every") == 0) {
        char err[160] = {0};
        SDL_LockMutex(ctx->lock);
        bool ok = script_parse_text(ctx->script, ctx->sid, line, err, sizeof(err));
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
        if (addr < 0 || (addr >= SID_NUM_REGS && (addr < SID_BASE_ADDR || addr >= SID_BASE_ADDR + SID_NUM_REGS))) {
            if (out_buf) snprintf(out_buf, out_len, "Address out of range ($D400-$D420 or 0-32).");
            return true;
        }
        uint16_t uaddr = (uint16_t)addr;
        uint8_t uval = (uint8_t)(val & 0xFF);
        SDL_LockMutex(ctx->lock);
        sid_poke(ctx->sid, uaddr, uval);
        SDL_UnlockMutex(ctx->lock);
        uint16_t norm = (uaddr < SID_NUM_REGS) ? (SID_BASE_ADDR + uaddr) : uaddr;
        if (out_buf) snprintf(out_buf, out_len, "POKE $%04X, $%02X (%d)", norm, uval, uval);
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
        uint8_t v = sid_peek(ctx->sid, (uint16_t)addr);
        SDL_UnlockMutex(ctx->lock);
        uint16_t norm = (addr < SID_NUM_REGS) ? (uint16_t)(SID_BASE_ADDR + addr) : (uint16_t)addr;
        if (out_buf) snprintf(out_buf, out_len, "PEEK $%04X = $%02X (%d)", norm, v, v);
        return true;
    }

    if (strcmp(cmd, "dump") == 0) {
        SDL_LockMutex(ctx->lock);
        print_dump(ctx->sid);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Register dump printed to terminal.");
        return true;
    }

    if (strcmp(cmd, "stereo") == 0) {
        if (argc < 2) {
            SDL_LockMutex(ctx->lock);
            bool st = sid_is_stereo(ctx->sid);
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Stereo is %s", st ? "ON" : "OFF");
            return true;
        }
        char arg[16];
        snprintf(arg, sizeof(arg), "%s", argv[1]);
        str_lower(arg);
        bool en = (strcmp(arg, "on") == 0 || strcmp(arg, "1") == 0 || strcmp(arg, "true") == 0);
        SDL_LockMutex(ctx->lock);
        sid_set_stereo(ctx->sid, en);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Stereo: %s ($D420=$%02X)", en ? "ON" : "OFF", en ? 1 : 0);
        return true;
    }

    if (strcmp(cmd, "pan") == 0) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: pan <voice 1-3> <0-255|L|C|R>");
            return true;
        }
        long v = 0;
        if (!parse_num(argv[1], &v) || v < 1 || v > 3) {
            if (out_buf) snprintf(out_buf, out_len, "Voice must be 1..3.");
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
            if (out_buf) snprintf(out_buf, out_len, "Pan must be 0..255 or L/C/R.");
            return true;
        }
        SDL_LockMutex(ctx->lock);
        sid_set_pan(ctx->sid, (int)v - 1, (uint8_t)p);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Voice %ld Pan = %ld ($D41%X=$%02X)", v, p, (unsigned)(0xC + v), (uint8_t)p);
        return true;
    }

    if (strcmp(cmd, "vol") == 0) {
        long vol = 0;
        if (argc < 2 || !parse_num(argv[1], &vol) || vol < 0 || vol > 15) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: vol <0-15>");
            return true;
        }
        SDL_LockMutex(ctx->lock);
        uint8_t r = (ctx->sid->regs[0x18] & 0xF0) | (uint8_t)vol;
        sid_poke(ctx->sid, 0x18, r);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Volume = %ld ($D418=$%02X)", vol, r);
        return true;
    }

    if (strcmp(cmd, "note") == 0) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: note <1-3> <C4|A#3|off>");
            return true;
        }
        long v = 0;
        if (!parse_num(argv[1], &v) || v < 1 || v > 3) {
            if (out_buf) snprintf(out_buf, out_len, "Voice must be 1..3.");
            return true;
        }
        int vi = (int)v - 1;
        uint16_t ctrl_addr = (uint16_t)(vi * 7 + 4);
        if (strcasecmp(argv[2], "off") == 0) {
            SDL_LockMutex(ctx->lock);
            sid_poke(ctx->sid, ctrl_addr, ctx->sid->regs[ctrl_addr] & ~SID_CTRL_GATE);
            SDL_UnlockMutex(ctx->lock);
            if (out_buf) snprintf(out_buf, out_len, "Voice %ld Gate OFF", v);
            return true;
        }
        double hz = sid_note_to_hz(argv[2]);
        if (hz <= 0.0) {
            if (out_buf) snprintf(out_buf, out_len, "Invalid note '%s' (try C4, F#3, Bb2).", argv[2]);
            return true;
        }
        SDL_LockMutex(ctx->lock);
        sid_set_voice_freq_hz(ctx->sid, vi, hz);
        uint8_t ctrl = ctx->sid->regs[ctrl_addr];
        if ((ctrl & 0xF0) == 0) ctrl |= SID_CTRL_PULSE;
        sid_poke(ctx->sid, ctrl_addr, ctrl | SID_CTRL_GATE);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Voice %ld -> %s (%.1f Hz) Gate ON", v, argv[2], hz);
        return true;
    }

    if (strcmp(cmd, "wave") == 0) {
        if (argc < 3) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: wave <1-3> <tri|saw|pulse|noise|off> [pw]");
            return true;
        }
        long v = 0;
        if (!parse_num(argv[1], &v) || v < 1 || v > 3) {
            if (out_buf) snprintf(out_buf, out_len, "Voice must be 1..3.");
            return true;
        }
        int vi = (int)v - 1;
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
            if (out_buf) snprintf(out_buf, out_len, "Unknown wave '%s'.", w);
            return true;
        }
        SDL_LockMutex(ctx->lock);
        int b = vi * 7;
        uint8_t ctrl = (ctx->sid->regs[b + 4] & 0x0F) | wbit;
        sid_poke(ctx->sid, (uint16_t)(b + 4), ctrl);
        if (argc >= 4) {
            long pw = 2048;
            if (parse_num(argv[3], &pw)) {
                if (pw < 0) pw = 0; if (pw > 4095) pw = 4095;
                sid_poke(ctx->sid, (uint16_t)(b + 2), (uint8_t)(pw & 0xFF));
                sid_poke(ctx->sid, (uint16_t)(b + 3), (uint8_t)((pw >> 8) & 0x0F));
            }
        }
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Voice %ld Wave = %s (Ctrl=$%02X)", v, w, ctrl);
        return true;
    }

    if (strcmp(cmd, "adsr") == 0) {
        if (argc < 6) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: adsr <1-3> <A 0-15> <D 0-15> <S 0-15> <R 0-15>");
            return true;
        }
        long v, a, d, s, r;
        if (!parse_num(argv[1], &v) || v < 1 || v > 3 ||
            !parse_num(argv[2], &a) || !parse_num(argv[3], &d) ||
            !parse_num(argv[4], &s) || !parse_num(argv[5], &r)) {
            if (out_buf) snprintf(out_buf, out_len, "Invalid ADSR arguments.");
            return true;
        }
        uint8_t ad = (uint8_t)(((a & 0xF) << 4) | (d & 0xF));
        uint8_t sr = (uint8_t)(((s & 0xF) << 4) | (r & 0xF));
        int b = ((int)v - 1) * 7;
        SDL_LockMutex(ctx->lock);
        sid_poke(ctx->sid, (uint16_t)(b + 5), ad);
        sid_poke(ctx->sid, (uint16_t)(b + 6), sr);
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
        sid_poke(ctx->sid, 0x15, (uint8_t)(fc & 0x07));
        sid_poke(ctx->sid, 0x16, (uint8_t)((fc >> 3) & 0xFF));
        sid_poke(ctx->sid, 0x17, (uint8_t)(((res & 0x0F) << 4) | (route & 0x07)));
        uint8_t vol = ctx->sid->regs[0x18] & 0x0F;
        sid_poke(ctx->sid, 0x18, vol | mbit);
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
        sid_demo_stop(ctx->sid);
        sid_load_preset(ctx->sid, (SidPreset)idx);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Loaded preset: %s", sid_preset_name((SidPreset)idx));
        return true;
    }

    if (strcmp(cmd, "demo") == 0) {
        bool play = true;
        if (argc >= 2 && (strcasecmp(argv[1], "stop") == 0 || strcasecmp(argv[1], "off") == 0)) {
            play = false;
        } else if (argc < 2) {
            SDL_LockMutex(ctx->lock);
            play = !ctx->sid->demo_playing;
            SDL_UnlockMutex(ctx->lock);
        }
        SDL_LockMutex(ctx->lock);
        if (play) sid_demo_start(ctx->sid);
        else sid_demo_stop(ctx->sid);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Demo tune: %s", play ? "PLAYING" : "STOPPED");
        return true;
    }

    if (strcmp(cmd, "load") == 0) {
        if (argc < 2) {
            if (out_buf) snprintf(out_buf, out_len, "Usage: load <file.sidc>");
            return true;
        }
        char err[160] = {0};
        SDL_LockMutex(ctx->lock);
        sid_demo_stop(ctx->sid);
        bool ok = script_load_file(ctx->script, ctx->sid, argv[1], err, sizeof(err));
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
        sid_demo_stop(ctx->sid);
        script_reset_playback(ctx->script);
        ctx->script->running = true;
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Script running.");
        return true;
    }

    if (strcmp(cmd, "stop") == 0) {
        SDL_LockMutex(ctx->lock);
        sid_demo_stop(ctx->sid);
        ctx->script->running = false;
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "Stopped script & demo.");
        return true;
    }

    if (strcmp(cmd, "fields") == 0) {
        script_print_fields();
        if (out_buf) snprintf(out_buf, out_len, "Bitfields & symbolic values printed to terminal.");
        return true;
    }

    if (strcmp(cmd, "reset") == 0) {
        SDL_LockMutex(ctx->lock);
        ctx->script->running = false;
        sid_reset(ctx->sid);
        SDL_UnlockMutex(ctx->lock);
        if (out_buf) snprintf(out_buf, out_len, "SID+ chip reset.");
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
        struct timeval tv = {0, 100000}; /* 100ms */
        int sel = select(STDIN_FILENO + 1, &rfds, NULL, NULL, &tv);
        if (sel <= 0) continue;

        if (fgets(line, sizeof(line), stdin) == NULL) break;

        /* Strip trailing newline */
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
