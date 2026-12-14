#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <assert.h>
#include <math.h>
#include "sid.h"
#include "ym.h"
#include "rack.h"
#include "script.h"
#include "cpu6502.h"
#include "fileio.h"
#include "instrument.h"

static int tests_run = 0;
#define RUN_TEST(fn) do { printf("  %-42s", #fn); fn(); printf("PASS\n"); tests_run++; } while (0)

static void test_sid_synth_and_silence(void) {
    SidChip sid;
    sid_init(&sid, 44100.0);
    sid_poke(&sid, 0x18, 0x0F);
    sid_poke(&sid, 0x00, 0x00);
    sid_poke(&sid, 0x01, 0x18);
    sid_poke(&sid, 0x05, 0x00);
    sid_poke(&sid, 0x06, 0xF0);
    sid_poke(&sid, 0x04, SID_CTRL_SAW | SID_CTRL_GATE);

    float buf[512];
    sid_render_stereo(&sid, buf, 256);
    float peak = 0.0f;
    for (int i = 0; i < 512; i++) {
        float a = fabsf(buf[i]);
        if (a > peak) peak = a;
    }
    assert(peak > 0.01f);

    sid_poke(&sid, 0x04, 0x00);
    assert((sid_peek(&sid, 0x04) & SID_CTRL_GATE) == 0);
}

static void test_rack_configs_and_silence(void) {
    SoundRack *rack = calloc(1, sizeof(SoundRack));
    assert(rack != NULL);
    rack_init(rack, 44100.0);
    assert(rack_total_voices(rack) == 3);

    rack_set_multi(rack, 2, CHIP_SID);
    assert(rack_total_voices(rack) == 6);

    rack_set_voice_wave(rack, 0, SID_CTRL_PULSE);
    rack_set_voice_freq_hz(rack, 0, 440.0);
    rack_set_voice_gate(rack, 0, true);
    rack_silence_all(rack);
    assert(!rack_get_voice_gate(rack, 0));

    rack_set_single(rack, CHIP_YM2608, CH_ROUTE_MONO);
    assert(rack_total_voices(rack) == 9);
    free(rack);
}

typedef struct {
    uint16_t addrs[8];
    uint8_t  vals[8];
    int      count;
} HookLog;

static void test_hook(void *ud, uint16_t addr, uint8_t val) {
    HookLog *hl = (HookLog *)ud;
    if (hl->count < 8) {
        hl->addrs[hl->count] = addr;
        hl->vals[hl->count] = val;
        hl->count++;
    }
}

static void test_cpu6502_stats_and_exec(void) {
    Cpu6502 *cpu = calloc(1, sizeof(Cpu6502));
    Cpu6502Stats *st = calloc(1, sizeof(Cpu6502Stats));
    assert(cpu && st);
    HookLog hl = {0};
    cpu6502_init(cpu, test_hook, &hl);
    cpu6502_set_stats(cpu, st);

    /* $1000: LDA #$11; STA $1050; LDA $1050; STA $D400; JSR $1011; RTS
       $1011: LDA #$21; STA $D404; RTS */
    const uint8_t prog[] = {
        0xA9, 0x11,             /* 1000: LDA #$11 */
        0x8D, 0x50, 0x10,       /* 1002: STA $1050 */
        0xAD, 0x50, 0x10,       /* 1005: LDA $1050 */
        0x8D, 0x00, 0xD4,       /* 1008: STA $D400 */
        0x20, 0x11, 0x10,       /* 100B: JSR $1011 */
        0x60,                   /* 100E: RTS */
        0xEA, 0xEA,             /* 100F: NOP NOP */
        0xA9, 0x21,             /* 1011: LDA #$21 */
        0x8D, 0x04, 0xD4,       /* 1013: STA $D404 */
        0x60                    /* 1016: RTS */
    };
    memcpy(cpu->mem + 0x1000, prog, sizeof(prog));
    cpu6502_jsr(cpu, 0x1000, 1000);

    assert(st->exec_count[0x1000] == 1);
    assert(st->exec_count[0x1011] == 1);
    assert(st->exec_count[0x100F] == 0);
    assert(st->jump_target_count[0x1000] == 1);
    assert(st->jump_target_count[0x1011] == 1);
    assert(st->write_count[0x1050] == 1);
    assert(st->read_count[0x1050] == 1);
    /* Instruction fetches must NOT be counted as data reads */
    assert(st->read_count[0x1000] == 0);
    assert(st->read_count[0x1001] == 0);
    assert(hl.count == 2);
    assert(hl.addrs[0] == 0xD400 && hl.vals[0] == 0x11);
    assert(hl.addrs[1] == 0xD404 && hl.vals[1] == 0x21);

    free(st);
    free(cpu);
}

