#include "fileio.h"
#include "cpu6502.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdarg.h>
#include <math.h>
#include <zlib.h>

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
    va_list ap, ap2;
    va_start(ap, fmt);
    va_copy(ap2, ap);
    int n = vsnprintf(NULL, 0, fmt, ap);
    va_end(ap);
    if (n <= 0) {
        va_end(ap2);
        return;
    }
    if (sb->len + (size_t)n + 1 > sb->cap) {
        size_t ncap = sb->cap ? sb->cap * 2 : 8192;
        while (ncap < sb->len + (size_t)n + 1) ncap *= 2;
        char *nd = (char *)realloc(sb->data, ncap);
        if (!nd) {
            va_end(ap2);
            return;
        }
        sb->data = nd;
        sb->cap = ncap;
    }
    vsnprintf(sb->data + sb->len, (size_t)n + 1, fmt, ap2);
    va_end(ap2);
    sb->len += (size_t)n;
}

/* Capture state during 6502 execution */
typedef struct {
    uint16_t second_sid;
    uint8_t  sid_regs[2][25];
    bool     dirty[2][25];
    bool     saw_gate_off[2][3];
    bool     retrig[2][3];
} CaptureCtx;

static void capture_hook(void *userdata, uint16_t addr, uint8_t val) {
    CaptureCtx *ctx = (CaptureCtx *)userdata;
    int chip = -1;
    int r = -1;
    if (ctx->second_sid != 0 && addr >= ctx->second_sid && addr <= (uint16_t)(ctx->second_sid + 0x1F)) {
        chip = 1;
        r = addr - ctx->second_sid;
    } else if (addr >= 0xD400 && addr <= 0xD7FF) {
        /* On C64, $D400-$D7FF mirrors $D400-$D41F every 32 bytes */
        chip = 0;
        r = addr & 0x1F;
    }
    if (chip >= 0 && r >= 0 && r < 25) {
        if (r == 4 || r == 11 || r == 18) {
            int v = r / 7;
            if (!(val & 0x01)) ctx->saw_gate_off[chip][v] = true;
            else if (ctx->saw_gate_off[chip][v]) ctx->retrig[chip][v] = true;
            if (val & 0x08) ctx->retrig[chip][v] = true; /* TEST bit */
        }
        ctx->sid_regs[chip][r] = val;
        ctx->dirty[chip][r] = true;
    }
}

/* Internal IR for a single timed frame */
typedef struct {
    int     ms;
    uint8_t regs[2][25];
    bool    dirty[2][25];
    bool    retrig[2][3];
} IrFrame;

static void capture_to_ir_frame(CaptureCtx *cap, IrFrame *fr, int ms) {
    fr->ms = ms;
    memcpy(fr->regs, cap->sid_regs, sizeof(fr->regs));
    memcpy(fr->dirty, cap->dirty, sizeof(fr->dirty));
    memcpy(fr->retrig, cap->retrig, sizeof(fr->retrig));
    memset(cap->dirty, 0, sizeof(cap->dirty));
    memset(cap->saw_gate_off, 0, sizeof(cap->saw_gate_off));
    memset(cap->retrig, 0, sizeof(cap->retrig));
}

/*
 * Pass 2 & 3: Dead-assignment elimination across consecutive frames + .rslab emit.
 * Returns number of non-empty frames emitted.
 */
static int emit_pruned_ir(StrBuf *sb, const IrFrame *frames, int num_frames, bool has_second_sid) {
    uint8_t prev_regs[2][25];
    bool    prev_valid[2][25];
    memset(prev_regs, 0, sizeof(prev_regs));
    memset(prev_valid, 0, sizeof(prev_valid));

    int emitted_frames = 0;
    int num_chips = has_second_sid ? 2 : 1;

    for (int f = 0; f < num_frames; f++) {
        const IrFrame *fr = &frames[f];
        StrBuf line = {0};

        for (int c = 0; c < num_chips; c++) {
            const uint8_t *regs = fr->regs[c];
            const bool *dirty = fr->dirty[c];
            int v_base = c * 3;

            for (int v = 0; v < 3; v++) {
                int b = v * 7;
                int vn = v_base + v + 1;

                if (dirty[b + 0] && (!prev_valid[c][b + 0] || regs[b + 0] != prev_regs[c][b + 0])) {
                    sb_appendf(&line, " v%d.freq_lo = $%02X;", vn, regs[b + 0]);
                    prev_regs[c][b + 0] = regs[b + 0]; prev_valid[c][b + 0] = true;
                }
                if (dirty[b + 1] && (!prev_valid[c][b + 1] || regs[b + 1] != prev_regs[c][b + 1])) {
                    sb_appendf(&line, " v%d.freq_hi = $%02X;", vn, regs[b + 1]);
                    prev_regs[c][b + 1] = regs[b + 1]; prev_valid[c][b + 1] = true;
                }
                if (dirty[b + 2] && (!prev_valid[c][b + 2] || regs[b + 2] != prev_regs[c][b + 2])) {
                    sb_appendf(&line, " v%d.pw_lo = $%02X;", vn, regs[b + 2]);
                    prev_regs[c][b + 2] = regs[b + 2]; prev_valid[c][b + 2] = true;
                }
                if (dirty[b + 3] && (!prev_valid[c][b + 3] || (regs[b + 3] & 0x0F) != (prev_regs[c][b + 3] & 0x0F))) {
                    sb_appendf(&line, " v%d.pw_hi = $%02X;", vn, regs[b + 3] & 0x0F);
                    prev_regs[c][b + 3] = regs[b + 3]; prev_valid[c][b + 3] = true;
                }
                if (dirty[b + 4] && (!prev_valid[c][b + 4] || regs[b + 4] != prev_regs[c][b + 4] || fr->retrig[c][v])) {
                    sb_appendf(&line, " v%d.ctrl = $%02X;", vn, regs[b + 4]);
                    prev_regs[c][b + 4] = regs[b + 4]; prev_valid[c][b + 4] = true;
                }
                if (dirty[b + 5]) {
                    uint8_t atk = (regs[b + 5] >> 4) & 0x0F;
                    uint8_t dec = regs[b + 5] & 0x0F;
                    if (!prev_valid[c][b + 5] || atk != ((prev_regs[c][b + 5] >> 4) & 0x0F)) {
                        sb_appendf(&line, " v%d.attack = %d;", vn, atk);
                    }
                    if (!prev_valid[c][b + 5] || dec != (prev_regs[c][b + 5] & 0x0F)) {
                        sb_appendf(&line, " v%d.decay = %d;", vn, dec);
                    }
                    prev_regs[c][b + 5] = regs[b + 5]; prev_valid[c][b + 5] = true;
                }
                if (dirty[b + 6]) {
                    uint8_t sus = (regs[b + 6] >> 4) & 0x0F;
                    uint8_t rel = regs[b + 6] & 0x0F;
                    if (!prev_valid[c][b + 6] || sus != ((prev_regs[c][b + 6] >> 4) & 0x0F)) {
                        sb_appendf(&line, " v%d.sustain = %d;", vn, sus);
                    }
                    if (!prev_valid[c][b + 6] || rel != (prev_regs[c][b + 6] & 0x0F)) {
                        sb_appendf(&line, " v%d.release = %d;", vn, rel);
                    }
                    prev_regs[c][b + 6] = regs[b + 6]; prev_valid[c][b + 6] = true;
                }
            }

            if (c == 0) {
                if (dirty[0x15] || dirty[0x16]) {
                    uint16_t fc = ((uint16_t)regs[0x16] << 3) | (regs[0x15] & 0x07);
                    uint16_t pfc = ((uint16_t)prev_regs[c][0x16] << 3) | (prev_regs[c][0x15] & 0x07);
                    if (!prev_valid[c][0x15] || !prev_valid[c][0x16] || fc != pfc) {
                        sb_appendf(&line, " filter.cutoff = %u;", fc);
                    }
                    prev_regs[c][0x15] = regs[0x15]; prev_valid[c][0x15] = true;
                    prev_regs[c][0x16] = regs[0x16]; prev_valid[c][0x16] = true;
                }
                if (dirty[0x17]) {
                    uint8_t res = (regs[0x17] >> 4) & 0x0F;
                    uint8_t rte = regs[0x17] & 0x07;
                    if (!prev_valid[c][0x17] || res != ((prev_regs[c][0x17] >> 4) & 0x0F)) {
                        sb_appendf(&line, " filter.res = %d;", res);
                    }
                    if (!prev_valid[c][0x17] || rte != (prev_regs[c][0x17] & 0x07)) {
                        sb_appendf(&line, " filter.route = %d;", rte);
                    }
                    prev_regs[c][0x17] = regs[0x17]; prev_valid[c][0x17] = true;
                }
                if (dirty[0x18]) {
                    uint8_t mode = (regs[0x18] >> 4) & 0x07;
                    uint8_t vol = regs[0x18] & 0x0F;
                    if (!prev_valid[c][0x18] || mode != ((prev_regs[c][0x18] >> 4) & 0x07)) {
                        sb_appendf(&line, " filter.mode = %d;", mode);
                    }
                    if (!prev_valid[c][0x18] || vol != (prev_regs[c][0x18] & 0x0F)) {
                        sb_appendf(&line, " vol = %d;", vol);
                    }
                    prev_regs[c][0x18] = regs[0x18]; prev_valid[c][0x18] = true;
                }
            }
        }

        if (line.len > 0) {
            sb_appendf(sb, "milli(%d) {%s }\n", fr->ms, line.data);
            emitted_frames++;
        }
        free(line.data);
    }
    return emitted_frames;
}

static bool sidfile_prepare_cpu(
    const char *path,
    CpuWriteHook hook,
    void *userdata,
    Cpu6502Stats *out_stats,
    SidFileInfo *out_info,
    uint16_t *out_init,
    uint16_t *out_play,
    Cpu6502 *cpu,
    char *err_buf,
    int err_len
) {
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

    cpu6502_init(cpu, hook, userdata);
    if (out_stats) {
        memset(out_stats, 0, sizeof(*out_stats));
        cpu6502_set_stats(cpu, out_stats);
    }
    if ((size_t)load_addr + plen > 65536) {
        plen = 65536 - load_addr;
    }
    memcpy(cpu->mem + load_addr, payload, plen);
    free(buf);

    *out_info = info;
    *out_init = init_addr;
    *out_play = play_addr;
    return true;
}

