#include "sidfile.h"
#include "cpu6502.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <stdarg.h>

static uint16_t be16(const uint8_t *p) {
    return (uint16_t)(((uint16_t)p[0] << 8) | p[1]);
}

static void put_be16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v >> 8);
    p[1] = (uint8_t)(v & 0xFF);
}

static void put_be32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v >> 24);
    p[1] = (uint8_t)((v >> 16) & 0xFF);
    p[2] = (uint8_t)((v >> 8) & 0xFF);
    p[3] = (uint8_t)(v & 0xFF);
}

/* Dynamic string builder */
typedef struct {
    char  *data;
    size_t len;
    size_t cap;
} StrBuf;

static void sb_appendf(StrBuf *sb, const char *fmt, ...) {
    va_list ap;
    va_start(ap, fmt);
    char tmp[512];
    int n = vsnprintf(tmp, sizeof(tmp), fmt, ap);
    va_end(ap);
    if (n <= 0) return;
    if (sb->len + (size_t)n + 1 > sb->cap) {
        size_t ncap = sb->cap ? sb->cap * 2 : 8192;
        while (ncap < sb->len + (size_t)n + 1) ncap *= 2;
        char *nd = (char *)realloc(sb->data, ncap);
        if (!nd) return;
        sb->data = nd;
        sb->cap = ncap;
    }
    memcpy(sb->data + sb->len, tmp, (size_t)n);
    sb->len += (size_t)n;
    sb->data[sb->len] = '\0';
}

/* Capture state during 6502 execution */
typedef struct {
    uint16_t second_sid;
    uint8_t  sid_regs[2][25];
    bool     dirty[2][25];
} CaptureCtx;

static void capture_hook(void *userdata, uint16_t addr, uint8_t val) {
    CaptureCtx *ctx = (CaptureCtx *)userdata;
    if (ctx->second_sid != 0 && addr >= ctx->second_sid && addr <= (uint16_t)(ctx->second_sid + 0x1F)) {
        int r = addr - ctx->second_sid;
        if (r < 25) {
            ctx->sid_regs[1][r] = val;
            ctx->dirty[1][r] = true;
        }
    } else if (addr >= 0xD400 && addr <= 0xD7FF) {
        /* On C64, $D400-$D7FF mirrors $D400-$D41F every 32 bytes */
        int r = addr & 0x1F;
        if (r < 25) {
            ctx->sid_regs[0][r] = val;
            ctx->dirty[0][r] = true;
        }
    }
}

static void emit_reg_assigns(StrBuf *sb, int chip_idx, const uint8_t regs[25], bool dirty[25]) {
    int v_base = chip_idx * 3;
    for (int v = 0; v < 3; v++) {
        int b = v * 7;
        int vn = v_base + v + 1;
        if (dirty[b + 0]) sb_appendf(sb, " v%d.freq_lo = $%02X;", vn, regs[b + 0]);
        if (dirty[b + 1]) sb_appendf(sb, " v%d.freq_hi = $%02X;", vn, regs[b + 1]);
        if (dirty[b + 2]) sb_appendf(sb, " v%d.pw_lo = $%02X;", vn, regs[b + 2]);
        if (dirty[b + 3]) sb_appendf(sb, " v%d.pw_hi = $%02X;", vn, regs[b + 3] & 0x0F);
        if (dirty[b + 4]) sb_appendf(sb, " v%d.ctrl = $%02X;", vn, regs[b + 4]);
        if (dirty[b + 5]) {
            sb_appendf(sb, " v%d.attack = %d; v%d.decay = %d;",
                       vn, (regs[b + 5] >> 4) & 0x0F, vn, regs[b + 5] & 0x0F);
        }
        if (dirty[b + 6]) {
            sb_appendf(sb, " v%d.sustain = %d; v%d.release = %d;",
                       vn, (regs[b + 6] >> 4) & 0x0F, vn, regs[b + 6] & 0x0F);
        }
    }
    if (chip_idx == 0) {
        if (dirty[0x15] || dirty[0x16]) {
            uint16_t fc = ((uint16_t)regs[0x16] << 3) | (regs[0x15] & 0x07);
            sb_appendf(sb, " filter.cutoff = %u;", fc);
        }
        if (dirty[0x17]) {
            sb_appendf(sb, " filter.res = %d; filter.route = %d;",
                       (regs[0x17] >> 4) & 0x0F, regs[0x17] & 0x07);
        }
        if (dirty[0x18]) {
            sb_appendf(sb, " filter.mode = %d; vol = %d;",
                       (regs[0x18] >> 4) & 0x07, regs[0x18] & 0x0F);
        }
    }
    for (int i = 0; i < 25; i++) dirty[i] = false;
}

