#include "gui.h"
#include "font8x8.h"
#include <stdio.h>
#include <string.h>
#include <math.h>

#define WIN_W 1040
#define WIN_H 768

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Retro C64-inspired palette */
typedef struct { uint8_t r, g, b, a; } Color;
static const Color C_BG       = { 18,  20,  38, 255};
static const Color C_PANEL    = { 28,  32,  58, 255};
static const Color C_BORDER   = { 68,  76, 132, 255};
static const Color C_TEXT     = {215, 224, 245, 255};
static const Color C_DIM      = {120, 130, 170, 255};
static const Color C_CYAN     = { 72, 224, 240, 255};
static const Color C_MAGENTA  = {235,  95, 210, 255};
static const Color C_GREEN    = { 80, 230, 130, 255};
static const Color C_AMBER    = {245, 190,  65, 255};
static const Color C_ACCENT   = { 60,  75, 145, 255};

static void set_col(SDL_Renderer *r, Color c) {
    SDL_SetRenderDrawColor(r, c.r, c.g, c.b, c.a);
}

static void fill_rect(SDL_Renderer *r, int x, int y, int w, int h, Color c) {
    SDL_Rect rc = {x, y, w, h};
    set_col(r, c);
    SDL_RenderFillRect(r, &rc);
}

static void draw_rect(SDL_Renderer *r, int x, int y, int w, int h, Color c) {
    SDL_Rect rc = {x, y, w, h};
    set_col(r, c);
    SDL_RenderDrawRect(r, &rc);
}

static void draw_char(SDL_Renderer *r, int x, int y, char ch, Color c, int scale) {
    if (ch < 32 || ch > 126) ch = '?';
    const uint8_t *glyph = font8x8_basic[ch - 32];
    set_col(r, c);
    for (int row = 0; row < 8; row++) {
        uint8_t bits = glyph[row];
        for (int col = 0; col < 8; col++) {
            if ((bits >> col) & 1) {
                if (scale == 1) {
                    SDL_RenderDrawPoint(r, x + col, y + row);
                } else {
                    SDL_Rect px = {x + col * scale, y + row * scale, scale, scale};
                    SDL_RenderFillRect(r, &px);
                }
            }
        }
    }
}

static void draw_text(SDL_Renderer *r, int x, int y, const char *s, Color c, int scale) {
    int cx = x;
    while (*s) {
        draw_char(r, cx, y, *s, c, scale);
        cx += 8 * scale;
        s++;
    }
}

static bool pt_in(int px, int py, int x, int y, int w, int h) {
    return px >= x && px < x + w && py >= y && py < y + h;
}

/* Piano key layout: 2 octaves C3 (MIDI 48) .. B4 (MIDI 71) */
static const int white_semis[7] = {0, 2, 4, 5, 7, 9, 11};
static const int black_semis[7] = {1, 3, -1, 6, 8, 10, -1};

static void trigger_piano_note(CliContext *cli, int voice, int midi, bool gate_on) {
    SDL_LockMutex(cli->lock);
    int b = voice * 7;
    if (gate_on) {
        double hz = 440.0 * pow(2.0, (midi - 69) / 12.0);
        sid_set_voice_freq_hz(cli->sid, voice, hz);
        uint8_t ctrl = cli->sid->regs[b + 4];
        if ((ctrl & 0xF0) == 0) ctrl |= SID_CTRL_PULSE;
        sid_poke(cli->sid, (uint16_t)(b + 4), ctrl | SID_CTRL_GATE);
    } else {
        uint8_t ctrl = cli->sid->regs[b + 4];
        sid_poke(cli->sid, (uint16_t)(b + 4), ctrl & ~SID_CTRL_GATE);
    }
    SDL_UnlockMutex(cli->lock);
}

static int piano_hit_test(int mx, int my) {
    const int px = 16, py = 618, pw = 1008, ph = 84;
    if (!pt_in(mx, my, px, py, pw, ph)) return -1;

    int num_white = 14;
    int ww = pw / num_white;
    int bw = (ww * 6) / 10;
    int bh = (ph * 6) / 10;

    /* Check black keys first (on top) */
    if (my < py + bh) {
        for (int i = 0; i < num_white - 1; i++) {
            int oct = i / 7;
            int step = i % 7;
            if (black_semis[step] >= 0) {
                int bx = px + (i + 1) * ww - bw / 2;
                if (pt_in(mx, my, bx, py, bw, bh)) {
                    return 48 + oct * 12 + black_semis[step];
                }
            }
        }
    }

    int wi = (mx - px) / ww;
    if (wi >= 0 && wi < num_white) {
        int oct = wi / 7;
        int step = wi % 7;
        return 48 + oct * 12 + white_semis[step];
    }
    return -1;
}