bool sidfile_import_to_rslab(
    const char *path,
    int song_num,
    int seconds,
    char **out_rslab,
    SidFileInfo *out_info,
    Cpu6502Stats *out_stats,
    char *err_buf,
    int err_len
) {
    *out_rslab = NULL;
    SidFileInfo info;
    uint16_t init_addr = 0, play_addr = 0;
    CaptureCtx cap;
    memset(&cap, 0, sizeof(cap));
    Cpu6502 cpu;

    if (!sidfile_prepare_cpu(path, capture_hook, &cap, out_stats, &info,
                             &init_addr, &play_addr, &cpu, err_buf, err_len)) {
        return false;
    }
    cap.second_sid = info.second_sid_addr;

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

    /* Pass 1: Capture IR frames from init + play */
    IrFrame *ir = (IrFrame *)malloc((size_t)(total_frames + 1) * sizeof(IrFrame));
    if (!ir) {
        free(sb.data);
        snprintf(err_buf, err_len, "Out of memory");
        return false;
    }
    int ir_count = 0;

    bool any_init = false;
    for (int i = 0; i < 25; i++) {
        if (cap.dirty[0][i] || cap.dirty[1][i]) { any_init = true; break; }
    }
    if (any_init) {
        capture_to_ir_frame(&cap, &ir[ir_count++], 0);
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
            capture_to_ir_frame(&cap, &ir[ir_count++], ms);
        }
    }

    /* Pass 2 & 3: Dead-assignment elimination + emit .rslab */
    emit_pruned_ir(&sb, ir, ir_count, info.second_sid_addr != 0);
    free(ir);

    if (out_info) *out_info = info;
    *out_rslab = sb.data;
    return sb.data != NULL;
}

/* ---- Cycle-exact .sid -> .rslab (2-instruction NOP/MOV -> cycle(N) { ... }) ---- */
typedef struct {
    uint64_t cycle;
    uint8_t  chip;
    uint8_t  reg;
    uint8_t  val;
} CycleWriteEvent;

typedef struct {
    uint16_t         second_sid;
    const Cpu6502   *cpu;
    uint64_t         frame_base_cycles;
    uint8_t          cur_sid[2][25];
    CycleWriteEvent *events;
    int              count;
    int              cap;
    bool             oom;
} CycleCaptureCtx;

static void cycle_capture_hook(void *userdata, uint16_t addr, uint8_t val) {
    CycleCaptureCtx *ctx = (CycleCaptureCtx *)userdata;
    if (ctx->oom) return;
    int chip = -1, r = -1;
    if (ctx->second_sid != 0 && addr >= ctx->second_sid && addr <= (uint16_t)(ctx->second_sid + 0x1F)) {
        chip = 1;
        r = addr - ctx->second_sid;
    } else if (addr >= 0xD400 && addr <= 0xD7FF) {
        chip = 0;
        r = addr & 0x1F;
    }
    if (chip < 0 || r < 0 || r >= 25) return;
    ctx->cur_sid[chip][r] = val;

    if (ctx->count >= ctx->cap) {
        int ncap = ctx->cap ? ctx->cap * 2 : 4096;
        CycleWriteEvent *ne = (CycleWriteEvent *)realloc(ctx->events, (size_t)ncap * sizeof(CycleWriteEvent));
        if (!ne) {
            ctx->oom = true;
            return;
        }
        ctx->events = ne;
        ctx->cap = ncap;
    }
    ctx->events[ctx->count++] = (CycleWriteEvent){
        .cycle = ctx->frame_base_cycles + (uint64_t)ctx->cpu->cycles,
        .chip  = (uint8_t)chip,
        .reg   = (uint8_t)r,
        .val   = val
    };
}

static void sb_append_wave_sym(StrBuf *sb, uint8_t w) {
    if (w == 0) {
        sb_appendf(sb, "WAVE_OFF");
        return;
    }
    bool first = true;
    const struct { uint8_t bit; const char *name; } wmap[4] = {
        {1, "TRI"}, {2, "SAW"}, {4, "PULSE"}, {8, "NOISE"}
    };
    for (int i = 0; i < 4; i++) {
        if (w & wmap[i].bit) {
            sb_appendf(sb, "%s%s", first ? "" : " | ", wmap[i].name);
            first = false;
        }
    }
}

static int sb_append_sid_reg_diff(
    StrBuf *sb, int chip, int reg, uint8_t val, uint8_t prev_val, bool has_prev,
    uint8_t fc_lo[2], uint8_t fc_hi[2]
) {
    int added = 0;
    if (reg < 21) {
        int v = reg / 7;
        int vn = chip * 3 + v + 1;
        int sub = reg % 7;
        switch (sub) {
            case 0: sb_appendf(sb, " v%d.freq_lo = $%02X;", vn, val); added = 1; break;
            case 1: sb_appendf(sb, " v%d.freq_hi = $%02X;", vn, val); added = 1; break;
            case 2: sb_appendf(sb, " v%d.pw_lo = $%02X;", vn, val); added = 1; break;
            case 3: sb_appendf(sb, " v%d.pw_hi = $%02X;", vn, val & 0x0F); added = 1; break;
            case 4: {
                uint8_t wn = (val >> 4) & 0x0F, wo = (prev_val >> 4) & 0x0F;
                if (!has_prev || wn != wo) {
                    sb_appendf(sb, " v%d.wave = ", vn);
                    sb_append_wave_sym(sb, wn);
                    sb_appendf(sb, ";");
                    added++;
                }
                if (!has_prev || (val & 0x01) != (prev_val & 0x01)) {
                    sb_appendf(sb, " v%d.gate = %u;", vn, val & 0x01);
                    added++;
                }
                if (!has_prev || ((val >> 1) & 1) != ((prev_val >> 1) & 1)) {
                    sb_appendf(sb, " v%d.sync = %u;", vn, (val >> 1) & 1);
                    added++;
                }
                if (!has_prev || ((val >> 2) & 1) != ((prev_val >> 2) & 1)) {
                    sb_appendf(sb, " v%d.ring = %u;", vn, (val >> 2) & 1);
                    added++;
                }
                if (!has_prev || ((val >> 3) & 1) != ((prev_val >> 3) & 1)) {
                    sb_appendf(sb, " v%d.test = %u;", vn, (val >> 3) & 1);
                    added++;
                }
                break;
            }
            case 5:
                if (!has_prev || ((val >> 4) & 0x0F) != ((prev_val >> 4) & 0x0F)) {
                    sb_appendf(sb, " v%d.attack = %u;", vn, (val >> 4) & 0x0F);
                    added++;
                }
                if (!has_prev || (val & 0x0F) != (prev_val & 0x0F)) {
                    sb_appendf(sb, " v%d.decay = %u;", vn, val & 0x0F);
                    added++;
                }
                break;
            case 6:
                if (!has_prev || ((val >> 4) & 0x0F) != ((prev_val >> 4) & 0x0F)) {
                    sb_appendf(sb, " v%d.sustain = %u;", vn, (val >> 4) & 0x0F);
                    added++;
                }
                if (!has_prev || (val & 0x0F) != (prev_val & 0x0F)) {
                    sb_appendf(sb, " v%d.release = %u;", vn, val & 0x0F);
                    added++;
                }
                break;
        }
    } else if (reg == 21 || reg == 22) {
        if (reg == 21) fc_lo[chip] = val;
        else           fc_hi[chip] = val;
        uint16_t fc = (uint16_t)(((uint16_t)fc_hi[chip] << 3) | (fc_lo[chip] & 0x07));
        sb_appendf(sb, " filter.cutoff = %u;", fc);
        added = 1;
    } else if (reg == 23) {
        if (!has_prev || ((val >> 4) & 0x0F) != ((prev_val >> 4) & 0x0F)) {
            sb_appendf(sb, " filter.res = %u;", (val >> 4) & 0x0F);
            added++;
        }
        if (!has_prev || (val & 0x07) != (prev_val & 0x07)) {
            sb_appendf(sb, " filter.route = %u;", val & 0x07);
            added++;
        }
    } else if (reg == 24) {
        if (!has_prev || (val & 0x0F) != (prev_val & 0x0F)) {
            sb_appendf(sb, " vol = %u;", val & 0x0F);
            added++;
        }
        if (!has_prev || ((val >> 4) & 0x07) != ((prev_val >> 4) & 0x07)) {
            sb_appendf(sb, " filter.mode = %u;", (val >> 4) & 0x07);
            added++;
        }
        if (!has_prev || ((val >> 7) & 1) != ((prev_val >> 7) & 1)) {
            sb_appendf(sb, " v3_off = %u;", (val >> 7) & 1);
            added++;
        }
    }
    return added;
}

static void sb_append_freq_val(StrBuf *sb, uint16_t freq, uint32_t clock_hz) {
    if (freq == 0) {
        sb_appendf(sb, "$0000");
        return;
    }
    double hz = (double)freq * (double)clock_hz / 16777216.0;
    if (hz < 15.0) {
        sb_appendf(sb, "$%04X", freq);
        return;
    }
    double midi_f = 69.0 + 12.0 * log2(hz / 440.0);
    int midi = (int)(midi_f + (midi_f >= 0.0 ? 0.5 : -0.5));
    if (midi < 0 || midi > 127) {
        sb_appendf(sb, "$%04X", freq);
        return;
    }
    static const char *const nnames[12] = {
        "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B"
    };
    int note = midi % 12;
    int oct = (midi / 12) - 1;
    double note_hz = 440.0 * pow(2.0, (double)(midi - 69) / 12.0);
    uint16_t ideal_word = (uint16_t)(note_hz * 16777216.0 / (double)clock_hz + 0.5);
    if (freq == ideal_word || fabs(hz - note_hz) < 0.05) {
        sb_appendf(sb, "%s%d", nnames[note], oct);
    } else {
        double diff = hz - note_hz;
        sb_appendf(sb, "%s%d %c %.2fHz", nnames[note], oct, diff >= 0.0 ? '+' : '-', fabs(diff));
    }
}