static void test_examples_and_cycle_script(void) {
    const char *files[] = {
        "examples/arp_beat.rslab",
        "examples/dual_sid_6ch.rslab",
        "examples/nessun_dorma_15v.rslab",
        "examples/pachelbel_canon_12v.rslab",
        "examples/stereo_groove.rslab",
        "examples/synthwave_patterns.rslab",
        "examples/vivaldi_winter_24v.rslab",
        "examples/ym2608_opna.rslab",
        "examples/ym2612_fm.rslab"
    };
    SoundRack *rack = calloc(1, sizeof(SoundRack));
    RslabScript *sc = calloc(1, sizeof(RslabScript));
    assert(rack && sc);
    char err[160] = {0};

    for (size_t i = 0; i < sizeof(files) / sizeof(files[0]); i++) {
        rack_init(rack, 44100.0);
        script_init(sc);
        assert(script_load_file(sc, rack, files[i], err, sizeof(err)));
        assert(sc->loaded && sc->num_blocks > 0);
        script_tick(sc, rack, 0.25);
    }

    /* Verify loading a 12-voice script then a 3-voice script (no chip= line) resets rack to 3 voices */
    assert(script_load_file(sc, rack, "examples/pachelbel_canon_12v.rslab", err, sizeof(err)));
    assert(rack_total_voices(rack) == 12);
    assert(script_load_file(sc, rack, "examples/arp_beat.rslab", err, sizeof(err)));
    assert(rack_total_voices(rack) == 3);

    rack_init(rack, 44100.0);
    script_init(sc);
    const char *cyc_txt =
        "chip = SID;\n"
        "clock_hz = 985248;\n"
        "loop_cycles = 19656;\n"
        "cycle(1000) { v1.freq = $045A; v1.ctrl = $21; }\n";
    assert(script_parse_text(sc, rack, cyc_txt, err, sizeof(err)));
    sc->loaded = true;
    sc->running = true;
    script_tick(sc, rack, 0.005);
    assert(rack->chips[0].sid.regs[0] == 0x5A);
    assert(rack->chips[0].sid.regs[1] == 0x04);
    assert(rack->chips[0].sid.regs[4] == 0x21);

    rack_init(rack, 44100.0);
    script_init(sc);
    const char *rel_txt =
        "chip = SID;\n"
        "clock_hz = 1000000;\n"
        "cycle(100) { v1.freq = A5 - 0.50Hz; v2.freq = C#4 + 1.25Hz; v1.pw = 50%; v2.pw = 25%; }\n"
        "+ cycle(1000) { v1.ctrl = $21; }\n"
        "+ milli(10) { v1.ctrl = $20; }\n";
    assert(script_parse_text(sc, rack, rel_txt, err, sizeof(err)));
    assert(sc->num_blocks == 3);
    assert(fabs(sc->blocks[0].trig_cycles - 100.0) < 1e-9);
    assert(fabs(sc->blocks[1].trig_cycles - 1100.0) < 1e-9);
    assert(fabs(sc->blocks[2].trig_cycles - 1100.0) < 1e-9);
    assert(fabs(sc->blocks[2].trig_milli - 10.0) < 1e-9);
    sc->loaded = true;
    sc->running = true;
    script_seek(sc, rack, 0.001);
    assert(rack->chips[0].sid.regs[2] == 0x00 && rack->chips[0].sid.regs[3] == 0x08);
    assert(rack->chips[0].sid.regs[9] == 0x00 && rack->chips[0].sid.regs[10] == 0x04);

    /* Verify loading a >256 KB .rslab file succeeds */
    const char *big_path = "/tmp/rslab_large_test.rslab";
    FILE *bf = fopen(big_path, "wb");
    assert(bf != NULL);
    fprintf(bf, "chip = SID;\nclock_hz = 985248;\n");
    for (int i = 0; i < 9000; i++) {
        fprintf(bf, "cycle(%d) { v1.freq = $045A; }\n", i * 100);
    }
    fclose(bf);
    rack_init(rack, 44100.0);
    uint32_t prev_gen = sc->doc_gen;
    script_init(sc);
    assert(sc->doc_gen > prev_gen);
    assert(script_load_file(sc, rack, big_path, err, sizeof(err)));
    assert(sc->loaded && sc->num_blocks == 9000);
    assert(sc->doc_gen > prev_gen + 1);
    remove(big_path);

    /* Verify 6502 RAM overflow stops cleanly with saved/lost percentage warning and attaches generated SID */
    rack_init(rack, 44100.0);
    script_init(sc);
    FILE *df = fopen("/tmp/rslab_dense_test.rslab", "wb");
    assert(df != NULL);
    fprintf(df, "chip = SID;\nclock_hz = 985248;\nloop_milli = 60000;\n");
    for (int f = 0; f < 3000; f++) {
        int val = (f % 200) + 1;
        fprintf(df, "milli(%d) { v1.freq_lo = %d; v1.freq_hi = %d; v2.freq_lo = %d; v2.freq_hi = %d; v3.freq_lo = %d; v3.freq_hi = %d; filter.cutoff = %d; }\n",
                f * 20, val, (val + 1) & 0xFF, (val + 2) & 0xFF, (val + 3) & 0xFF, (val + 4) & 0xFF, (val + 5) & 0xFF, val * 8);
    }
    fclose(df);
    assert(script_load_file(sc, rack, "/tmp/rslab_dense_test.rslab", err, sizeof(err)));
    remove("/tmp/rslab_dense_test.rslab");
    char warn[256] = {0};
    double saved_pct = 100.0;
    uint8_t *gen_bytes = NULL;
    size_t gen_len = 0;
    assert(sidfile_build_from_script(sc, "Dense", "Test", &gen_bytes, &gen_len, &saved_pct,
                                     warn, sizeof(warn), err, sizeof(err)));
    assert(gen_bytes != NULL && gen_len > 0x7C + 128 && gen_len <= 0x7C + 128 + 49003);
    assert(saved_pct > 0.0 && saved_pct < 100.0);
    assert(strstr(warn, "saved") != NULL && strstr(warn, "lost") != NULL);
    free(gen_bytes);
    assert(sidfile_attach_generated_sid(sc, warn, sizeof(warn)));
    assert(sc->sid_raw != NULL && sc->sid_raw_len == gen_len);
    assert(strstr(sc->sid_warning, "lost") != NULL);

    script_init(sc);
    free(sc);
    free(rack);
}