static int key_to_midi(SDL_Keycode sym) {
    switch (sym) {
        /* Lower octave C3..B3 */
        case SDLK_z: return 48; case SDLK_s: return 49;
        case SDLK_x: return 50; case SDLK_d: return 51;
        case SDLK_c: return 52;
        case SDLK_v: return 53; case SDLK_g: return 54;
        case SDLK_b: return 55; case SDLK_h: return 56;
        case SDLK_n: return 57; case SDLK_j: return 58;
        case SDLK_m: return 59;
        /* Upper octave C4..B4 */
        case SDLK_q: return 60; case SDLK_2: return 61;
        case SDLK_w: return 62; case SDLK_3: return 63;
        case SDLK_e: return 64;
        case SDLK_r: return 65; case SDLK_5: return 66;
        case SDLK_t: return 67; case SDLK_6: return 68;
        case SDLK_y: return 69; case SDLK_7: return 70;
        case SDLK_u: return 71;
        default: return -1;
    }
}

bool gui_init(GuiState *gui) {
    memset(gui, 0, sizeof(*gui));
    gui->active_piano_midi = -1;
    gui->mouse_piano_midi = -1;
    gui->active_voice = 0;
    snprintf(gui->status_msg, sizeof(gui->status_msg),
             "Ready! Play keys (Z-M / Q-U), click UI, or type POKE commands below or in terminal.");

    gui->window = SDL_CreateWindow(
        "Retro Sound Lab - Stereo SID+ ($D400-$D420)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        WIN_W, WIN_H, SDL_WINDOW_SHOWN
    );
    if (!gui->window) return false;

    gui->renderer = SDL_CreateRenderer(
        gui->window, -1, SDL_RENDERER_ACCELERATED | SDL_RENDERER_PRESENTVSYNC
    );
    if (!gui->renderer) {
        gui->renderer = SDL_CreateRenderer(gui->window, -1, SDL_RENDERER_SOFTWARE);
    }
    if (!gui->renderer) return false;

    SDL_StartTextInput();
    return true;
}

void gui_destroy(GuiState *gui) {
    SDL_StopTextInput();
    if (gui->renderer) SDL_DestroyRenderer(gui->renderer);
    if (gui->window) SDL_DestroyWindow(gui->window);
}