bool sidfile_import_to_rslab(
    const char *path,
    int song_num,
    int seconds,
    char **out_rslab,
    SidFileInfo *out_info,
    char *err_buf,
    int err_len
) {
    *out_rslab = NULL;
    FILE *f = fopen(path, "rb");
    if (!f) {
        snprintf(err_buf, err_len, "Cannot open '%s'", path);
        return false;
    }
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz < 0x76 || sz > 262144) {
        fclose(f);
        snprintf(err_buf, err_len, "Invalid .sid file size (%ld bytes)", sz);
        return false;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        snprintf(err_buf, err_len, "Out of memory");
        return false;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        snprintf(err_buf, err_len, "Read error");
        return false;
    }
    fclose(f);

    if (memcmp(buf, "PSID", 4) != 0 && memcmp(buf, "RSID", 4) != 0) {
        free(buf);
        snprintf(err_buf, err_len, "Not a PSID/RSID file");
        return false;
    }

    SidFileInfo info;
    memset(&info, 0, sizeof(info));
    memcpy(info.magic, buf, 4);
    info.version = be16(buf + 0x04);
    uint16_t data_off = be16(buf + 0x06);
    uint16_t load_addr = be16(buf + 0x08);
    uint16_t init_addr = be16(buf + 0x0A);
    uint16_t play_addr = be16(buf + 0x0C);
    info.songs = be16(buf + 0x0E);
    info.start_song = be16(buf + 0x10);

    memcpy(info.name, buf + 0x16, 32);
    memcpy(info.author, buf + 0x36, 32);
    memcpy(info.released, buf + 0x56, 32);

    if (info.version >= 2 && data_off >= 0x7C) {
        uint16_t flags = be16(buf + 0x76);
        info.is_ntsc = ((flags >> 2) & 0x03) == 2;
        uint8_t s2 = buf[0x7A];
        if ((s2 >= 0x42 && s2 <= 0x7E) || (s2 >= 0xE0 && s2 <= 0xFE)) {
            info.second_sid_addr = (uint16_t)(0xD000 | ((uint16_t)s2 << 4));
        }
    }

    if (data_off >= sz) {
        free(buf);
        snprintf(err_buf, err_len, "Corrupt .sid dataOffset");
        return false;
    }

    const uint8_t *payload = buf + data_off;
    size_t plen = (size_t)sz - data_off;
    if (load_addr == 0) {
        if (plen < 2) {
            free(buf);
            snprintf(err_buf, err_len, "Truncated .sid payload");
            return false;
        }
        load_addr = (uint16_t)payload[0] | ((uint16_t)payload[1] << 8);
        payload += 2;
        plen -= 2;
    }
    if (init_addr == 0) init_addr = load_addr;

    CaptureCtx cap;
    memset(&cap, 0, sizeof(cap));
    cap.second_sid = info.second_sid_addr;

    Cpu6502 cpu;
    cpu6502_init(&cpu, capture_hook, &cap);
    if ((size_t)load_addr + plen > 65536) {
        plen = 65536 - load_addr;
    }
    memcpy(cpu.mem + load_addr, payload, plen);
    free(buf);

    int song = (song_num > 0) ? song_num : (info.start_song > 0 ? info.start_song : 1);
    if (song > info.songs && info.songs > 0) song = 1;

    cpu.a = (uint8_t)(song - 1);
    cpu6502_jsr(&cpu, init_addr, 500000);

    int dur_sec = (seconds > 0) ? seconds : 60;
    int fps = info.is_ntsc ? 60 : 50;
    double ms_per_frame = 1000.0 / (double)fps;
    int total_frames = dur_sec * fps;
    if (total_frames > 3800) total_frames = 3800; /* Stay well under SCRIPT_MAX_BLOCKS */

    StrBuf sb = {0};
    sb_appendf(&sb, "// Converted from HVSC %s v%u\n", info.magic, info.version);
    sb_appendf(&sb, "// Title:    %s\n", info.name);
    sb_appendf(&sb, "// Author:   %s\n", info.author);
    sb_appendf(&sb, "// Released: %s\n\n", info.released);

    if (info.second_sid_addr != 0) {
        sb_appendf(&sb, "chip[0] = SID, LEFT;\nchip[1] = SID, RIGHT;\n");
    } else {
        sb_appendf(&sb, "chip = SID;\n");
    }
    sb_appendf(&sb, "stereo = STEREO_ON;\n");
    sb_appendf(&sb, "loop_milli = %d;\n\n", (int)(total_frames * ms_per_frame));

    /* Emit initial writes from init routine */
    bool any_init = false;
    for (int i = 0; i < 25; i++) {
        if (cap.dirty[0][i] || cap.dirty[1][i]) any_init = true;
    }
    if (any_init) {
        sb_appendf(&sb, "milli(0) {");
        emit_reg_assigns(&sb, 0, cap.sid_regs[0], cap.dirty[0]);
        if (info.second_sid_addr != 0) emit_reg_assigns(&sb, 1, cap.sid_regs[1], cap.dirty[1]);
        sb_appendf(&sb, " }\n");
    }

    for (int fr = 0; fr < total_frames; fr++) {
        if (play_addr != 0) {
            cpu6502_jsr(&cpu, play_addr, 100000);
        }
        bool any = false;
        for (int i = 0; i < 25; i++) {
            if (cap.dirty[0][i] || cap.dirty[1][i]) { any = true; break; }
        }
        if (any) {
            int ms = (int)((fr + 1) * ms_per_frame + 0.5);
            sb_appendf(&sb, "milli(%d) {", ms);
            emit_reg_assigns(&sb, 0, cap.sid_regs[0], cap.dirty[0]);
            if (info.second_sid_addr != 0) emit_reg_assigns(&sb, 1, cap.sid_regs[1], cap.dirty[1]);
            sb_appendf(&sb, " }\n");
        }
    }

    if (out_info) *out_info = info;
    *out_rslab = sb.data;
    return sb.data != NULL;
}