static void test_sid_roundtrip_and_disasm(void) {
    SoundRack *rack = calloc(1, sizeof(SoundRack));
    RslabScript *sc = calloc(1, sizeof(RslabScript));
    assert(rack && sc);
    rack_init(rack, 44100.0);
    script_init(sc);

    char err[160] = {0};
    const char *src =
        "chip = SID;\n"
        "bpm = 120;\n"
        "loop_beats = 1;\n"
        "beat(0) { vol = 15; v1.wave = SAW; v1.freq = A4; v1.gate = ON; }\n"
        "beat(0.5) { v1.gate = OFF; }\n";
    assert(script_parse_text(sc, rack, src, err, sizeof(err)));
    sc->loaded = true;

    const char *sid_path = "/tmp/rslab_test_roundtrip.sid";
    const char *wav_path = "/tmp/rslab_test_roundtrip.wav";
    assert(sidfile_export_from_script(sc, sid_path, "Test", "Suite", err, sizeof(err)));
    assert(sidfile_export_wav(sc, rack, wav_path, err, sizeof(err)));

    FILE *wf = fopen(wav_path, "rb");
    assert(wf != NULL);
    uint8_t whdr[12];
    assert(fread(whdr, 1, 12, wf) == 12);
    fclose(wf);
    assert(memcmp(whdr, "RIFF", 4) == 0 && memcmp(whdr + 8, "WAVE", 4) == 0);

    char *rslab_out = NULL;
    SidFileInfo info;
    Cpu6502Stats *stats = calloc(1, sizeof(Cpu6502Stats));
    assert(stats != NULL);
    assert(sidfile_import_cycles_to_rslab(sid_path, 0, 2, &rslab_out, &info, stats, err, sizeof(err)));
    assert(rslab_out != NULL);
    assert(strstr(rslab_out, "cycle(") != NULL);
    assert(strstr(rslab_out, "// Bytecode stats:") != NULL);

    uint8_t *raw = NULL;
    size_t raw_len = 0;
    assert(fileio_read_bytes(sid_path, &raw, &raw_len));
    DisasmListing dis;
    assert(cpu6502_disasm_sid(raw, raw_len, stats, &dis));
    assert(dis.count > 5);
    bool saw_org = false, saw_init = false;
    for (int i = 0; i < dis.count; i++) {
        if (strncmp(dis.lines[i], "  .ORG", 6) == 0) saw_org = true;
        if (strncmp(dis.lines[i], "init:", 5) == 0) saw_init = true;
    }
    assert(saw_org && saw_init);

    cpu6502_disasm_free(&dis);
    free(raw);
    free(stats);
    free(rslab_out);
    remove(sid_path);
    remove(wav_path);

    script_init(sc);
    free(sc);
    free(rack);
}