bool gui_handle_event(GuiState *gui, const SDL_Event *ev, CliContext *cli) {
    if (ev->type == SDL_QUIT ||
        (ev->type == SDL_WINDOWEVENT && ev->window.event == SDL_WINDOWEVENT_CLOSE)) {
        SDL_LockMutex(cli->lock);
        *cli->quit_flag = true;
        SDL_UnlockMutex(cli->lock);
        return false;
    }

    if (ev->type == SDL_TEXTINPUT && gui->cmd_focused) {
        const char *txt = ev->text.text;
        size_t cur_len = strlen(gui->cmd_input);
        size_t add_len = strlen(txt);
        if (cur_len + add_len < sizeof(gui->cmd_input) - 1) {
            strcat(gui->cmd_input, txt);
            gui->cmd_cursor = (int)strlen(gui->cmd_input);
        }
        return true;
    }

    if (ev->type == SDL_KEYDOWN) {
        SDL_Keycode sym = ev->key.keysym.sym;
        if (ev->key.repeat) return true;

        if (sym == SDLK_ESCAPE) {
            SDL_LockMutex(cli->lock);
            *cli->quit_flag = true;
            SDL_UnlockMutex(cli->lock);
            return false;
        }

        if (gui->cmd_focused) {
            if (sym == SDLK_BACKSPACE) {
                int len = (int)strlen(gui->cmd_input);
                if (len > 0) gui->cmd_input[len - 1] = '\0';
            } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                if (gui->cmd_input[0]) {
                    char reply[200];
                    bool cont = cli_execute(cli, gui->cmd_input, reply, sizeof(reply));
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
                    gui->cmd_input[0] = '\0';
                    if (!cont) return false;
                }
            }
            return true;
        }

        /* Global shortcuts when command bar not focused */
        if (sym == SDLK_RETURN || sym == SDLK_SLASH || sym == SDLK_COLON || sym == SDLK_TAB) {
            gui->cmd_focused = true;
            return true;
        }
        if (sym == SDLK_SPACE) {
            SDL_LockMutex(cli->lock);
            if (cli->sid->demo_playing) sid_demo_stop(cli->sid);
            else sid_demo_start(cli->sid);
            bool playing = cli->sid->demo_playing;
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Demo: %s", playing ? "PLAYING" : "STOPPED");
            return true;
        }
        if (sym == SDLK_1 || sym == SDLK_KP_1) { gui->active_voice = 0; return true; }
        if (sym == SDLK_F1) { gui->active_voice = 0; return true; }
        if (sym == SDLK_F2) { gui->active_voice = 1; return true; }
        if (sym == SDLK_F3) { gui->active_voice = 2; return true; }

        int midi = key_to_midi(sym);
        if (midi >= 0) {
            gui->active_piano_midi = midi;
            trigger_piano_note(cli, gui->active_voice, midi, true);
        }
    }

    if (ev->type == SDL_KEYUP && !gui->cmd_focused) {
        int midi = key_to_midi(ev->key.keysym.sym);
        if (midi >= 0 && midi == gui->active_piano_midi) {
            trigger_piano_note(cli, gui->active_voice, midi, false);
            gui->active_piano_midi = -1;
        }
    }

    if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
        int mx = ev->button.x, my = ev->button.y;

        /* Command bar focus */
        gui->cmd_focused = pt_in(mx, my, 16, 712, 1008, 24);

        /* Header buttons */
        if (pt_in(mx, my, 540, 8, 130, 24)) {
            SDL_LockMutex(cli->lock);
            bool next = !sid_is_stereo(cli->sid);
            sid_set_stereo(cli->sid, next);
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Stereo: %s", next ? "ON" : "OFF");
            return true;
        }
        if (pt_in(mx, my, 680, 8, 110, 24)) {
            SDL_LockMutex(cli->lock);
            if (cli->sid->demo_playing) sid_demo_stop(cli->sid);
            else sid_demo_start(cli->sid);
            bool playing = cli->sid->demo_playing;
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Demo: %s", playing ? "PLAYING" : "STOPPED");
            return true;
        }
        if (pt_in(mx, my, 800, 8, 70, 24)) {
            SDL_LockMutex(cli->lock);
            sid_reset(cli->sid);
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Chip reset.");
            return true;
        }
        /* Vol - / + */
        if (pt_in(mx, my, 960, 8, 24, 24)) {
            SDL_LockMutex(cli->lock);
            uint8_t v = cli->sid->regs[0x18] & 0x0F;
            if (v > 0) v--;
            sid_poke(cli->sid, 0x18, (cli->sid->regs[0x18] & 0xF0) | v);
            SDL_UnlockMutex(cli->lock);
            return true;
        }
        if (pt_in(mx, my, 992, 8, 24, 24)) {
            SDL_LockMutex(cli->lock);
            uint8_t v = cli->sid->regs[0x18] & 0x0F;
            if (v < 15) v++;
            sid_poke(cli->sid, 0x18, (cli->sid->regs[0x18] & 0xF0) | v);
            SDL_UnlockMutex(cli->lock);
            return true;
        }

        /* Preset buttons (x=548..1016, y=72..126) */
        for (int p = 0; p < PRESET_COUNT; p++) {
            int col = p % 4;
            int row = p / 4;
            int bx = 548 + col * 118;
            int by = 74 + row * 28;
            if (pt_in(mx, my, bx, by, 112, 22)) {
                SDL_LockMutex(cli->lock);
                sid_demo_stop(cli->sid);
                sid_load_preset(cli->sid, (SidPreset)p);
                SDL_UnlockMutex(cli->lock);
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Loaded preset: %s", sid_preset_name((SidPreset)p));
                return true;
            }
        }

        /* Filter LP/BP/HP toggles */
        const uint8_t fbits[3] = {SID_FILT_LP, SID_FILT_BP, SID_FILT_HP};
        for (int i = 0; i < 3; i++) {
            if (pt_in(mx, my, 548 + i * 44, 158, 38, 20)) {
                SDL_LockMutex(cli->lock);
                sid_poke(cli->sid, 0x18, cli->sid->regs[0x18] ^ fbits[i]);
                SDL_UnlockMutex(cli->lock);
                return true;
            }
        }
        /* Filter voice route toggles F1/F2/F3 */
        for (int i = 0; i < 3; i++) {
            if (pt_in(mx, my, 700 + i * 36, 158, 30, 20)) {
                SDL_LockMutex(cli->lock);
                sid_poke(cli->sid, 0x17, cli->sid->regs[0x17] ^ (1 << i));
                SDL_UnlockMutex(cli->lock);
                return true;
            }
        }

        /* Voice panels (y=200..360) */
        for (int v = 0; v < 3; v++) {
            int vx = 16 + v * 340;
            int vy = 200;
            if (!pt_in(mx, my, vx, vy, 328, 160)) continue;

            /* Click header to select active keyboard voice */
            if (pt_in(mx, my, vx, vy, 328, 26)) {
                gui->active_voice = v;
                return true;
            }

            /* Waveform badges */
            const uint8_t wbits[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
            for (int w = 0; w < 4; w++) {
                if (pt_in(mx, my, vx + 12 + w * 46, vy + 52, 40, 20)) {
                    SDL_LockMutex(cli->lock);
                    uint16_t addr = (uint16_t)(v * 7 + 4);
                    sid_poke(cli->sid, addr, cli->sid->regs[addr] ^ wbits[w]);
                    SDL_UnlockMutex(cli->lock);
                    return true;
                }
            }

            /* Flag badges: GATE, SYNC, RING */
            const uint8_t cbits[3] = {SID_CTRL_GATE, SID_CTRL_SYNC, SID_CTRL_RING};
            for (int c = 0; c < 3; c++) {
                if (pt_in(mx, my, vx + 12 + c * 56, vy + 78, 50, 20)) {
                    SDL_LockMutex(cli->lock);
                    uint16_t addr = (uint16_t)(v * 7 + 4);
                    sid_poke(cli->sid, addr, cli->sid->regs[addr] ^ cbits[c]);
                    SDL_UnlockMutex(cli->lock);
                    return true;
                }
            }

            /* Pan slider (vx+12..vx+182, vy+132..152) */
            if (pt_in(mx, my, vx + 12, vy + 130, 170, 24)) {
                int rel = mx - (vx + 12);
                int pan = (rel * 255) / 169;
                if (pan < 0) pan = 0; if (pan > 255) pan = 255;
                SDL_LockMutex(cli->lock);
                sid_set_pan(cli->sid, v, (uint8_t)pan);
                SDL_UnlockMutex(cli->lock);
                return true;
            }
        }

        /* Piano click */
        int midi = piano_hit_test(mx, my);
        if (midi >= 0) {
            gui->mouse_piano_midi = midi;
            trigger_piano_note(cli, gui->active_voice, midi, true);
            return true;
        }
    }

    if (ev->type == SDL_MOUSEBUTTONUP && ev->button.button == SDL_BUTTON_LEFT) {
        if (gui->mouse_piano_midi >= 0) {
            trigger_piano_note(cli, gui->active_voice, gui->mouse_piano_midi, false);
            gui->mouse_piano_midi = -1;
        }
    }

    return true;
}