static void sb_append_pw_val(StrBuf *sb, uint16_t pw) {
    pw &= 0x0FFF;
    double pct = (double)pw * 100.0 / 4096.0;
    long ipct = (long)(pct + 0.5);
    long rt_int = (long)((double)ipct * 4096.0 / 100.0 + 0.5);
    if (rt_int > 4095) rt_int = 4095;
    if (rt_int == pw) {
        sb_appendf(sb, "%ld%%", ipct);
        return;
    }
    char buf[16];
    snprintf(buf, sizeof(buf), "%.1f", pct);
    double p1 = strtod(buf, NULL);
    long rt1 = (long)(p1 * 4096.0 / 100.0 + 0.5);
    if (rt1 > 4095) rt1 = 4095;
    if (rt1 == pw) {
        sb_appendf(sb, "%.1f%%", p1);
    } else {
        sb_appendf(sb, "%.2f%%", pct);
    }
}

static void sb_emit_cycle_block(StrBuf *sb, uint64_t cyc, const char *body) {
    char hdr[48];
    snprintf(hdr, sizeof(hdr), "cycle(%llu) {", (unsigned long long)cyc);
    const char *b = body ? body : "";
    size_t single_len = strlen(hdr) + strlen(b) + 2; /* + " }" */
    if (single_len <= 80) {
        sb_appendf(sb, "%s%s }\n", hdr, b);
        return;
    }
    sb_appendf(sb, "%s\n", hdr);
    const char *p = b;
    while (*p) {
        while (*p == ' ' || *p == '\t') p++;
        if (!*p) break;
        const char *semi = strchr(p, ';');
        size_t slen = semi ? (size_t)(semi - p + 1) : strlen(p);
        sb_appendf(sb, "    %.*s\n", (int)slen, p);
        p += slen;
    }
    sb_appendf(sb, "}\n");
}

static inline uint64_t mix64(uint64_t x) {
    x ^= x >> 30;
    x *= 0xbf58476d1ce4e5b9ULL;
    x ^= x >> 27;
    x *= 0x94d049bb133111ebULL;
    x ^= x >> 31;
    return x;
}

static void hash_cpu_state(const Cpu6502 *cpu, uint64_t *out_h1, uint64_t *out_h2) {
    uint64_t h1 = 0xcbf29ce484222325ULL;
    uint64_t h2 = 0x9e3779b97f4a7c15ULL;
    uint64_t regs = ((uint64_t)cpu->a) | ((uint64_t)cpu->x << 8) |
                    ((uint64_t)cpu->y << 16) | ((uint64_t)cpu->sp << 24) |
                    ((uint64_t)cpu->p << 32);
    h1 = mix64(h1 ^ regs);
    h2 = mix64(h2 + regs);
    const uint64_t *w = (const uint64_t *)(const void *)cpu->mem;
    for (int i = 0; i < 8192; i++) {
        uint64_t v = w[i];
        h1 = (h1 ^ v) * 0x100000001b3ULL;
        h2 = mix64(h2 ^ (v + (uint64_t)i));
    }
    *out_h1 = h1;
    *out_h2 = h2;
}

static uint64_t hash_sid_regs(const uint8_t cur_sid[2][25], int num_chips) {
    uint64_t h = 0xcbf29ce484222325ULL;
    for (int c = 0; c < num_chips; c++) {
        for (int r = 0; r < 25; r++) {
            h ^= cur_sid[c][r];
            h *= 0x100000001b3ULL;
        }
    }
    return mix64(h);
}

static bool sid_is_silent(const uint8_t cur_sid[2][25], int num_chips) {
    for (int c = 0; c < num_chips; c++) {
        if ((cur_sid[c][24] & 0x0F) == 0) continue;
        if ((cur_sid[c][4] & 0x01) || (cur_sid[c][11] & 0x01) || (cur_sid[c][18] & 0x01)) {
            return false;
        }
    }
    return true;
}

typedef struct {
    uint64_t h1;
    uint64_t h2;
    int32_t  frame;
    bool     used;
} CpuStateEntry;

typedef struct {
    uint64_t wh;
    int32_t  frame;
    bool     used;
} SidWinEntry;

