#ifndef FILEIO_H
#define FILEIO_H

#include "rack.h"
#include "script.h"
#include <stddef.h>
#include <stdint.h>
#include <stdbool.h>

typedef struct {
    char     magic[5];      /* "PSID" or "RSID" */
    uint16_t version;
    uint16_t songs;
    uint16_t start_song;
    char     name[33];
    char     author[33];
    char     released[33];
    bool     is_ntsc;
    uint16_t second_sid_addr; /* 0 if single SID */
    bool     loop_detected;
    char     loop_method[32];
    int      intro_frames;
    int      loop_frames;
    int      total_frames;
    int      fps;
} SidFileInfo;

/*
 * Read an HVSC .sid (PSID/RSID) file, emulate its 6502 init/play routines for
 * `seconds` seconds (default 60 if <= 0), and convert the captured SID
 * register writes into an allocated .rslab script string (`*out_rslab`).
 * Caller must free(*out_rslab).
 */
bool sidfile_import_to_rslab(
    const char *path,
    int song_num,           /* 1-based; <=0 uses header start_song */
    int seconds,            /* capture duration; <=0 defaults to 60 */
    char **out_rslab,
    SidFileInfo *out_info,
    Cpu6502Stats *out_stats,
    char *err_buf,
    int err_len
);

/*
 * Cycle-exact .sid importer (2-instruction NOP/MOV model):
 * captures every SID register write at its exact 6502 cycle timestamp and emits
 * cycle(N) { ... } blocks in .rslab format.
 */
bool sidfile_import_cycles_to_rslab(
    const char *path,
    int song_num,
    int seconds,
    char **out_rslab,
    SidFileInfo *out_info,
    Cpu6502Stats *out_stats,
    char *err_buf,
    int err_len
);

/*
 * Dispatch between cycle-exact (default) and frame-sampled (when
 * RSLAB_SAMPLE_FRAMES=true) .sid import.
 */
bool sidfile_use_sample_frames(void);
bool sidfile_import_auto_to_rslab(
    const char *path,
    int song_num,
    int seconds,
    char **out_rslab,
    SidFileInfo *out_info,
    Cpu6502Stats *out_stats,
    char *err_buf,
    int err_len
);

/*
 * Build a PSID v2 .sid binary in memory from a RSLAB Script (.rslab) (50 Hz PAL).
 * Stops if 6502 event RAM ($1080..$CFF8) fills up and populates warn_buf with
 * saved vs. lost loop percentage.
 */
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
);

/*
 * Generate and attach an in-memory PSID v2 .sid binary to an already-loaded
 * RSLAB Script so the 6502 disassembly/memory map/header views stay populated.
 */
bool sidfile_attach_generated_sid(RslabScript *sc, char *warn_buf, int warn_len);

/*
 * Export a RSLAB Script (.rslab) as a standard PSID v2 .sid file (50 Hz PAL).
 */
bool sidfile_export_from_script(
    const RslabScript *sc,
    const char *out_path,
    const char *title,
    const char *author,
    char *err_buf,
    int err_len
);

/*
 * Export a RSLAB Script + SoundRack offline as a 44100 Hz 16-bit Stereo PCM .wav file.
 */
bool sidfile_export_wav(
    const RslabScript *sc,
    const SoundRack *rack_template,
    const char *out_path,
    char *err_buf,
    int err_len
);

/* Read raw file bytes into a malloc'd buffer */
bool fileio_read_bytes(const char *path, uint8_t **out_buf, size_t *out_len);

/*
 * Inspect raw .sid bytes and format a human-readable header report (*out_report,
 * caller must free) plus a concise warning string in warn_buf if malformed or
 * using unemulated features (e.g. RSID/IRQ, MUS, BASIC, overflow).
 */
bool sidfile_inspect_header(
    const uint8_t *buf,
    size_t len,
    SidFileInfo *out_info,
    char **out_report,
    char *warn_buf,
    int warn_len
);

/*
 * Read a .vgz (gzipped VGM) or .vgm file (YM2612 + SN76489 PSG) and convert
 * it into an allocated .rslab script string (`*out_rslab`).
 * Caller must free(*out_rslab).
 */
bool vgmfile_import_to_rslab(
    const char *path,
    int seconds,
    char **out_rslab,
    char *out_title,
    int title_len,
    char *err_buf,
    int err_len
);

#endif /* FILEIO_H */