static void test_sid_header_inspector(void) {
    uint8_t bad[16] = "NOTASIDFILE1234";
    char *rep = NULL;
    char warn[256] = {0};
    assert(!sidfile_inspect_header(bad, sizeof(bad), NULL, &rep, warn, sizeof(warn)));
    assert(rep != NULL && warn[0] != '\0');
    free(rep);

    uint8_t rsid[0x80];
    memset(rsid, 0, sizeof(rsid));
    memcpy(rsid, "RSID", 4);
    rsid[0x05] = 2;       /* version 2 */
    rsid[0x07] = 0x7C;    /* dataOffset */
    rsid[0x0F] = 1;       /* songs = 1 */
    rsid[0x11] = 1;       /* startSong = 1 */
    rsid[0x77] = 0x16;    /* PAL + 6581 + BASIC flag */
    rsid[0x7C] = 0x01;    /* LE load = $0801 */
    rsid[0x7D] = 0x08;
    SidFileInfo info;
    assert(!sidfile_inspect_header(rsid, sizeof(rsid), &info, &rep, warn, sizeof(warn)));
    assert(strstr(warn, "playAddress=0") != NULL);
    assert(strstr(warn, "C64 BASIC") != NULL);
    assert(strstr(rep, "RSID (v2)") != NULL);
    free(rep);
}

static void test_instrument_bank_and_audition(void) {
    InstrumentBank bank;
    instr_bank_init(&bank);
    assert(bank.count >= 6);
    assert(strcmp(bank.items[0].id, "twin_violins") == 0);
    assert(bank.items[0].unit_count == 2);
    assert(strcmp(bank.items[1].id, "hybrid_bell_pad") == 0);
    assert(bank.items[1].units[0].kind == INSTR_UNIT_FM);
    assert(bank.items[1].units[1].kind == INSTR_UNIT_SUBTRACTIVE);
    assert(bank.items[1].units[1].delay_ms > 0);

    char rslab[2048];
    int len = instr_format_rslab(&bank.items[1], rslab, sizeof(rslab));
    assert(len > 50);
    assert(strstr(rslab, "instrument \"hybrid_bell_pad\"") != NULL);
    assert(strstr(rslab, "kind   = FM;") != NULL);
    assert(strstr(rslab, "kind   = SUBTRACTIVE;") != NULL);
    assert(strstr(rslab, "delay  = 24ms;") != NULL);

    assert(instr_fm_op_is_carrier(4, 1) && instr_fm_op_is_carrier(4, 3));
    assert(!instr_fm_op_is_carrier(4, 0) && !instr_fm_op_is_carrier(4, 2));

    SoundRack *rack = calloc(1, sizeof(SoundRack));
    assert(rack != NULL);
    rack_init(rack, 44100.0);
    InstrAuditionState aud;
    memset(&aud, 0, sizeof(aud));
    instr_audition_note_on(&aud, rack, &bank.items[1], 60, 110, 1000, 500);
    assert(rack->num_chips == 2); /* Auto-configured hybrid SID + YM2612 */
    instr_audition_tick(&aud, rack, 1030); /* Triggers delayed unit 2 */

    float buf[512 * 2];
    rack_render_stereo(rack, buf, 512);
    float peak = 0.0f;
    for (int i = 0; i < 1024; i++) {
        float a = fabsf(buf[i]);
        if (a > peak) peak = a;
    }
    assert(peak > 0.01f);

    instr_audition_stop_all(&aud, rack);
    free(rack);
}

int main(void) {
    printf("Running retro-sound-lab test suite...\n");
    RUN_TEST(test_sid_synth_and_silence);
    RUN_TEST(test_rack_configs_and_silence);
    RUN_TEST(test_cpu6502_stats_and_exec);
    RUN_TEST(test_examples_and_cycle_script);
    RUN_TEST(test_sid_roundtrip_and_disasm);
    RUN_TEST(test_sid_header_inspector);
    RUN_TEST(test_instrument_bank_and_audition);
    printf("All %d tests passed.\n", tests_run);
    return 0;
}
