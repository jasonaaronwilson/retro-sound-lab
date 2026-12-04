#ifndef GUI_H
#define GUI_H

#include "rack.h"
#include "cli.h"
#include <SDL2/SDL.h>
#include <stdbool.h>

typedef struct {
    SDL_Window   *window;
    SDL_Renderer *renderer;

    /* Interactive UI state */
    bool cmd_focused;
    char cmd_input[200];
    int  cmd_cursor;
    char status_msg[200];

    /* Piano state */
    int  active_piano_midi; /* -1 if none */
    int  mouse_piano_midi;  /* -1 if none */
    int  active_voice;      /* 0..23 for keyboard playing */
    int  voice_bank;        /* 0..N (shows voices bank*3 .. bank*3+2) */

    /* Spectrum analyzer smoothing */
    #define GUI_SPEC_BARS 64
    float spec_smooth[GUI_SPEC_BARS];
    float spec_peak[GUI_SPEC_BARS];

    /* Timeline scrubber drag state */
    bool scrubbing;

    /* Modal file load dialog (*.rslab, *.sid) */
    bool load_dialog_open;
    char browser_dir[512];
    int  browser_count;
    int  browser_scroll;
    int  browser_sel;
    struct {
        char name[128];
        bool is_dir;
    } browser_entries[256];
} GuiState;

bool gui_init(GuiState *gui);
void gui_destroy(GuiState *gui);

/* Handle one SDL event; returns false if user closed window */
bool gui_handle_event(GuiState *gui, const SDL_Event *ev, CliContext *cli);

/* Render full frame (acquires cli->lock briefly to snapshot state) */
void gui_render(GuiState *gui, CliContext *cli);

#endif /* GUI_H */