bool sidfile_import_cycles_to_rslab(
    const char *path,
    int song_num,
    int seconds,
    char **out_rslab,
    SidFileInfo *out_info,
    Cpu6502Stats *out_stats,
    char *err_buf,
    int err_len
) {
    *out_rslab = NULL;
    SidFileInfo info;
    uint16_t init_addr = 0, play_addr = 0;
    CycleCaptureCtx cap;
    memset(&cap, 0, sizeof(cap));
    Cpu6502 cpu;

    if (!sidfile_prepare_cpu(path, cycle_capture_hook, &cap, out_stats, &info,
                             &init_addr, &play_addr, &cpu, err_buf, err_len)) {
        return false;
    }
    cap.second_sid = info.second_sid_addr;
    cap.cpu = &cpu;

    int song = (song_num > 0) ? song_num : (info.start_song > 0 ? info.start_song : 1);
    if (song > info.songs && info.songs > 0) song = 1;

    cpu.a = (uint8_t)(song - 1);
    cpu.cycles = 0;
    cap.frame_base_cycles = 0;
    cpu6502_jsr(&cpu, init_addr, 500000);

    int dur_sec = (seconds > 0) ? seconds : 300;
    int fps = info.is_ntsc ? 60 : 50;
    uint64_t frame_cycles = info.is_ntsc ? 17050ULL : 19656ULL;
    uint32_t clock_hz = info.is_ntsc ? 1022727U : 985248U;
    int max_frames = dur_sec * fps;
    int num_chips = (info.second_sid_addr != 0) ? 2 : 1;

    const size_t HT_SIZE = 65536;
    CpuStateEntry *ht_cpu = (CpuStateEntry *)calloc(HT_SIZE, sizeof(CpuStateEntry));
    SidWinEntry *ht_sid = (SidWinEntry *)calloc(HT_SIZE, sizeof(SidWinEntry));
    uint64_t *sid_hashes = (uint64_t *)calloc((size_t)max_frames, sizeof(uint64_t));

    int total_frames = max_frames;
    int silent_run = 0;
    bool saw_sound = false;
    const int win_len = 2 * fps; /* 2-second SID register window */
    snprintf(info.loop_method, sizeof(info.loop_method), "max-duration");
    info.fps = fps;

    for (int fr = 0; fr < max_frames; fr++) {
        /* Tier 1: Exact 6502 machine state hash before play() */
        if (ht_cpu && play_addr != 0) {
            uint64_t h1 = 0, h2 = 0;
            hash_cpu_state(&cpu, &h1, &h2);
            size_t slot = (size_t)h1 & (HT_SIZE - 1);
            bool matched = false;
            while (ht_cpu[slot].used) {
                if (ht_cpu[slot].h1 == h1 && ht_cpu[slot].h2 == h2) {
                    int prev_fr = ht_cpu[slot].frame;
                    if (fr - prev_fr >= 10 && saw_sound) {
                        info.loop_detected = true;
                        snprintf(info.loop_method, sizeof(info.loop_method), "exact-6502-state");
                        info.intro_frames = prev_fr;
                        info.loop_frames = fr - prev_fr;
                        total_frames = fr;
                        matched = true;
                    }
                    break;
                }
                slot = (slot + 1) & (HT_SIZE - 1);
            }
            if (matched) break;
            if (!ht_cpu[slot].used) {
                ht_cpu[slot] = (CpuStateEntry){ .h1 = h1, .h2 = h2, .frame = fr, .used = true };
            }
        }

        cap.frame_base_cycles = (uint64_t)(fr + 1) * frame_cycles;
        cpu.cycles = 0;
        if (play_addr != 0) {
            cpu6502_jsr(&cpu, play_addr, 100000);
        }

        /* Tier 2: Silence-end and SID register stream window match */
        if (sid_is_silent(cap.cur_sid, num_chips)) {
            silent_run++;
            if (saw_sound && silent_run >= 3 * fps) {
                info.loop_detected = true;
                snprintf(info.loop_method, sizeof(info.loop_method), "silence-end");
                total_frames = fr - silent_run + fps;
                if (total_frames < 1) total_frames = 1;
                info.intro_frames = total_frames;
                info.loop_frames = 0;
                break;
            }
        } else {
            silent_run = 0;
            saw_sound = true;
        }

        if (sid_hashes && ht_sid) {
            sid_hashes[fr] = hash_sid_regs(cap.cur_sid, num_chips);
            if (fr >= win_len - 1 && saw_sound && silent_run < win_len) {
                uint64_t wh = 0xcbf29ce484222325ULL;
                for (int k = fr - win_len + 1; k <= fr; k++) {
                    wh = mix64(wh ^ sid_hashes[k]);
                }
                size_t slot = (size_t)wh & (HT_SIZE - 1);
                bool matched = false;
                while (ht_sid[slot].used) {
                    if (ht_sid[slot].wh == wh) {
                        int prev_fr = ht_sid[slot].frame;
                        if (fr - prev_fr >= win_len &&
                            memcmp(&sid_hashes[fr - win_len + 1],
                                   &sid_hashes[prev_fr - win_len + 1],
                                   (size_t)win_len * sizeof(uint64_t)) == 0) {
                            info.loop_detected = true;
                            snprintf(info.loop_method, sizeof(info.loop_method), "sid-reg-window");
                            info.intro_frames = prev_fr - win_len + 1;
                            info.loop_frames = fr - prev_fr;
                            total_frames = fr - win_len + 1;
                            if (total_frames < 1) total_frames = 1;
                            matched = true;
                            break;
                        }
                    }
                    slot = (slot + 1) & (HT_SIZE - 1);
                }
                if (matched) break;
                if (!ht_sid[slot].used) {
                    ht_sid[slot] = (SidWinEntry){ .wh = wh, .frame = fr, .used = true };
                }
            }
        }
    }

    free(ht_cpu);
    free(ht_sid);
    free(sid_hashes);
    info.total_frames = total_frames;

    /* Trim any captured events beyond total_frames (e.g. from Tier 2 lookback) */
    uint64_t max_cyc = (uint64_t)(total_frames + 1) * frame_cycles;
    while (cap.count > 0 && cap.events[cap.count - 1].cycle >= max_cyc) {
        cap.count--;
    }

    if (cap.oom) {
        free(cap.events);
        snprintf(err_buf, err_len, "Out of memory capturing cycle events");
        return false;
    }

    /* Group nearby intra-frame writes (default 256 cycles) unless a register is rewritten */
    uint64_t grp_window = 256;
    const char *wenv = getenv("RSLAB_CYCLE_WINDOW");
    if (wenv && wenv[0]) {
        long w = strtol(wenv, NULL, 10);
        if (w >= 0) grp_window = (uint64_t)w;
    }
    if (cap.count > 0 && grp_window > 0) {
        uint64_t grp_cyc = cap.events[0].cycle;
        bool seen_reg[2][25];
        memset(seen_reg, 0, sizeof(seen_reg));
        for (int k = 0; k < cap.count; k++) {
            CycleWriteEvent *ev = &cap.events[k];
            if (ev->cycle - grp_cyc > grp_window || seen_reg[ev->chip][ev->reg]) {
                grp_cyc = ev->cycle;
                memset(seen_reg, 0, sizeof(seen_reg));
            }
            seen_reg[ev->chip][ev->reg] = true;
            ev->cycle = grp_cyc;
        }
    }

    StrBuf sb = {0};
    sb_appendf(&sb, "// Converted from HVSC %s v%u (cycle-exact NOP/MOV stream)\n", info.magic, info.version);
    sb_appendf(&sb, "// Title:    %s\n", info.name);
    sb_appendf(&sb, "// Author:   %s\n", info.author);
    sb_appendf(&sb, "// Released: %s\n", info.released);
    sb_appendf(&sb, "// Loop:     %s (intro=%.2fs [%d fr], loop=%.2fs [%d fr], total=%.2fs)\n\n",
               info.loop_method,
               (double)info.intro_frames / fps, info.intro_frames,
               (double)info.loop_frames / fps, info.loop_frames,
               (double)info.total_frames / fps);

    if (info.second_sid_addr != 0) {
        sb_appendf(&sb, "chip[0] = SID, LEFT;\nchip[1] = SID, RIGHT;\n");
    } else {
        sb_appendf(&sb, "chip = SID;\n");
    }
    sb_appendf(&sb, "stereo = STEREO_ON;\n");
    sb_appendf(&sb, "clock_hz = %u;\n", clock_hz);
    sb_appendf(&sb, "loop_cycles = %llu;\n\n", (unsigned long long)((uint64_t)total_frames * frame_cycles));

    bool *consumed = (cap.count > 0) ? (bool *)calloc((size_t)cap.count, sizeof(bool)) : NULL;
    if (cap.count > 0 && !consumed) {
        free(cap.events);
        free(sb.data);
        snprintf(err_buf, err_len, "Out of memory");
        return false;
    }

    uint8_t fc_lo[2] = {0, 0}, fc_hi[2] = {0, 0};
    uint8_t prev_reg[2][25];
    bool prev_valid[2][25];
    memset(prev_reg, 0, sizeof(prev_reg));
    memset(prev_valid, 1, sizeof(prev_valid));

    /* Cycle 0 init block: explicitly initialize all registers of all chips */
    {
        StrBuf init_blk = {0};
        int in_init = 0;
        for (int c = 0; c < num_chips; c++) {
            for (int v = 0; v < 3; v++) {
                int vn = c * 3 + v + 1;
                if (in_init + 11 >= SCRIPT_MAX_ASSIGNS_PER_BLOCK) {
                    sb_emit_cycle_block(&sb, 0, init_blk.data);
                    init_blk.len = 0;
                    if (init_blk.data) init_blk.data[0] = '\0';
                    in_init = 0;
                }
                sb_appendf(&init_blk,
                           " v%d.freq = $0000; v%d.pw = 0%%;"
                           " v%d.wave = WAVE_OFF; v%d.gate = 0; v%d.sync = 0; v%d.ring = 0; v%d.test = 0;"
                           " v%d.attack = 0; v%d.decay = 0; v%d.sustain = 0; v%d.release = 0;",
                           vn, vn, vn, vn, vn, vn, vn, vn, vn, vn, vn);
                in_init += 11;
            }
        }
        if (in_init + 6 >= SCRIPT_MAX_ASSIGNS_PER_BLOCK) {
            sb_emit_cycle_block(&sb, 0, init_blk.data);
            init_blk.len = 0;
            if (init_blk.data) init_blk.data[0] = '\0';
        }
        sb_appendf(&init_blk, " filter.cutoff = 0; filter.res = 0; filter.route = 0; vol = 0; filter.mode = 0; v3_off = 0;");
        sb_emit_cycle_block(&sb, 0, init_blk.data);
        free(init_blk.data);
    }

    uint64_t mov8_count = 0, mov16_count = 0, nop16_count = 0, prev_cyc = 0;

    int i = 0;
    while (i < cap.count) {
        if (consumed[i]) { i++; continue; }
        uint64_t cyc = cap.events[i].cycle;
        StrBuf line = {0};
        int in_blk = 0;
        while (i < cap.count && cap.events[i].cycle == cyc) {
            if (consumed[i]) { i++; continue; }
            const CycleWriteEvent *ev = &cap.events[i];
            int chip = ev->chip;
            int partner_reg = -1;
            if (ev->reg < 21) {
                int sub = ev->reg % 7;
                if (sub == 0 || sub == 2) partner_reg = ev->reg + 1;      /* freq_lo / pw_lo -> hi */
                else if (sub == 1 || sub == 3) partner_reg = ev->reg - 1; /* freq_hi / pw_hi -> lo */
            } else if (ev->reg == 21) {
                partner_reg = 22;
            } else if (ev->reg == 22) {
                partner_reg = 21;
            }

            int pair_idx = -1;
            if (partner_reg >= 0) {
                for (int j = i + 1; j < cap.count && cap.events[j].cycle - cyc <= 10; j++) {
                    if (consumed[j] || cap.events[j].chip != chip) continue;
                    if (cap.events[j].reg == ev->reg) break;
                    if (cap.events[j].reg == partner_reg) {
                        pair_idx = j;
                        break;
                    }
                }
            }

            if (pair_idx >= 0) {
                consumed[pair_idx] = true;
                const CycleWriteEvent *ev2 = &cap.events[pair_idx];
                int r_lo = (ev->reg < ev2->reg) ? ev->reg : ev2->reg;
                int r_hi = (ev->reg < ev2->reg) ? ev2->reg : ev->reg;
                uint8_t lo = (ev->reg < ev2->reg) ? ev->val : ev2->val;
                uint8_t hi = (ev->reg < ev2->reg) ? ev2->val : ev->val;

                bool same = prev_valid[chip][r_lo] && prev_valid[chip][r_hi] &&
                            prev_reg[chip][r_lo] == lo && prev_reg[chip][r_hi] == hi;
                if (!same) {
                    if (in_blk + 1 >= SCRIPT_MAX_ASSIGNS_PER_BLOCK) {
                        sb_emit_cycle_block(&sb, cyc, line.data);
                        line.len = 0;
                        if (line.data) line.data[0] = '\0';
                        in_blk = 0;
                    }
                    if (ev->reg < 21) {
                        int vn = chip * 3 + (ev->reg / 7) + 1;
                        int sub = ev->reg % 7;
                        if (sub == 0 || sub == 1) {
                            uint16_t freq = (uint16_t)(((uint16_t)hi << 8) | lo);
                            sb_appendf(&line, " v%d.freq = ", vn);
                            sb_append_freq_val(&line, freq, clock_hz);
                            sb_appendf(&line, ";");
                        } else {
                            uint16_t pw = (uint16_t)(((uint16_t)(hi & 0x0F) << 8) | lo);
                            sb_appendf(&line, " v%d.pw = ", vn);
                            sb_append_pw_val(&line, pw);
                            sb_appendf(&line, ";");
                        }
                    } else {
                        fc_lo[chip] = lo;
                        fc_hi[chip] = hi;
                        uint16_t fc = (uint16_t)(((uint16_t)hi << 3) | (lo & 0x07));
                        sb_appendf(&line, " filter.cutoff = %u;", fc);
                    }
                    prev_valid[chip][r_lo] = true; prev_reg[chip][r_lo] = lo;
                    prev_valid[chip][r_hi] = true; prev_reg[chip][r_hi] = hi;
                    mov16_count++;
                    in_blk += 1;
                }
            } else {
                bool same = prev_valid[chip][ev->reg] && prev_reg[chip][ev->reg] == ev->val;
                if (!same) {
                    int max_needed = (ev->reg == 4 || ev->reg == 11 || ev->reg == 18) ? 5 :
                                     ((ev->reg == 24) ? 3 : ((ev->reg == 5 || ev->reg == 6 || ev->reg == 23) ? 2 : 1));
                    if (in_blk + max_needed >= SCRIPT_MAX_ASSIGNS_PER_BLOCK) {
                        sb_emit_cycle_block(&sb, cyc, line.data);
                        line.len = 0;
                        if (line.data) line.data[0] = '\0';
                        in_blk = 0;
                    }
                    int added = sb_append_sid_reg_diff(&line, chip, ev->reg, ev->val,
                                                       prev_reg[chip][ev->reg], prev_valid[chip][ev->reg],
                                                       fc_lo, fc_hi);
                    prev_valid[chip][ev->reg] = true;
                    prev_reg[chip][ev->reg] = ev->val;
                    if (added > 0) {
                        mov8_count++;
                        in_blk += added;
                    }
                }
            }
            i++;
        }
        if (line.len > 0) {
            if (cyc > prev_cyc) {
                uint64_t delta = cyc - prev_cyc;
                nop16_count += (delta + 65534ULL) / 65535ULL;
                prev_cyc = cyc;
            }
            sb_emit_cycle_block(&sb, cyc, line.data);
        }
        free(line.data);
    }

    sb_appendf(&sb, "\n// Bytecode stats: mov8=%llu, mov16=%llu, nop16=%llu (est %llu bytes @ 3B/4B/3B)\n",
               (unsigned long long)mov8_count,
               (unsigned long long)mov16_count,
               (unsigned long long)nop16_count,
               (unsigned long long)(mov8_count * 3ULL + mov16_count * 4ULL + nop16_count * 3ULL));

    free(consumed);
    free(cap.events);
    if (out_info) *out_info = info;
    *out_rslab = sb.data;
    return sb.data != NULL;
}