void gui_render(GuiState *gui, CliContext *cli) {
    /* Snapshot chip state quickly under mutex */
    SidChip snap;
    SDL_LockMutex(cli->lock);
    snap = *cli->sid;
    SDL_UnlockMutex(cli->lock);

    SDL_Renderer *r = gui->renderer;
    set_col(r, C_BG);
    SDL_RenderClear(r);

    bool stereo = sid_is_stereo(&snap);
    uint8_t vol = snap.regs[0x18] & 0x0F;

    /* 1. Top Header Bar */
    fill_rect(r, 0, 0, WIN_W, 38, C_PANEL);
    draw_rect(r, 0, 38, WIN_W, 1, C_BORDER);
    draw_text(r, 16, 12, "RETRO SOUND LAB // STEREO SID+ ($D400-$D420)", C_CYAN, 1);

    /* Stereo button */
    fill_rect(r, 540, 8, 130, 24, stereo ? (Color){24, 95, 55, 255} : (Color){105, 75, 20, 255});
    draw_rect(r, 540, 8, 130, 24, stereo ? C_GREEN : C_AMBER);
    draw_text(r, 552, 16, stereo ? "STEREO: ON" : "STEREO: OFF", C_TEXT, 1);

    /* Demo button */
    fill_rect(r, 680, 8, 110, 24, snap.demo_playing ? (Color){120, 35, 95, 255} : C_ACCENT);
    draw_rect(r, 680, 8, 110, 24, snap.demo_playing ? C_MAGENTA : C_BORDER);
    draw_text(r, 692, 16, snap.demo_playing ? "DEMO: STOP" : "DEMO: PLAY", C_TEXT, 1);

    /* Reset button */
    fill_rect(r, 800, 8, 70, 24, C_ACCENT);
    draw_rect(r, 800, 8, 70, 24, C_BORDER);
    draw_text(r, 815, 16, "RESET", C_TEXT, 1);

    /* Volume */
    char vbuf[24];
    snprintf(vbuf, sizeof(vbuf), "VOL:%2d", vol);
    draw_text(r, 892, 16, vbuf, C_TEXT, 1);
    fill_rect(r, 960, 8, 24, 24, C_ACCENT); draw_rect(r, 960, 8, 24, 24, C_BORDER);
    draw_text(r, 968, 16, "-", C_TEXT, 1);
    fill_rect(r, 992, 8, 24, 24, C_ACCENT); draw_rect(r, 992, 8, 24, 24, C_BORDER);
    draw_text(r, 1000, 16, "+", C_TEXT, 1);

    /* 2. Oscilloscope Panel */
    fill_rect(r, 16, 48, 504, 142, C_PANEL);
    draw_rect(r, 16, 48, 504, 142, C_BORDER);
    draw_text(r, 24, 54, stereo ? "STEREO OSCILLOSCOPE (L=CYAN  R=MAGENTA)" : "MONO OSCILLOSCOPE", C_DIM, 1);

    int sx = 24, sw = 488;
    if (stereo) {
        int mid_l = 96, mid_r = 154;
        set_col(r, (Color){45, 50, 85, 255});
        SDL_RenderDrawLine(r, sx, mid_l, sx + sw, mid_l);
        SDL_RenderDrawLine(r, sx, mid_r, sx + sw, mid_r);

        set_col(r, C_CYAN);
        for (int i = 1; i < sw; i++) {
            int idx0 = (snap.scope_pos + (i - 1) * SID_SCOPE_LEN / sw) % SID_SCOPE_LEN;
            int idx1 = (snap.scope_pos + i * SID_SCOPE_LEN / sw) % SID_SCOPE_LEN;
            int y0 = mid_l - (int)(snap.scope_l[idx0] * 24.0f);
            int y1 = mid_l - (int)(snap.scope_l[idx1] * 24.0f);
            SDL_RenderDrawLine(r, sx + i - 1, y0, sx + i, y1);
        }
        set_col(r, C_MAGENTA);
        for (int i = 1; i < sw; i++) {
            int idx0 = (snap.scope_pos + (i - 1) * SID_SCOPE_LEN / sw) % SID_SCOPE_LEN;
            int idx1 = (snap.scope_pos + i * SID_SCOPE_LEN / sw) % SID_SCOPE_LEN;
            int y0 = mid_r - (int)(snap.scope_r[idx0] * 24.0f);
            int y1 = mid_r - (int)(snap.scope_r[idx1] * 24.0f);
            SDL_RenderDrawLine(r, sx + i - 1, y0, sx + i, y1);
        }
    } else {
        int mid_m = 125;
        set_col(r, (Color){45, 50, 85, 255});
        SDL_RenderDrawLine(r, sx, mid_m, sx + sw, mid_m);
        set_col(r, C_GREEN);
        for (int i = 1; i < sw; i++) {
            int idx0 = (snap.scope_pos + (i - 1) * SID_SCOPE_LEN / sw) % SID_SCOPE_LEN;
            int idx1 = (snap.scope_pos + i * SID_SCOPE_LEN / sw) % SID_SCOPE_LEN;
            int y0 = mid_m - (int)(snap.scope_l[idx0] * 48.0f);
            int y1 = mid_m - (int)(snap.scope_l[idx1] * 48.0f);
            SDL_RenderDrawLine(r, sx + i - 1, y0, sx + i, y1);
        }
    }

    /* 3. Presets & Filter Panel */
    fill_rect(r, 536, 48, 488, 142, C_PANEL);
    draw_rect(r, 536, 48, 488, 142, C_BORDER);
    draw_text(r, 548, 56, "PRESETS (CLICK TO LOAD):", C_DIM, 1);

    for (int p = 0; p < PRESET_COUNT; p++) {
        int col = p % 4;
        int row = p / 4;
        int bx = 548 + col * 118;
        int by = 74 + row * 28;
        fill_rect(r, bx, by, 112, 22, C_ACCENT);
        draw_rect(r, bx, by, 112, 22, C_BORDER);
        draw_text(r, bx + 8, by + 7, sid_preset_name((SidPreset)p), C_TEXT, 1);
    }

    uint16_t fc = ((uint16_t)snap.regs[0x16] << 3) | (snap.regs[0x15] & 0x07);
    uint8_t res = (snap.regs[0x17] >> 4) & 0x0F;
    uint8_t route = snap.regs[0x17] & 0x07;
    uint8_t fmode = snap.regs[0x18];
    char fbuf[64];
    snprintf(fbuf, sizeof(fbuf), "FILTER CUT:$%03X (%4d)  RES:%2d", fc, fc, res);
    draw_text(r, 548, 138, fbuf, C_AMBER, 1);

    const char *fnames[3] = {"LP", "BP", "HP"};
    const uint8_t fbits[3] = {SID_FILT_LP, SID_FILT_BP, SID_FILT_HP};
    for (int i = 0; i < 3; i++) {
        bool on = (fmode & fbits[i]) != 0;
        fill_rect(r, 548 + i * 44, 158, 38, 20, on ? (Color){40, 110, 80, 255} : C_BG);
        draw_rect(r, 548 + i * 44, 158, 38, 20, on ? C_GREEN : C_BORDER);
        draw_text(r, 558 + i * 44, 164, fnames[i], on ? C_TEXT : C_DIM, 1);
    }
    draw_text(r, 686, 164, "->", C_DIM, 1);
    for (int i = 0; i < 3; i++) {
        bool on = (route & (1 << i)) != 0;
        char lbl[4];
        snprintf(lbl, sizeof(lbl), "V%d", i + 1);
        fill_rect(r, 700 + i * 36, 158, 30, 20, on ? (Color){40, 90, 130, 255} : C_BG);
        draw_rect(r, 700 + i * 36, 158, 30, 20, on ? C_CYAN : C_BORDER);
        draw_text(r, 707 + i * 36, 164, lbl, on ? C_TEXT : C_DIM, 1);
    }

    /* 4. Three Voice Cards */
    for (int v = 0; v < 3; v++) {
        int vx = 16 + v * 340;
        int vy = 200;
        int b = v * 7;
        uint8_t ctrl = snap.regs[b + 4];
        bool selected = (gui->active_voice == v);

        fill_rect(r, vx, vy, 328, 160, C_PANEL);
        draw_rect(r, vx, vy, 328, 160, selected ? C_CYAN : C_BORDER);

        char hdr[48], nbuf[16];
        double hz = sid_get_voice_freq_hz(&snap, v);
        sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));
        snprintf(hdr, sizeof(hdr), "VOICE %d %s", v + 1, selected ? "[KBD]" : "");
        draw_text(r, vx + 12, vy + 10, hdr, selected ? C_CYAN : C_TEXT, 1);

        char freq_str[32];
        snprintf(freq_str, sizeof(freq_str), "%-3s %6.1f Hz", nbuf, hz);
        draw_text(r, vx + 12, vy + 30, freq_str, C_AMBER, 1);

        /* Waveform toggles */
        const char *wnames[4] = {"TRI", "SAW", "PLS", "NOI"};
        const uint8_t wbits[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
        for (int w = 0; w < 4; w++) {
            bool on = (ctrl & wbits[w]) != 0;
            int bx = vx + 12 + w * 46;
            fill_rect(r, bx, vy + 52, 40, 20, on ? (Color){40, 95, 130, 255} : C_BG);
            draw_rect(r, bx, vy + 52, 40, 20, on ? C_CYAN : C_BORDER);
            draw_text(r, bx + 8, vy + 58, wnames[w], on ? C_TEXT : C_DIM, 1);
        }

        /* Flag toggles */
        const char *cnames[3] = {"GATE", "SYNC", "RING"};
        const uint8_t cbits[3] = {SID_CTRL_GATE, SID_CTRL_SYNC, SID_CTRL_RING};
        for (int c = 0; c < 3; c++) {
            bool on = (ctrl & cbits[c]) != 0;
            int bx = vx + 12 + c * 56;
            Color fc_on = (c == 0) ? C_GREEN : C_MAGENTA;
            fill_rect(r, bx, vy + 78, 50, 20, on ? (Color){35, 95, 60, 255} : C_BG);
            draw_rect(r, bx, vy + 78, 50, 20, on ? fc_on : C_BORDER);
            draw_text(r, bx + 9, vy + 84, cnames[c], on ? C_TEXT : C_DIM, 1);
        }

        /* ADSR Bars + Live Envelope Meter (right side of card) */
        uint8_t ad = snap.regs[b + 5], sr = snap.regs[b + 6];
        int adsr[4] = {(ad >> 4) & 0xF, ad & 0xF, (sr >> 4) & 0xF, sr & 0xF};
        const char *albls = "ADSR";
        for (int k = 0; k < 4; k++) {
            int bx = vx + 206 + k * 24;
            int bh = 48;
            int fh = (adsr[k] * bh) / 15;
            fill_rect(r, bx, vy + 46, 16, bh, C_BG);
            fill_rect(r, bx, vy + 46 + (bh - fh), 16, fh, C_AMBER);
            draw_rect(r, bx, vy + 46, 16, bh, C_BORDER);
            char cl[2] = {albls[k], 0};
            draw_text(r, bx + 4, vy + 98, cl, C_DIM, 1);
        }
        /* Live env level bar */
        int env_h = (int)(snap.voices[v].env_level * 48.0f);
        fill_rect(r, vx + 304, vy + 46, 12, 48, C_BG);
        fill_rect(r, vx + 304, vy + 46 + (48 - env_h), 12, env_h, C_GREEN);
        draw_rect(r, vx + 304, vy + 46, 12, 48, C_BORDER);

        /* Stereo Pan Slider */
        uint8_t pan = snap.regs[0x1D + v];
        char pbuf[24];
        snprintf(pbuf, sizeof(pbuf), "PAN $%02X (%s)", pan, stereo ? (pan < 96 ? "L" : (pan > 160 ? "R" : "C")) : "MONO");
        draw_text(r, vx + 12, vy + 114, pbuf, C_DIM, 1);
        fill_rect(r, vx + 12, vy + 132, 170, 14, C_BG);
        draw_rect(r, vx + 12, vy + 132, 170, 14, C_BORDER);
        int knob_x = vx + 12 + (pan * 162) / 255;
        fill_rect(r, knob_x, vy + 130, 8, 18, stereo ? C_CYAN : C_DIM);
    }

    /* 5. Real-Time Frequency Spectrum Analyzer (512-pt FFT, log-spaced 50Hz..12kHz) */
    {
        const int sx = 16, sy = 370, sw = 1008, sh = 98;
        fill_rect(r, sx, sy, sw, sh, C_PANEL);
        draw_rect(r, sx, sy, sw, sh, C_BORDER);
        draw_text(r, sx + 8, sy + 6, "REAL-TIME FREQUENCY SPECTRUM (50 Hz - 12 kHz)", C_DIM, 1);

        float re[SID_SCOPE_LEN], im[SID_SCOPE_LEN];
        for (int i = 0; i < SID_SCOPE_LEN; i++) {
            int idx = (snap.scope_pos + i) % SID_SCOPE_LEN;
            float s = 0.5f * (snap.scope_l[idx] + snap.scope_r[idx]);
            float win = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * i / (SID_SCOPE_LEN - 1))));
            re[i] = s * win;
            im[i] = 0.0f;
        }

        /* In-place radix-2 Cooley-Tukey FFT (N = 512) */
        int n = SID_SCOPE_LEN;
        for (int i = 1, j = 0; i < n; i++) {
            int bit = n >> 1;
            for (; j & bit; bit >>= 1) j ^= bit;
            j ^= bit;
            if (i < j) {
                float tr = re[i]; re[i] = re[j]; re[j] = tr;
                float ti = im[i]; im[i] = im[j]; im[j] = ti;
            }
        }
        for (int len = 2; len <= n; len <<= 1) {
            float ang = (float)(-2.0 * M_PI / len);
            float wlen_r = cosf(ang), wlen_i = sinf(ang);
            for (int i = 0; i < n; i += len) {
                float wr = 1.0f, wi = 0.0f;
                for (int j = 0; j < len / 2; j++) {
                    int u = i + j, v = i + j + len / 2;
                    float tr = re[v] * wr - im[v] * wi;
                    float ti = re[v] * wi + im[v] * wr;
                    re[v] = re[u] - tr; im[v] = im[u] - ti;
                    re[u] += tr;      im[u] += ti;
                    float nwr = wr * wlen_r - wi * wlen_i;
                    wi = wr * wlen_i + wi * wlen_r;
                    wr = nwr;
                }
            }
        }

        double sr = snap.sample_rate > 0.0 ? snap.sample_rate : 44100.0;
        const int gx = sx + 12, gy = sy + 18, gw = sw - 24, gh = sh - 32;
        fill_rect(r, gx, gy, gw, gh, C_BG);

        /* Subtle dB grid lines */
        set_col(r, (Color){34, 38, 68, 255});
        SDL_RenderDrawLine(r, gx, gy + gh / 3, gx + gw, gy + gh / 3);
        SDL_RenderDrawLine(r, gx, gy + (2 * gh) / 3, gx + gw, gy + (2 * gh) / 3);

        int bar_w = gw / GUI_SPEC_BARS;
        for (int b = 0; b < GUI_SPEC_BARS; b++) {
            double f0 = 50.0 * pow(12000.0 / 50.0, (double)b / GUI_SPEC_BARS);
            double f1 = 50.0 * pow(12000.0 / 50.0, (double)(b + 1) / GUI_SPEC_BARS);
            int k0 = (int)(f0 * n / sr);
            int k1 = (int)(f1 * n / sr);
            if (k0 < 1) k0 = 1;
            if (k1 < k0) k1 = k0;
            if (k1 >= n / 2) k1 = n / 2 - 1;

            float max_mag = 0.0f;
            for (int k = k0; k <= k1; k++) {
                float m = sqrtf(re[k] * re[k] + im[k] * im[k]) / (float)(n * 0.25f);
                if (m > max_mag) max_mag = m;
            }
            float db = 20.0f * log10f(max_mag + 1e-5f);
            float norm = (db + 60.0f) / 60.0f; /* -60dB .. 0dB */
            if (norm < 0.0f) norm = 0.0f;
            if (norm > 1.0f) norm = 1.0f;

            gui->spec_smooth[b] = gui->spec_smooth[b] * 0.65f + norm * 0.35f;
            if (gui->spec_smooth[b] > gui->spec_peak[b]) {
                gui->spec_peak[b] = gui->spec_smooth[b];
            } else {
                gui->spec_peak[b] -= 0.012f;
                if (gui->spec_peak[b] < 0.0f) gui->spec_peak[b] = 0.0f;
            }

            int bh = (int)(gui->spec_smooth[b] * (gh - 2));
            int bx = gx + b * bar_w + 1;
            int bw = bar_w - 2;
            if (bh > 0) {
                Color bc = (gui->spec_smooth[b] > 0.78f) ? C_MAGENTA :
                           (gui->spec_smooth[b] > 0.45f) ? C_AMBER : C_CYAN;
                fill_rect(r, bx, gy + gh - bh, bw, bh, bc);
            }
            int pk_y = gy + gh - (int)(gui->spec_peak[b] * (gh - 2));
            if (gui->spec_peak[b] > 0.02f) {
                fill_rect(r, bx, pk_y, bw, 2, C_TEXT);
            }
        }

        /* Frequency axis labels */
        const double lbl_freqs[7] = {60, 125, 250, 500, 1000, 4000, 10000};
        const char  *lbl_names[7] = {"60", "125", "250", "500", "1k", "4k", "10k"};
        for (int i = 0; i < 7; i++) {
            double pos = log(lbl_freqs[i] / 50.0) / log(12000.0 / 50.0);
            int lx = gx + (int)(pos * gw);
            draw_text(r, lx, gy + gh + 3, lbl_names[i], C_DIM, 1);
        }
    }

    /* 6. Live Register Map ($D400-$D420) */
    fill_rect(r, 16, 478, 1008, 130, C_PANEL);
    draw_rect(r, 16, 478, 1008, 130, C_BORDER);
    draw_text(r, 24, 486, "LIVE SID+ REGISTER MAP ($D400-$D420)  [Click a Voice header or type 'poke <addr> <val>']", C_DIM, 1);

    static const char *reg_names[SID_NUM_REGS] = {
        "V1FL","V1FH","V1PL","V1PH","V1CR","V1AD","V1SR",
        "V2FL","V2FH","V2PL","V2PH","V2CR","V2AD","V2SR",
        "V3FL","V3FH","V3PL","V3PH","V3CR","V3AD","V3SR",
        "FCUTL","FCUTH","FRESV","MODVL",
        "POTX","POTY","OSC3","ENV3",
        "V1PAN","V2PAN","V3PAN","STERO"
    };

    for (int i = 0; i < SID_NUM_REGS; i++) {
        int col = i % 11;
        int row = i / 11;
        int rx = 24 + col * 90;
        int ry = 506 + row * 32;
        uint8_t val = sid_peek(&snap, (uint16_t)(SID_BASE_ADDR + i));

        Color bg = (val != 0) ? (Color){36, 48, 86, 255} : C_BG;
        Color vc = (val != 0) ? C_GREEN : C_DIM;
        if (i >= 29) vc = C_CYAN;
        fill_rect(r, rx, ry, 84, 26, bg);
        draw_rect(r, rx, ry, 84, 26, C_BORDER);

        char top[16], bot[16];
        snprintf(top, sizeof(top), "%02X:%s", i, reg_names[i]);
        snprintf(bot, sizeof(bot), "$%02X", val);
        draw_text(r, rx + 4, ry + 3, top, C_DIM, 1);
        draw_text(r, rx + 4, ry + 14, bot, vc, 1);
    }

    /* 7. Interactive Piano Keyboard */
    const int px = 16, py = 618, pw = 1008, ph = 84;
    int num_white = 14;
    int ww = pw / num_white;
    int bw = (ww * 6) / 10;
    int bh = (ph * 6) / 10;
    int held_midi = (gui->mouse_piano_midi >= 0) ? gui->mouse_piano_midi : gui->active_piano_midi;

    for (int i = 0; i < num_white; i++) {
        int oct = i / 7;
        int step = i % 7;
        int midi = 48 + oct * 12 + white_semis[step];
        bool active = (midi == held_midi);
        fill_rect(r, px + i * ww, py, ww - 2, ph, active ? C_CYAN : (Color){230, 235, 245, 255});
        draw_rect(r, px + i * ww, py, ww - 2, ph, C_BG);
    }
    for (int i = 0; i < num_white - 1; i++) {
        int oct = i / 7;
        int step = i % 7;
        if (black_semis[step] >= 0) {
            int midi = 48 + oct * 12 + black_semis[step];
            bool active = (midi == held_midi);
            int bx = px + (i + 1) * ww - bw / 2;
            fill_rect(r, bx, py, bw, bh, active ? C_MAGENTA : (Color){24, 26, 42, 255});
            draw_rect(r, bx, py, bw, bh, C_BORDER);
        }
    }

    /* 8. Command Bar & Status */
    fill_rect(r, 16, 712, 1008, 24, C_PANEL);
    draw_rect(r, 16, 712, 1008, 24, gui->cmd_focused ? C_CYAN : C_BORDER);
    char cmd_disp[220];
    snprintf(cmd_disp, sizeof(cmd_disp), "CMD> %s%s", gui->cmd_input, gui->cmd_focused ? "_" : "");
    draw_text(r, 24, 720, cmd_disp, gui->cmd_focused ? C_TEXT : C_DIM, 1);

    draw_text(r, 16, 744, gui->status_msg, C_AMBER, 1);

    SDL_RenderPresent(r);
}