/* ---- Export .rslab -> PSID v2 .sid ---- */
bool sidfile_export_from_script(
    const SidScript *sc,
    const char *out_path,
    const char *title,
    const char *author,
    char *err_buf,
    int err_len
) {
    if (!sc || (!sc->loaded && sc->num_blocks == 0)) {
        snprintf(err_buf, err_len, "No script loaded to export");
        return false;
    }

    /* Simulate script on a temporary SID rack at 50 Hz PAL (20ms/frame) */
    SoundRack sim;
    rack_init(&sim, 44100.0);
    SidScript sc_copy = *sc;
    script_reset_playback(&sc_copy);
    sc_copy.running = true;

    double bpm = sc_copy.bpm > 0.0 ? sc_copy.bpm : 120.0;
    double loop_sec = 0.0;
    if (sc_copy.loop_beats > 0.0) loop_sec += sc_copy.loop_beats * (60.0 / bpm);
    if (sc_copy.loop_milli > 0.0) loop_sec += sc_copy.loop_milli / 1000.0;
    if (loop_sec <= 0.0) loop_sec = 16.0;
    if (loop_sec > 60.0) loop_sec = 60.0;

    int total_frames = (int)(loop_sec * 50.0 + 0.5);
    if (total_frames < 1) total_frames = 1;

    /* 6502 driver at $1000, data at $1080 (max ~48KB) */
    uint8_t *events = (uint8_t *)malloc(49152);
    if (!events) {
        snprintf(err_buf, err_len, "Out of memory");
        return false;
    }
    size_t ev_len = 0;

    uint8_t prev_regs[25];
    memcpy(prev_regs, sim.chips[0].sid.regs, 25);

    int last_ev_frame = 0;
    for (int fr = 0; fr < total_frames; fr++) {
        script_tick(&sc_copy, &sim, 0.02); /* 20 ms = 1 PAL frame */
        const uint8_t *cur = sim.chips[0].sid.regs;
        for (int r = 0; r < 25; r++) {
            if (cur[r] != prev_regs[r]) {
                int delta = fr - last_ev_frame;
                while (delta > 254 && ev_len + 3 < 49000) {
                    events[ev_len++] = 254;
                    events[ev_len++] = 0x1E; /* harmless dummy reg */
                    events[ev_len++] = 0;
                    delta -= 254;
                }
                if (ev_len + 3 < 49000) {
                    events[ev_len++] = (uint8_t)delta;
                    events[ev_len++] = (uint8_t)r;
                    events[ev_len++] = cur[r];
                }
                last_ev_frame = fr;
                prev_regs[r] = cur[r];
            }
        }
    }
    /* End/Loop marker */
    events[ev_len++] = 0xFF;
    events[ev_len++] = 0x00;
    events[ev_len++] = 0x00;

    /* Assemble 6502 driver at $1000 (init=$1000, play=$1010, data=$1080) */
    uint8_t driver[128];
    memset(driver, 0xEA, sizeof(driver));
    /* $1000 init: LDA #$80; STA $FB; LDA #$10; STA $FC; LDA #$00; STA $FD; STA $FE; RTS */
    static const uint8_t init_code[] = {
        0xA9, 0x80, 0x85, 0xFB,
        0xA9, 0x10, 0x85, 0xFC,
        0xA9, 0x00, 0x85, 0xFD,
        0x85, 0xFE, 0x60
    };
    memcpy(driver, init_code, sizeof(init_code));

    /*
     * $1010 play:
     *   $1010: A5 FD    LDA $FD (wait_cnt)
     *   $1012: F0 03    BEQ $1017
     *   $1014: C6 FD    DEC $FD
     *   $1016: 60       RTS
     * loop ($1017):
     *   $1017: A0 00    LDY #$00
     *   $1019: B1 FB    LDA ($FB),Y
     *   $101B: C9 FF    CMP #$FF
     *   $101D: D0 03    BNE $1022
     *   $101F: 4C 00 10 JMP $1000
     *   $1022: A6 FE    LDX $FE (state)
     *   $1024: D0 0B    BNE $1031 (do_write)
     *   $1026: C9 00    CMP #$00
     *   $1028: F0 07    BEQ $1031 (do_write)
     *   $102A: 85 FD    STA $FD
     *   $102C: C6 FD    DEC $FD
     *   $102E: E6 FE    INC $FE
     *   $1030: 60       RTS
     * do_write ($1031):
     *   $1031: A9 00    LDA #$00
     *   $1033: 85 FE    STA $FE
     *   $1035: C8       INY
     *   $1036: B1 FB    LDA ($FB),Y
     *   $1038: AA       TAX
     *   $1039: C8       INY
     *   $103A: B1 FB    LDA ($FB),Y
     *   $103C: 9D 00 D4 STA $D400,X
     *   $103F: 18       CLC
     *   $1040: A5 FB    LDA $FB
     *   $1042: 69 03    ADC #$03
     *   $1044: 85 FB    STA $FB
     *   $1046: 90 02    BCC $104A
     *   $1048: E6 FC    INC $FC
     *   $104A: 4C 17 10 JMP $1017
     */
    static const uint8_t play_code[] = {
        0xA5, 0xFD, 0xF0, 0x03, 0xC6, 0xFD, 0x60,
        0xA0, 0x00, 0xB1, 0xFB, 0xC9, 0xFF, 0xD0, 0x03, 0x4C, 0x00, 0x10,
        0xA6, 0xFE, 0xD0, 0x0B, 0xC9, 0x00, 0xF0, 0x07,
        0x85, 0xFD, 0xC6, 0xFD, 0xE6, 0xFE, 0x60,
        0xA9, 0x00, 0x85, 0xFE, 0xC8, 0xB1, 0xFB, 0xAA,
        0xC8, 0xB1, 0xFB, 0x9D, 0x00, 0xD4,
        0x18, 0xA5, 0xFB, 0x69, 0x03, 0x85, 0xFB, 0x90, 0x02, 0xE6, 0xFC,
        0x4C, 0x17, 0x10
    };
    memcpy(driver + 0x10, play_code, sizeof(play_code));

    /* 124-byte PSID v2 header */
    uint8_t hdr[0x7C];
    memset(hdr, 0, sizeof(hdr));
    memcpy(hdr, "PSID", 4);
    put_be16(hdr + 0x04, 2);      /* version 2 */
    put_be16(hdr + 0x06, 0x007C); /* dataOffset */
    put_be16(hdr + 0x08, 0x1000); /* loadAddress */
    put_be16(hdr + 0x0A, 0x1000); /* initAddress */
    put_be16(hdr + 0x0C, 0x1010); /* playAddress */
    put_be16(hdr + 0x0E, 1);      /* songs */
    put_be16(hdr + 0x10, 1);      /* startSong */
    put_be32(hdr + 0x12, 0);      /* speed: 50Hz PAL VBI */

    snprintf((char *)(hdr + 0x16), 32, "%s", (title && title[0]) ? title : "Retro Sound Lab Tune");
    snprintf((char *)(hdr + 0x36), 32, "%s", (author && author[0]) ? author : "Retro Sound Lab");
    snprintf((char *)(hdr + 0x56), 32, "2026 Retro Sound Lab");
    put_be16(hdr + 0x76, 0x0014); /* PAL + 6581 */

    FILE *f = fopen(out_path, "wb");
    if (!f) {
        free(events);
        snprintf(err_buf, err_len, "Cannot write '%s'", out_path);
        return false;
    }
    fwrite(hdr, 1, sizeof(hdr), f);
    fwrite(driver, 1, sizeof(driver), f);
    fwrite(events, 1, ev_len, f);
    fclose(f);
    free(events);
    return true;
}