bool sidfile_use_sample_frames(void) {
    const char *env = getenv("RSLAB_SAMPLE_FRAMES");
    return env && strcasecmp(env, "true") == 0;
}

bool sidfile_import_auto_to_rslab(
    const char *path,
    int song_num,
    int seconds,
    char **out_rslab,
    SidFileInfo *out_info,
    Cpu6502Stats *out_stats,
    char *err_buf,
    int err_len
) {
    if (sidfile_use_sample_frames()) {
        return sidfile_import_to_rslab(path, song_num, seconds, out_rslab, out_info, out_stats, err_buf, err_len);
    }
    return sidfile_import_cycles_to_rslab(path, song_num, seconds, out_rslab, out_info, out_stats, err_buf, err_len);
}

/* ---- Export .rslab -> PSID v2 .sid ---- */
bool sidfile_build_from_script(
    const RslabScript *sc,
    const char *title,
    const char *author,
    uint8_t **out_bytes,
    size_t *out_len,
    double *out_saved_pct,
    char *warn_buf,
    int warn_len,
    char *err_buf,
    int err_len
) {
    if (warn_buf && warn_len > 0) warn_buf[0] = '\0';
    if (out_saved_pct) *out_saved_pct = 100.0;
    if (out_bytes) *out_bytes = NULL;
    if (out_len) *out_len = 0;

    if (!sc || (!sc->loaded && sc->num_blocks == 0)) {
        if (err_buf && err_len > 0) snprintf(err_buf, err_len, "No script loaded to export");
        return false;
    }

    /* Simulate script on a temporary SID rack at 50 Hz PAL (20ms/frame) */
    SoundRack sim;
    rack_init(&sim, 44100.0);
    RslabScript *sc_copy = (RslabScript *)malloc(sizeof(RslabScript));
    if (!sc_copy || !script_clone(sc_copy, sc)) {
        free(sc_copy);
        if (err_buf && err_len > 0) snprintf(err_buf, err_len, "Out of memory");
        return false;
    }
    script_reset_playback(sc_copy);
    sc_copy->running = true;

    double bpm = sc_copy->bpm > 0.0 ? sc_copy->bpm : 120.0;
    double clk = sc_copy->clock_hz > 0.0 ? sc_copy->clock_hz : 985248.0;
    double loop_sec = 0.0;
    if (sc_copy->loop_beats > 0.0) loop_sec += sc_copy->loop_beats * (60.0 / bpm);
    if (sc_copy->loop_milli > 0.0) loop_sec += sc_copy->loop_milli / 1000.0;
    if (sc_copy->loop_cycles > 0.0) loop_sec += sc_copy->loop_cycles / clk;
    if (loop_sec <= 0.0) loop_sec = 16.0;
    if (loop_sec > 60.0) loop_sec = 60.0;

    int total_frames = (int)(loop_sec * 50.0 + 0.5);
    if (total_frames < 1) total_frames = 1;

    /* 6502 driver at $1000, data at $1080 (max ~48KB up to $CFF8 below $D000 I/O) */
    const size_t max_ev_bytes = 49000;
    uint8_t *events = (uint8_t *)malloc(49152);
    if (!events) {
        script_free_clone(sc_copy);
        free(sc_copy);
        if (err_buf && err_len > 0) snprintf(err_buf, err_len, "Out of memory");
        return false;
    }
    size_t ev_len = 0;

    uint8_t prev_regs[25];
    memcpy(prev_regs, sim.chips[0].sid.regs, 25);

    int last_ev_frame = 0;
    int saved_frames = 0;
    bool mem_full = false;
    for (int fr = 0; fr < total_frames; fr++) {
        script_tick(sc_copy, &sim, 0.02); /* 20 ms = 1 PAL frame */
        const uint8_t *cur = sim.chips[0].sid.regs;
        for (int r = 0; r < 25; r++) {
            if (cur[r] != prev_regs[r]) {
                int delta = fr - last_ev_frame;
                while (delta > 254) {
                    if (ev_len + 3 > max_ev_bytes) { mem_full = true; break; }
                    events[ev_len++] = 254;
                    events[ev_len++] = 0x1E; /* harmless dummy reg */
                    events[ev_len++] = 0;
                    delta -= 254;
                }
                if (mem_full || ev_len + 3 > max_ev_bytes) { mem_full = true; break; }
                events[ev_len++] = (uint8_t)delta;
                events[ev_len++] = (uint8_t)r;
                events[ev_len++] = cur[r];
                last_ev_frame = fr;
                prev_regs[r] = cur[r];
            }
        }
        if (mem_full) break;
        saved_frames = fr + 1;
    }

    if (mem_full && total_frames > 0) {
        double pct_saved = 100.0 * (double)saved_frames / (double)total_frames;
        double pct_lost = 100.0 - pct_saved;
        if (out_saved_pct) *out_saved_pct = pct_saved;
        if (warn_buf && warn_len > 0) {
            snprintf(warn_buf, warn_len,
                     "6502 RAM full ($1080-$CFF8): saved %.1f%% of loop, %.1f%% lost (%d/%d frames)",
                     pct_saved, pct_lost, saved_frames, total_frames);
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

    size_t total_len = sizeof(hdr) + sizeof(driver) + ev_len;
    uint8_t *buf = (uint8_t *)malloc(total_len);
    if (!buf) {
        free(events);
        script_free_clone(sc_copy);
        free(sc_copy);
        if (err_buf && err_len > 0) snprintf(err_buf, err_len, "Out of memory");
        return false;
    }
    memcpy(buf, hdr, sizeof(hdr));
    memcpy(buf + sizeof(hdr), driver, sizeof(driver));
    memcpy(buf + sizeof(hdr) + sizeof(driver), events, ev_len);

    free(events);
    script_free_clone(sc_copy);
    free(sc_copy);

    if (out_bytes) *out_bytes = buf;
    else free(buf);
    if (out_len) *out_len = total_len;
    return true;
}

bool sidfile_attach_generated_sid(RslabScript *sc, char *warn_buf, int warn_len) {
    if (warn_buf && warn_len > 0) warn_buf[0] = '\0';
    if (!sc || (!sc->loaded && sc->num_blocks == 0)) return false;

    const char *title = sc->title[0] ? sc->title : (sc->filename[0] ? sc->filename : "Retro Sound Lab Tune");
    const char *author = sc->sid_author[0] ? sc->sid_author : "Retro Sound Lab";
    uint8_t *raw = NULL;
    size_t raw_len = 0;
    char err[160] = {0};
    if (!sidfile_build_from_script(sc, title, author, &raw, &raw_len, NULL,
                                   warn_buf, warn_len, err, sizeof(err))) {
        return false;
    }

    free(sc->sid_raw);
    sc->sid_raw = raw;
    sc->sid_raw_len = raw_len;

    free(sc->sid_header_report);
    sc->sid_header_report = NULL;
    SidFileInfo hinfo = {0};
    char hwarn[256] = {0};
    sidfile_inspect_header(raw, raw_len, &hinfo, &sc->sid_header_report, hwarn, sizeof(hwarn));

    if (warn_buf && warn_buf[0]) {
        snprintf(sc->sid_warning, sizeof(sc->sid_warning), "%s", warn_buf);
    } else if (hwarn[0]) {
        snprintf(sc->sid_warning, sizeof(sc->sid_warning), "%s", hwarn);
    } else {
        sc->sid_warning[0] = '\0';
    }
    sc->doc_gen++;
    return true;
}

bool sidfile_export_from_script(
    const RslabScript *sc,
    const char *out_path,
    const char *title,
    const char *author,
    char *err_buf,
    int err_len
) {
    uint8_t *bytes = NULL;
    size_t len = 0;
    char warn[256] = {0};
    if (!sidfile_build_from_script(sc, title, author, &bytes, &len, NULL,
                                   warn, sizeof(warn), err_buf, err_len)) {
        return false;
    }
    FILE *f = fopen(out_path, "wb");
    if (!f) {
        free(bytes);
        if (err_buf && err_len > 0) snprintf(err_buf, err_len, "Cannot write '%s'", out_path);
        return false;
    }
    fwrite(bytes, 1, len, f);
    fclose(f);
    free(bytes);
    return true;
}

static void put_le16(uint8_t *p, uint16_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
}

static void put_le32(uint8_t *p, uint32_t v) {
    p[0] = (uint8_t)(v & 0xFF);
    p[1] = (uint8_t)((v >> 8) & 0xFF);
    p[2] = (uint8_t)((v >> 16) & 0xFF);
    p[3] = (uint8_t)((v >> 24) & 0xFF);
}

bool sidfile_export_wav(
    const RslabScript *sc,
    const SoundRack *rack_template,
    const char *out_path,
    char *err_buf,
    int err_len
) {
    if (!sc || (!sc->loaded && sc->num_blocks == 0)) {
        snprintf(err_buf, err_len, "No document loaded to export");
        return false;
    }

    FILE *f = fopen(out_path, "wb");
    if (!f) {
        snprintf(err_buf, err_len, "Cannot write '%s'", out_path);
        return false;
    }

    SoundRack *sim = (SoundRack *)calloc(1, sizeof(SoundRack));
    RslabScript *sc_copy = (RslabScript *)malloc(sizeof(RslabScript));
    if (!sim || !sc_copy) {
        free(sim); free(sc_copy); fclose(f);
        snprintf(err_buf, err_len, "Out of memory");
        return false;
    }

    *sim = *rack_template;
    sim->sample_rate = 44100.0;
    for (int c = 0; c < sim->num_chips; c++) {
        if (sim->chips[c].type == CHIP_SID) sim->chips[c].sid.sample_rate = 44100.0;
        else sim->chips[c].ym.sample_rate = 44100.0;
    }
    rack_reset(sim);

    *sc_copy = *sc;
    if (!script_clone(sc_copy, sc)) {
        free(sim); free(sc_copy); fclose(f);
        snprintf(err_buf, err_len, "Out of memory");
        return false;
    }
    for (int i = 0; i < sc_copy->setup_count; i++) {
        script_apply_assign(sim, &sc_copy->setup[i]);
    }
    script_reset_playback(sc_copy);
    sc_copy->running = true;

    double dur = sc_copy->total_sec > 0.0 ? sc_copy->total_sec : script_total_duration_sec(sc_copy);
    if (dur < 1.0) dur = 1.0;
    if (dur > 120.0) dur = 120.0;

    uint32_t total_frames = (uint32_t)(dur * 44100.0);
    uint32_t data_bytes = total_frames * 4; /* 2 ch * 16-bit */

    uint8_t wav_hdr[44];
    memcpy(wav_hdr, "RIFF", 4);
    put_le32(wav_hdr + 4, 36 + data_bytes);
    memcpy(wav_hdr + 8, "WAVEfmt ", 8);
    put_le32(wav_hdr + 16, 16);      /* PCM chunk size */
    put_le16(wav_hdr + 20, 1);       /* PCM format */
    put_le16(wav_hdr + 22, 2);       /* Stereo */
    put_le32(wav_hdr + 24, 44100);   /* Sample rate */
    put_le32(wav_hdr + 28, 44100 * 4);
    put_le16(wav_hdr + 32, 4);       /* Block align */
    put_le16(wav_hdr + 34, 16);      /* Bits per sample */
    memcpy(wav_hdr + 36, "data", 4);
    put_le32(wav_hdr + 40, data_bytes);
    fwrite(wav_hdr, 1, 44, f);

    float fbuf[1024];
    int16_t ibuf[1024];
    uint32_t done = 0;
    while (done < total_frames) {
        uint32_t n = total_frames - done;
        if (n > 512) n = 512;
        script_tick(sc_copy, sim, (double)n / 44100.0);
        rack_render_stereo(sim, fbuf, (int)n);
        for (uint32_t i = 0; i < n * 2; i++) {
            float s = fbuf[i];
            if (s > 1.0f) s = 1.0f; else if (s < -1.0f) s = -1.0f;
            ibuf[i] = (int16_t)(s * 32767.0f);
        }
        fwrite(ibuf, sizeof(int16_t), n * 2, f);
        done += n;
    }

    fclose(f);
    free(sim);
    script_free_clone(sc_copy);
    free(sc_copy);
    return true;
}

bool fileio_read_bytes(const char *path, uint8_t **out_buf, size_t *out_len) {
    *out_buf = NULL;
    *out_len = 0;
    FILE *f = fopen(path, "rb");
    if (!f) return false;
    fseek(f, 0, SEEK_END);
    long sz = ftell(f);
    fseek(f, 0, SEEK_SET);
    if (sz <= 0 || sz > 1048576) {
        fclose(f);
        return false;
    }
    uint8_t *buf = (uint8_t *)malloc((size_t)sz);
    if (!buf) {
        fclose(f);
        return false;
    }
    if (fread(buf, 1, (size_t)sz, f) != (size_t)sz) {
        free(buf);
        fclose(f);
        return false;
    }
    fclose(f);
    *out_buf = buf;
    *out_len = (size_t)sz;
    return true;
}

static void append_warn(char *warn_buf, int warn_len, const char *msg) {
    if (!warn_buf || warn_len <= 0 || !msg || !msg[0]) return;
    size_t cur = strlen(warn_buf);
    if (cur == 0) {
        snprintf(warn_buf, (size_t)warn_len, "%s", msg);
    } else if (cur + 3 + strlen(msg) < (size_t)warn_len) {
        snprintf(warn_buf + cur, (size_t)warn_len - cur, " | %s", msg);
    }
}

static const char *sid_clock_name(int c) {
    switch (c & 3) {
        case 1: return "PAL (50 Hz)";
        case 2: return "NTSC (60 Hz)";
        case 3: return "PAL & NTSC";
        default: return "Unknown";
    }
}

static const char *sid_model_name(int m) {
    switch (m & 3) {
        case 1: return "MOS 6581";
        case 2: return "MOS 8580";
        case 3: return "6581 & 8580";
        default: return "Unknown";
    }
}

bool sidfile_inspect_header(
    const uint8_t *buf,
    size_t len,
    SidFileInfo *out_info,
    char **out_report,
    char *warn_buf,
    int warn_len
) {
    if (out_report) *out_report = NULL;
    if (warn_buf && warn_len > 0) warn_buf[0] = '\0';
    if (out_info) memset(out_info, 0, sizeof(*out_info));

    StrBuf sb = {0};
    if (!buf || len < 0x76) {
        append_warn(warn_buf, warn_len, "File too small for SID header (< 0x76 bytes)");
        sb_appendf(&sb, "MALFORMED SID FILE: size=%zu bytes (minimum header is 118 bytes)\n", len);
        if (out_report) *out_report = sb.data;
        else free(sb.data);
        return false;
    }

    char magic[5] = {0};
    memcpy(magic, buf, 4);
    bool is_psid = (memcmp(buf, "PSID", 4) == 0);
    bool is_rsid = (memcmp(buf, "RSID", 4) == 0);
    if (!is_psid && !is_rsid) {
        append_warn(warn_buf, warn_len, "Invalid magic (expected PSID or RSID)");
    }

    uint16_t version    = be16(buf + 0x04);
    uint16_t data_off   = be16(buf + 0x06);
    uint16_t load_addr  = be16(buf + 0x08);
    uint16_t init_addr  = be16(buf + 0x0A);
    uint16_t play_addr  = be16(buf + 0x0C);
    uint16_t songs      = be16(buf + 0x0E);
    uint16_t start_song = be16(buf + 0x10);
    uint32_t speed      = ((uint32_t)be16(buf + 0x12) << 16) | be16(buf + 0x14);

    char name[33] = {0}, author[33] = {0}, released[33] = {0};
    memcpy(name, buf + 0x16, 32);
    memcpy(author, buf + 0x36, 32);
    memcpy(released, buf + 0x56, 32);

    if (version < 1 || version > 4) {
        append_warn(warn_buf, warn_len, "Unknown SID version");
    }
    if (is_rsid && version < 2) {
        append_warn(warn_buf, warn_len, "RSID requires version >= 2");
    }
    if ((version == 1 && data_off != 0x0076) || (version >= 2 && data_off != 0x007C)) {
        append_warn(warn_buf, warn_len, "Non-standard dataOffset");
    }
    if (data_off >= len) {
        append_warn(warn_buf, warn_len, "Corrupt dataOffset (>= file size)");
    }
    if (songs < 1 || songs > 256) {
        append_warn(warn_buf, warn_len, "Invalid song count (expected 1..256)");
    }
    if (start_song < 1 || (songs >= 1 && start_song > songs)) {
        append_warn(warn_buf, warn_len, "startSong out of range");
    }

    uint16_t eff_load = load_addr;
    size_t plen = (data_off < len) ? (len - data_off) : 0;
    if (load_addr == 0 && data_off + 2 <= len) {
        eff_load = (uint16_t)buf[data_off] | ((uint16_t)buf[data_off + 1] << 8);
        plen -= 2;
    } else if (load_addr == 0 && data_off < len) {
        append_warn(warn_buf, warn_len, "Truncated 2-byte loadAddress in payload");
    }
    uint16_t eff_init = (init_addr != 0) ? init_addr : eff_load;

    if (is_rsid) {
        if (load_addr != 0) append_warn(warn_buf, warn_len, "RSID must have header loadAddress=0");
        if (eff_load < 0x07E8) append_warn(warn_buf, warn_len, "RSID loadAddress < $07E8");
        if (play_addr != 0) append_warn(warn_buf, warn_len, "RSID must have playAddress=0");
        if (speed != 0) append_warn(warn_buf, warn_len, "RSID must have speed=0");
        if (eff_init != 0 && (eff_init < 0x07E8 || (eff_init >= 0xA000 && eff_init <= 0xBFFF) || eff_init >= 0xD000)) {
            append_warn(warn_buf, warn_len, "RSID initAddress points to invalid/ROM area");
        }
    }
    if (play_addr == 0) {
        append_warn(warn_buf, warn_len, "playAddress=0 (IRQ/CIA timer driven, not emulated)");
    }
    if ((size_t)eff_load + plen > 65536) {
        append_warn(warn_buf, warn_len, "Payload overflows 64KB C64 RAM");
    }

    uint16_t flags = 0;
    uint16_t sid2_addr = 0, sid3_addr = 0;
    if (version >= 2 && len >= 0x7C) {
        flags = be16(buf + 0x76);
        if (flags & 0x01) append_warn(warn_buf, warn_len, "MUS player format (no 6502 code)");
        if (flags & 0x02) {
            append_warn(warn_buf, warn_len, is_rsid ? "C64 BASIC flag set" : "PlaySID-specific sample hacks");
            if (is_rsid && init_addr != 0) append_warn(warn_buf, warn_len, "RSID BASIC flag requires initAddress=0");
        }
        uint8_t s2 = buf[0x7A];
        if ((s2 >= 0x42 && s2 <= 0x7E) || (s2 >= 0xE0 && s2 <= 0xFE)) {
            sid2_addr = (uint16_t)(0xD000 | ((uint16_t)s2 << 4));
        }
        uint8_t s3 = buf[0x7B];
        if (version >= 4 && ((s3 >= 0x42 && s3 <= 0x7E) || (s3 >= 0xE0 && s3 <= 0xFE))) {
            sid3_addr = (uint16_t)(0xD000 | ((uint16_t)s3 << 4));
        }
    }

    if (out_info) {
        memcpy(out_info->magic, magic, 4);
        out_info->version = version;
        out_info->songs = songs;
        out_info->start_song = start_song;
        memcpy(out_info->name, name, 32);
        memcpy(out_info->author, author, 32);
        memcpy(out_info->released, released, 32);
        out_info->is_ntsc = ((flags >> 2) & 0x03) == 2;
        out_info->second_sid_addr = sid2_addr;
    }

    sb_appendf(&sb, "Magic:       %s (v%u)   File Size: %zu bytes\n", magic[0] ? magic : "????", version, len);
    sb_appendf(&sb, "Title:       %s\n", name[0] ? name : "(none)");
    sb_appendf(&sb, "Author:      %s\n", author[0] ? author : "(none)");
    sb_appendf(&sb, "Released:    %s\n\n", released[0] ? released : "(none)");
    sb_appendf(&sb, "DataOffset:  $%04X (%u)\n", data_off, data_off);
    sb_appendf(&sb, "LoadAddr:    $%04X (effective $%04X, payload %zu bytes)\n", load_addr, eff_load, plen);
    sb_appendf(&sb, "InitAddr:    $%04X (effective $%04X)\n", init_addr, eff_init);
    sb_appendf(&sb, "PlayAddr:    $%04X%s\n", play_addr, play_addr == 0 ? " (IRQ/Timer)" : "");
    sb_appendf(&sb, "Songs:       %u (startSong: %u)\n", songs, start_song);
    sb_appendf(&sb, "Speed Mask:  $%08X (song 1: %s)\n", speed, (speed & 1) ? "CIA 60Hz" : "VBI");

    if (version >= 2 && len >= 0x7C) {
        sb_appendf(&sb, "\nFlags ($%04X):\n", flags);
        sb_appendf(&sb, "  Format:    %s\n", (flags & 1) ? "Compute! Sidplayer MUS" : "Built-in 6502 player");
        sb_appendf(&sb, "  Compat:    %s\n",
                   (flags & 2) ? (is_rsid ? "C64 BASIC" : "PlaySID-specific") : "C64 compatible");
        sb_appendf(&sb, "  Clock:     %s\n", sid_clock_name((flags >> 2) & 3));
        sb_appendf(&sb, "  SID 1:     %s ($D400)\n", sid_model_name((flags >> 4) & 3));
        if (version >= 3) {
            sb_appendf(&sb, "  SID 2:     %s ($%04X)\n", sid_model_name((flags >> 6) & 3), sid2_addr);
        }
        if (version >= 4) {
            sb_appendf(&sb, "  SID 3:     %s ($%04X)\n", sid_model_name((flags >> 8) & 3), sid3_addr);
        }
    }

    if (out_report) *out_report = sb.data;
    else free(sb.data);
    return (warn_buf == NULL || warn_buf[0] == '\0');
}

static uint32_t le32(const uint8_t *p) {
    return (uint32_t)p[0] | ((uint32_t)p[1] << 8) |
           ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static bool vgm_read_all(const char *path, uint8_t **out_buf, size_t *out_len) {
    gzFile gf = gzopen(path, "rb");
    if (!gf) return false;
    size_t cap = 65536, len = 0;
    uint8_t *buf = (uint8_t *)malloc(cap);
    if (!buf) { gzclose(gf); return false; }
    for (;;) {
        if (len == cap) {
            if (cap >= 32 * 1024 * 1024) break;
            cap *= 2;
            uint8_t *nb = (uint8_t *)realloc(buf, cap);
            if (!nb) { free(buf); gzclose(gf); return false; }
            buf = nb;
        }
        int n = gzread(gf, buf + len, (unsigned)(cap - len));
        if (n <= 0) break;
        len += (size_t)n;
    }
    gzclose(gf);
    *out_buf = buf;
    *out_len = len;
    return len >= 0x40;
}

static void vgm_flush_block(StrBuf *sb, StrBuf *line, uint64_t ms) {
    if (!line->data || line->len == 0) return;
    if (line->len > 66) {
        sb_appendf(sb, "milli(%llu) {\n", (unsigned long long)ms);
        const char *p = line->data;
        while (*p) {
            while (*p == ' ') p++;
            if (!*p) break;
            const char *sc = strchr(p, ';');
            if (!sc) { sb_appendf(sb, "    %s\n", p); break; }
            sb_appendf(sb, "    %.*s;\n", (int)(sc - p), p);
            p = sc + 1;
        }
        sb_appendf(sb, "}\n");
    } else {
        sb_appendf(sb, "milli(%llu) {%s }\n", (unsigned long long)ms, line->data);
    }
    line->len = 0;
    line->data[0] = '\0';
}

bool vgmfile_import_to_rslab(
    const char *path,
    int seconds,
    char **out_rslab,
    char *out_title,
    int title_len,
    char *err_buf,
    int err_len
) {
    if (out_rslab) *out_rslab = NULL;
    if (out_title && title_len > 0) out_title[0] = '\0';

    uint8_t *buf = NULL;
    size_t len = 0;
    if (!vgm_read_all(path, &buf, &len)) {
        if (err_buf) snprintf(err_buf, err_len, "Cannot read VGM/VGZ '%s'", path);
        free(buf);
        return false;
    }
    if (memcmp(buf, "Vgm ", 4) != 0) {
        if (err_buf) snprintf(err_buf, err_len, "Not a valid VGM/VGZ file");
        free(buf);
        return false;
    }

    uint32_t ver = le32(buf + 0x08);
    uint32_t sn_clk = le32(buf + 0x0C);
    uint32_t gd3_off = le32(buf + 0x14);
    uint32_t tot_samp = le32(buf + 0x18);
    uint32_t ym_clk = le32(buf + 0x2C);
    uint32_t data_off = (ver >= 0x150) ? le32(buf + 0x34) : 0x0C;
    size_t pos = (ver >= 0x150 && data_off != 0) ? (size_t)(0x34 + data_off) : 0x40;
    if (pos >= len) {
        if (err_buf) snprintf(err_buf, err_len, "Corrupt VGM data offset");
        free(buf);
        return false;
    }

    char track_title[128] = {0};
    if (gd3_off > 0 && (size_t)(0x14 + gd3_off + 14) < len &&
        memcmp(buf + 0x14 + gd3_off, "Gd3 ", 4) == 0) {
        size_t gp = (size_t)(0x14 + gd3_off + 12);
        int ti = 0;
        while (gp + 1 < len && ti < 127) {
            uint16_t ch = (uint16_t)buf[gp] | ((uint16_t)buf[gp + 1] << 8);
            gp += 2;
            if (ch == 0) break;
            if (ch >= 32 && ch < 127) track_title[ti++] = (char)ch;
        }
        track_title[ti] = '\0';
    }
    if (!track_title[0]) {
        const char *sl = strrchr(path, '/');
        snprintf(track_title, sizeof(track_title), "%s", sl ? sl + 1 : path);
    }
    if (out_title && title_len > 0) snprintf(out_title, title_len, "%s", track_title);

    bool has_ym = (ym_clk > 0);
    bool has_sn = (sn_clk > 0);
    if (!has_ym && !has_sn) {
        ym_clk = 7670453;
        has_ym = true;
    }

    uint64_t max_samp = 0;
    if (seconds > 0) {
        max_samp = (uint64_t)seconds * 44100ULL;
    } else if (tot_samp > 0 && tot_samp <= 180ULL * 44100ULL) {
        max_samp = tot_samp;
    } else {
        max_samp = 90ULL * 44100ULL;
    }

    StrBuf sb = {0};
    sb_appendf(&sb, "// Imported from VGM/VGZ: %s\n", track_title);
    sb_appendf(&sb, "// YM2612=%u Hz  SN76489=%u Hz\n\n", ym_clk, sn_clk);

    int sn_base = has_ym ? 7 : 1;
    int dac_voice = has_ym ? (has_sn ? 11 : 7) : 0;

    if (has_ym && has_sn) {
        sb_appendf(&sb, "chip[0] = YM2612, MONO;\n");
        sb_appendf(&sb, "chip[1] = SID, MONO;\n");
        sb_appendf(&sb, "chip[2] = SID, MONO;\n\n");
    } else if (has_ym) {
        sb_appendf(&sb, "chip[0] = YM2612, MONO;\n");
        sb_appendf(&sb, "chip[1] = SID, MONO;\n\n");
    } else {
        sb_appendf(&sb, "chip[0] = SID, MONO;\n");
        sb_appendf(&sb, "chip[1] = SID, MONO;\n\n");
    }

    sb_appendf(&sb, "vol = MAX_VOLUME;\nstereo = STEREO_ON;\n");
    if (has_sn) {
        for (int c = 0; c < 3; c++) {
            sb_appendf(&sb, "v%d.wave = PULSE; v%d.pw = $0800; v%d.attack = ATK_INSTANT; v%d.decay = DEC_FAST; v%d.sustain = 10; v%d.release = REL_FAST;\n",
                       sn_base + c, sn_base + c, sn_base + c, sn_base + c, sn_base + c, sn_base + c);
        }
        sb_appendf(&sb, "v%d.wave = NOISE; v%d.freq = C5; v%d.attack = ATK_INSTANT; v%d.decay = DEC_FAST; v%d.sustain = 8; v%d.release = REL_FAST;\n",
                   sn_base + 3, sn_base + 3, sn_base + 3, sn_base + 3, sn_base + 3, sn_base + 3);
    }
    if (dac_voice > 0) {
        sb_appendf(&sb, "v%d.wave = NOISE; v%d.freq = G2; v%d.attack = ATK_INSTANT; v%d.decay = DEC_FAST; v%d.sustain = SUS_ZERO; v%d.release = REL_FAST;\n",
                   dac_voice, dac_voice, dac_voice, dac_voice, dac_voice, dac_voice);
    }
    sb_appendf(&sb, "\n");

    uint16_t ym_fnum[6] = {0};
    uint8_t  ym_blk[6] = {0}, ym_alg[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    uint8_t  ym_fb[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}, ym_pan[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    uint8_t  ym_ar[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}, ym_dr[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    uint8_t  ym_sl[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF}, ym_rr[6] = {0xFF,0xFF,0xFF,0xFF,0xFF,0xFF};
    bool     ym_dirty_f[6] = {0};
    bool     dac_on = false, dac_gate = false;
    uint64_t last_dac_samp = 0, dac_off_samp = 0;

    int      sn_latch_ch = 0;
    bool     sn_latch_vol = false;
    uint16_t sn_per[4] = {0};
    uint8_t  sn_vol[4] = {15, 15, 15, 15};
    bool     sn_gate[4] = {0};

    StrBuf line = {0};
    uint64_t samp = 0;
    uint64_t cur_ms = 0;

    while (pos < len && samp < max_samp) {
        uint8_t op = buf[pos++];
        uint32_t wait_s = 0;

        if (op == 0x66) {
            break;
        } else if (op == 0x50) {
            if (pos >= len) break;
            uint8_t v = buf[pos++];
            if (has_sn) {
                if (v & 0x80) {
                    sn_latch_ch = (v >> 5) & 3;
                    sn_latch_vol = (v >> 4) & 1;
                    if (sn_latch_vol) {
                        sn_vol[sn_latch_ch] = v & 0x0F;
                    } else {
                        sn_per[sn_latch_ch] = (sn_per[sn_latch_ch] & 0x3F0) | (v & 0x0F);
                    }
                } else {
                    if (sn_latch_vol) sn_vol[sn_latch_ch] = v & 0x0F;
                    else sn_per[sn_latch_ch] = (sn_per[sn_latch_ch] & 0x00F) | ((uint16_t)(v & 0x3F) << 4);
                }
                int c = sn_latch_ch;
                int vn = sn_base + c;
                if (!sn_latch_vol && c < 3 && sn_per[c] > 0) {
                    double hz = (double)sn_clk / (32.0 * (double)sn_per[c]);
                    if (hz >= 20.0 && hz <= 12000.0) {
                        sb_appendf(&line, " v%d.freq_hz = %.2fHz;", vn, hz);
                    }
                }
                if (sn_latch_vol) {
                    bool on = (sn_vol[c] < 15);
                    if (on) {
                        sb_appendf(&line, " v%d.sustain = %u;", vn, (unsigned)(15 - sn_vol[c]));
                    }
                    if (on != sn_gate[c]) {
                        sn_gate[c] = on;
                        sb_appendf(&line, " v%d.gate = %s;", vn, on ? "ON" : "OFF");
                    }
                }
            }
        } else if (op == 0x52 || op == 0x53) {
            if (pos + 1 >= len) break;
            int port = (op == 0x53) ? 1 : 0;
            uint8_t reg = buf[pos++];
            uint8_t val = buf[pos++];
            if (has_ym) {
                if (port == 0 && reg == 0x2B) {
                    dac_on = (val & 0x80) != 0;
                } else if (port == 0 && reg == 0x28) {
                    int ch = val & 0x07;
                    if (ch >= 4) ch -= 1;
                    if (ch >= 0 && ch < 6) {
                        bool on = ((val >> 4) & 0x0F) != 0;
                        if (ym_dirty_f[ch] && ym_fnum[ch] > 0) {
                            double hz = ((double)ym_fnum[ch] * (double)ym_clk) / (144.0 * (double)(1 << (21 - ym_blk[ch])));
                            if (hz >= 15.0 && hz <= 14000.0) {
                                sb_appendf(&line, " v%d.freq_hz = %.2fHz;", ch + 1, hz);
                            }
                            ym_dirty_f[ch] = false;
                        }
                        sb_appendf(&line, " v%d.gate = %s;", ch + 1, on ? "ON" : "OFF");
                    }
                } else if (reg >= 0xA0 && reg <= 0xA2) {
                    int ch = port * 3 + (reg - 0xA0);
                    ym_fnum[ch] = (ym_fnum[ch] & 0x0700) | val;
                    double hz = ((double)ym_fnum[ch] * (double)ym_clk) / (144.0 * (double)(1 << (21 - ym_blk[ch])));
                    if (ym_fnum[ch] > 0 && hz >= 15.0 && hz <= 14000.0) {
                        sb_appendf(&line, " v%d.freq_hz = %.2fHz;", ch + 1, hz);
                        ym_dirty_f[ch] = false;
                    } else {
                        ym_dirty_f[ch] = true;
                    }
                } else if (reg >= 0xA4 && reg <= 0xA6) {
                    int ch = port * 3 + (reg - 0xA4);
                    ym_fnum[ch] = (ym_fnum[ch] & 0x00FF) | ((uint16_t)(val & 0x07) << 8);
                    ym_blk[ch] = (val >> 3) & 0x07;
                    ym_dirty_f[ch] = true;
                } else if (reg >= 0xB0 && reg <= 0xB2) {
                    int ch = port * 3 + (reg - 0xB0);
                    uint8_t a = val & 0x07, fb = (val >> 3) & 0x07;
                    if (a != ym_alg[ch]) { ym_alg[ch] = a; sb_appendf(&line, " v%d.algo = %u;", ch + 1, a); }
                    if (fb != ym_fb[ch]) { ym_fb[ch] = fb; sb_appendf(&line, " v%d.fb = %u;", ch + 1, fb); }
                } else if (reg >= 0xB4 && reg <= 0xB6) {
                    int ch = port * 3 + (reg - 0xB4);
                    uint8_t p = val & 0xC0;
                    if (p != ym_pan[ch]) {
                        ym_pan[ch] = p;
                        const char *ps = (p == 0x80) ? "PAN_LEFT" : (p == 0x40 ? "PAN_RIGHT" : "PAN_CENTER");
                        sb_appendf(&line, " v%d.pan = %s;", ch + 1, ps);
                    }
                } else if (reg >= 0x5C && reg <= 0x8E && (reg & 0x0C) == 0x0C && (reg & 3) < 3) {
                    int ch = port * 3 + (reg & 3);
                    uint8_t grp = reg & 0xF0;
                    if (grp == 0x50) {
                        uint8_t ar = (val & 0x1F) >> 1;
                        if (ar != ym_ar[ch]) { ym_ar[ch] = ar; sb_appendf(&line, " v%d.attack = %u;", ch + 1, 15 - ar); }
                    } else if (grp == 0x60) {
                        uint8_t dr = (val & 0x1F) >> 1;
                        if (dr != ym_dr[ch]) { ym_dr[ch] = dr; sb_appendf(&line, " v%d.decay = %u;", ch + 1, 15 - dr); }
                    } else if (grp == 0x80) {
                        uint8_t sl = 15 - ((val >> 4) & 0x0F);
                        uint8_t rr = 15 - (val & 0x0F);
                        if (sl != ym_sl[ch]) { ym_sl[ch] = sl; sb_appendf(&line, " v%d.sustain = %u;", ch + 1, sl); }
                        if (rr != ym_rr[ch]) { ym_rr[ch] = rr; sb_appendf(&line, " v%d.release = %u;", ch + 1, rr); }
                    }
                }
            }
        } else if (op == 0x61) {
            if (pos + 1 >= len) break;
            wait_s = (uint32_t)buf[pos] | ((uint32_t)buf[pos + 1] << 8);
            pos += 2;
        } else if (op == 0x62) {
            wait_s = 735;
        } else if (op == 0x63) {
            wait_s = 882;
        } else if (op >= 0x70 && op <= 0x7F) {
            wait_s = (uint32_t)(op & 0x0F) + 1;
        } else if (op >= 0x80 && op <= 0x8F) {
            wait_s = (uint32_t)(op & 0x0F);
            if (dac_voice > 0 && dac_on && (samp == 0 || (samp - last_dac_samp) > 1800)) {
                if (!dac_gate) {
                    sb_appendf(&line, " v%d.gate = ON;", dac_voice);
                    dac_gate = true;
                }
                dac_off_samp = samp + 882;
            }
            last_dac_samp = samp;
        } else if (op == 0x67) {
            if (pos + 6 > len) break;
            uint32_t bsz = le32(buf + pos + 2);
            pos += 6 + bsz;
        } else if (op == 0xE0) {
            pos += 4;
        } else if (op == 0x4F) {
            pos += 1;
        } else if (op >= 0x51 && op <= 0x5F) {
            pos += 2;
        } else if (op >= 0x30 && op <= 0x4E) {
            pos += 1;
        } else if (op >= 0xA0 && op <= 0xBF) {
            pos += 2;
        } else if (op >= 0xC0 && op <= 0xDF) {
            pos += 3;
        } else if (op >= 0xE1) {
            pos += 4;
        }

        if (wait_s > 0) {
            samp += wait_s;
            if (dac_gate && samp >= dac_off_samp) {
                sb_appendf(&line, " v%d.gate = OFF;", dac_voice);
                dac_gate = false;
            }
            uint64_t next_ms = (samp * 1000ULL) / 44100ULL;
            if (next_ms > cur_ms) {
                vgm_flush_block(&sb, &line, cur_ms);
                cur_ms = next_ms;
            }
        }
    }

    vgm_flush_block(&sb, &line, cur_ms);
    uint64_t end_ms = (samp * 1000ULL) / 44100ULL;
    if (end_ms == 0) end_ms = 1000;
    sb_appendf(&sb, "\nloop_milli = %llu;\n", (unsigned long long)end_ms);

    free(line.data);
    free(buf);
    *out_rslab = sb.data;
    return sb.data != NULL;
}
