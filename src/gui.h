#ifndef GUI_H
#define GUI_H

#include "rack.h"
#include "cli.h"
#include "cpu6502.h"
#include "midi.h"
#include "instrument.h"
#include <SDL2/SDL.h>
#include <stdbool.h>

typedef enum {
    GUI_MODE_VISUAL = 0,
    GUI_MODE_RACK,
    GUI_MODE_ANALYSIS,
    GUI_MODE_CREATE,
    GUI_MODE_CONSOLE,
    GUI_MODE_INSTR
} GuiMode;

typedef enum {
    JAM_IDLE = 0,
    JAM_LEADIN,
    JAM_RECORDING
} JamState;

typedef struct {
    double  beat;
    int     voice;
    uint8_t midi_note;
    bool    gate_on;
    bool    is_drum;
    uint8_t velocity;
} JamEvent;

#define GUI_MAX_JAM_TRACKS 6
#define GUI_MAX_TRACK_EVENTS 512

typedef struct {
    bool     used;
    int      instr;      /* Index into GuiState::instr_bank */
    bool     muted;
    bool     solo;
    int      event_count;
    JamEvent events[GUI_MAX_TRACK_EVENTS];
} JamTrack;

typedef struct {
    SDL_Window   *window;
    SDL_Renderer *renderer;
    int           win_w;
    int           win_h;

    /* Top-level workspace mode */
    GuiMode mode;

    /* Interactive UI state */
    bool cmd_focused;
    char cmd_input[200];
    int  cmd_cursor;
    char cmd_log[32][120];
    int  cmd_log_count;
    char status_msg[200];

    /* Active voice for UI */
    int  active_voice;      /* 0..23 */
    int  voice_bank;        /* 0..N (shows voices bank*3 .. bank*3+2) */
    int  scope_voice;       /* -1 = MIX (L/R), 0..23 = single voice scope */

    /* Spectrum analyzer smoothing */
    #define GUI_SPEC_BARS 64
    float spec_smooth[GUI_SPEC_BARS];
    float spec_peak[GUI_SPEC_BARS];

    /* Timeline scrubber drag state */
    bool scrubbing;

    /* Modal file load / directory picker dialog (*.rslab, *.sid) */
    bool load_dialog_open;
    bool pick_dir_mode;
    char browser_dir[512];
    int  browser_count;
    int  browser_scroll;
    int  browser_sel;
    struct {
        char name[128];
        bool is_dir;
    } browser_entries[256];

    /* Modal save / export dialog (.rslab, .sid, .wav, .asm) */
    bool save_dialog_open;
    bool save_is_export;    /* false=Save, true=Export .sid/.wav */
    bool save_is_listing;   /* true=Save dis_listing (DIS or SCR) */
    int  export_format;     /* 0=.sid, 1=.wav */
    char save_dir[512];
    char save_filename[128];
    bool confirm_overwrite_open;
    char confirm_overwrite_path[768];
    bool confirm_reload_open;
    char confirm_reload_path[768];
    int  edit_pid;
    char edit_pending_path[768];

    /* Modal SID+ Register Detail popup (from Rack register map click) */
    bool          reg_detail_open;
    int           reg_detail_chip;
    int           reg_detail_reg;

    /* Modal SID Header & Malformed-Warning popup */
    bool          hdr_dialog_open;

    /* Modal Register Inspector (SID+ map) popup */
    bool          reg_dialog_open;

    /* Modal Voice Editor & Presets popup */
    bool          voice_dialog_open;
    int           ve_voice;
    int           ve_note_midi;
    uint8_t       ve_wave;
    uint16_t      ve_pw;
    uint8_t       ve_attack;
    uint8_t       ve_decay;
    uint8_t       ve_sustain;
    uint8_t       ve_release;
    bool          ve_sync;
    bool          ve_ring;
    bool          ve_filter;
    uint8_t       ve_pan;
    bool          ve_playing;

    /* Modal 6502 disassembly / RSLAB Script viewer dialog & docked Analysis panes */
    bool          dis_dialog_open;
    bool          dis_is_script;
    char          dis_title[64];
    int           dis_scroll;
    DisasmListing dis_listing;
    int           scr_scroll;
    DisasmListing scr_listing;
    uint32_t      cached_doc_gen;
    bool          analysis_sample_frames;
    int           analysis_window;
    int           analysis_view; /* 0=RSLAB Script, 1=6502 Assembly, 2=Score */

    /* Score / Piano-Roll timeline cache */
    struct ScoreNote *score_notes;
    int           score_count;
    int           score_voices;
    double        score_bpm;
    double        score_window_sec;
    bool          score_sheet_mode;
    int           hover_voice;

    /* RSlab time-point register inspector (Analysis -> RslabScript) */
    double        inspect_time_sec;
    int           inspect_chip;
    bool          inspect_valid;
    ChipType      inspect_chip_type;
    uint8_t       inspect_regs[33];
    int           scr_selected_line;

    /* Player quick browser scroll & live register map chip selector */
    int           quick_scroll;
    int           live_chip;

    /* Create mode: interactive filter drag + 16-step sequencer + MIDI Jam */
    bool          filter_drag_fc;
    bool          filter_drag_res;
    bool          seq_playing;
    int           seq_bpm;
    int           seq_step;
    uint32_t      seq_last_tick_ms;
    uint8_t       seq_gate[3][16];
    uint8_t       seq_note[3][16];

    MidiState     midi;
    int           midi_voice_note[24];
    uint32_t      midi_voice_age[24];
    uint32_t      midi_note_seq;
    char          midi_last_note[24];
    JamState      jam_state;
    bool          jam_metronome;
    bool          jam_leadin;
    uint32_t      jam_start_ms;
    int           jam_leadin_step;
    int           jam_metro_beat;
    #define GUI_MAX_JAM_EVENTS 1024
    JamEvent      jam_events[GUI_MAX_JAM_EVENTS];
    int           jam_event_count;
    uint8_t       jam_rec_pad_ch;
    uint8_t       jam_rec_pad_note;
    bool          jam_rec_pad_learn;
    int           jam_cur_instr;
    int           jam_arm_track;  /* -1 = auto next free slot, 0..5 = target track */
    bool          jam_del_note_mode;
    JamTrack      jam_tracks[GUI_MAX_JAM_TRACKS];

    /* Instrument Design Tab state */
    InstrumentBank     instr_bank;
    InstrAuditionState instr_audition;
    int                instr_sel;
    int                instr_unit_sel;
    int                instr_oct;
    int                instr_held_note;
    bool               instr_id_focused;
    int                instr_code_scroll;
} GuiState;

bool gui_init(GuiState *gui);
void gui_destroy(GuiState *gui);

/* Handle one SDL event; returns false if user closed window */
bool gui_handle_event(GuiState *gui, const SDL_Event *ev, CliContext *cli);

/* Render full frame (acquires cli->lock briefly to snapshot state) */
void gui_render(GuiState *gui, CliContext *cli);

#endif /* GUI_H */
