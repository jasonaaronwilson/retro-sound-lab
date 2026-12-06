#define _DEFAULT_SOURCE
#include "gui.h"
#include "font8x8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#include <unistd.h>

#define WIN_W 1040
#define WIN_H 796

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

static void cmd_log_push(GuiState *gui, const char *msg) {
    if (!msg || !msg[0]) return;
    if (gui->cmd_log_count < 5) {
        snprintf(gui->cmd_log[gui->cmd_log_count++], 120, "%s", msg);
    } else {
        for (int i = 0; i < 4; i++) {
            memcpy(gui->cmd_log[i], gui->cmd_log[i + 1], 120);
        }
        snprintf(gui->cmd_log[4], 120, "%s", msg);
    }
}

static void scrub_to_x(CliContext *cli, int mx) {
    const int sx = 370, sw = 480;
    double frac = (double)(mx - sx) / (double)sw;
    if (frac < 0.0) frac = 0.0;
    if (frac > 1.0) frac = 1.0;
    SDL_LockMutex(cli->lock);
    if (cli->script->loaded) {
        double dur = cli->script->total_sec > 0.0 ? cli->script->total_sec : script_total_duration_sec(cli->script);
        script_seek(cli->script, cli->rack, frac * dur);
    }
    SDL_UnlockMutex(cli->lock);
}

static bool has_ext(const char *name, const char *ext) {
    size_t nl = strlen(name), el = strlen(ext);
    return nl > el && strcasecmp(name + nl - el, ext) == 0;
}

static void browser_scan_dir(GuiState *gui, const char *dir_path) {
    char resolved[512];
    if (realpath(dir_path, resolved) != NULL) {
        snprintf(gui->browser_dir, sizeof(gui->browser_dir), "%s", resolved);
    } else {
        snprintf(gui->browser_dir, sizeof(gui->browser_dir), "%s", dir_path);
    }
    gui->browser_count = 0;
    gui->browser_scroll = 0;
    gui->browser_sel = 0;

    /* Always add parent directory '..' if not root */
    if (strcmp(gui->browser_dir, "/") != 0) {
        snprintf(gui->browser_entries[gui->browser_count].name, 128, "..");
        gui->browser_entries[gui->browser_count].is_dir = true;
        gui->browser_count++;
    }

    DIR *d = opendir(gui->browser_dir);
    if (!d) return;

    struct dirent *ent;
    while ((ent = readdir(d)) != NULL && gui->browser_count < 256) {
        if (ent->d_name[0] == '.') continue; /* skip ., .., .git, hidden files */
        char full[768];
        snprintf(full, sizeof(full), "%s/%s", gui->browser_dir, ent->d_name);
        struct stat st;
        if (stat(full, &st) != 0) continue;
        bool is_dir = S_ISDIR(st.st_mode);
        if (gui->pick_dir_mode) {
            if (!is_dir) continue;
        } else {
            if (!is_dir && !has_ext(ent->d_name, ".rslab") && !has_ext(ent->d_name, ".sid")) {
                continue;
            }
        }
        snprintf(gui->browser_entries[gui->browser_count].name, 128, "%s", ent->d_name);
        gui->browser_entries[gui->browser_count].is_dir = is_dir;
        gui->browser_count++;
    }
    closedir(d);

    /* Simple bubble sort keeping '..' at 0, dirs first, then alphabetical */
    int start = (gui->browser_count > 0 && strcmp(gui->browser_entries[0].name, "..") == 0) ? 1 : 0;
    for (int i = start; i < gui->browser_count; i++) {
        for (int j = i + 1; j < gui->browser_count; j++) {
            bool swap = false;
            if (gui->browser_entries[j].is_dir != gui->browser_entries[i].is_dir) {
                swap = gui->browser_entries[j].is_dir;
            } else if (strcasecmp(gui->browser_entries[j].name, gui->browser_entries[i].name) < 0) {
                swap = true;
            }
            if (swap) {
                __typeof__(gui->browser_entries[0]) tmp = gui->browser_entries[i];
                gui->browser_entries[i] = gui->browser_entries[j];
                gui->browser_entries[j] = tmp;
            }
        }
    }
}

static void browser_activate_entry(GuiState *gui, CliContext *cli, int idx) {
    if (idx < 0 || idx >= gui->browser_count) return;
    char full[768];
    snprintf(full, sizeof(full), "%s/%s", gui->browser_dir, gui->browser_entries[idx].name);
    if (gui->browser_entries[idx].is_dir) {
        browser_scan_dir(gui, full);
    } else {
        char cmd[800], reply[200];
        snprintf(cmd, sizeof(cmd), "load %s", full);
        cli_execute(cli, cmd, reply, sizeof(reply));
        cmd_log_push(gui, reply);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
        gui->load_dialog_open = false;
    }
}

static void set_save_ext(char *fname, size_t cap, const char *ext) {
    char *dot = strrchr(fname, '.');
    if (dot) *dot = '\0';
    size_t len = strlen(fname);
    if (len + strlen(ext) < cap) {
        strcat(fname, ext);
    }
}

static void init_default_music_dir(char *out, size_t cap) {
    const char *env_music = getenv("XDG_MUSIC_DIR");
    if (env_music && env_music[0]) {
        snprintf(out, cap, "%s", env_music);
        return;
    }

    const char *home = getenv("HOME");
    const char *cfg_home = getenv("XDG_CONFIG_HOME");
    char udirs_path[512] = {0};
    if (cfg_home && cfg_home[0]) {
        snprintf(udirs_path, sizeof(udirs_path), "%s/user-dirs.dirs", cfg_home);
    } else if (home && home[0]) {
        snprintf(udirs_path, sizeof(udirs_path), "%s/.config/user-dirs.dirs", home);
    }

    if (udirs_path[0]) {
        FILE *f = fopen(udirs_path, "r");
        if (f) {
            char line[512];
            while (fgets(line, sizeof(line), f)) {
                if (strncmp(line, "XDG_MUSIC_DIR=", 14) == 0) {
                    char *val = line + 14;
                    size_t len = strlen(val);
                    while (len > 0 && (val[len - 1] == '\n' || val[len - 1] == '\r' || val[len - 1] == '"')) {
                        val[--len] = '\0';
                    }
                    if (val[0] == '"') val++;
                    if (strncmp(val, "$HOME/", 6) == 0 && home && home[0]) {
                        snprintf(out, cap, "%s/%s", home, val + 6);
                        fclose(f);
                        return;
                    } else if (val[0] == '/') {
                        snprintf(out, cap, "%s", val);
                        fclose(f);
                        return;
                    }
                }
            }
            fclose(f);
        }
    }

    if (home && home[0]) {
        snprintf(out, cap, "%s/Music", home);
    } else {
        snprintf(out, cap, ".");
    }
}

static void execute_save_dialog(GuiState *gui, CliContext *cli) {
    if (!gui->save_filename[0]) return;
    char full[768];
    if (gui->save_filename[0] == '/') {
        snprintf(full, sizeof(full), "%s", gui->save_filename);
    } else {
        snprintf(full, sizeof(full), "%s/%s", gui->save_dir[0] ? gui->save_dir : ".", gui->save_filename);
    }
    char cmd[820], reply[200];
    if (gui->save_is_listing) {
        FILE *f = fopen(full, "wb");
        if (!f) {
            snprintf(reply, sizeof(reply), "Cannot write '%s'", full);
        } else {
            for (int i = 0; i < gui->dis_listing.count; i++) {
                const char *ln = gui->dis_listing.lines[i];
                fprintf(f, "%s\n", ln ? ln : "");
            }
            fclose(f);
            snprintf(reply, sizeof(reply), "Saved %d lines to '%s'", gui->dis_listing.count, full);
        }
        gui->save_is_listing = false;
        cmd_log_push(gui, reply);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
        gui->save_dialog_open = false;
        return;
    }
    if (!gui->save_is_export) {
        snprintf(cmd, sizeof(cmd), "save %s", full);
    } else if (gui->export_format == 0) {
        snprintf(cmd, sizeof(cmd), "savesid %s", full);
    } else {
        snprintf(cmd, sizeof(cmd), "savewav %s", full);
    }
    cli_execute(cli, cmd, reply, sizeof(reply));
    cmd_log_push(gui, reply);
    snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
    gui->save_dialog_open = false;
}

bool gui_init(GuiState *gui) {
    memset(gui, 0, sizeof(*gui));
    gui->active_voice = 0;
    gui->voice_bank = 0;
    cmd_log_push(gui, "Retro Sound Lab CMD console ready. Type 'help', 'poke $D404 $21', or 'load <file>'.");
    snprintf(gui->status_msg, sizeof(gui->status_msg),
             "Ready! Click LOAD... to open *.rslab/*.sid, or click CMD> below to type commands.");

    gui->window = SDL_CreateWindow(
        "Retro Sound Lab - Multi-Chip Rack (SID / YM2612 / YM2608)",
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
    if (getcwd(gui->browser_dir, sizeof(gui->browser_dir)) == NULL) {
        snprintf(gui->browser_dir, sizeof(gui->browser_dir), ".");
    }
    init_default_music_dir(gui->save_dir, sizeof(gui->save_dir));
    return true;
}

void gui_destroy(GuiState *gui) {
    cpu6502_disasm_free(&gui->dis_listing);
    SDL_StopTextInput();
    if (gui->renderer) SDL_DestroyRenderer(gui->renderer);
    if (gui->window) SDL_DestroyWindow(gui->window);
}

static void cycle_rack_preset(GuiState *gui, CliContext *cli) {
    SDL_LockMutex(cli->lock);
    cli->script->running = false;
    if (cli->rack->num_chips == 1 && cli->rack->chips[0].type == CHIP_SID) {
        rack_set_multi(cli->rack, 2, CHIP_SID);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Rack: 2x SID (L/R Stereo, 6 channels)");
    } else if (cli->rack->num_chips == 2 && cli->rack->chips[0].type == CHIP_SID) {
        rack_set_single(cli->rack, CHIP_YM2612, CH_ROUTE_MONO);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Rack: 1x YM2612 OPN2 (6 FM channels)");
    } else if (cli->rack->num_chips == 1 && cli->rack->chips[0].type == CHIP_YM2612) {
        rack_set_single(cli->rack, CHIP_YM2608, CH_ROUTE_MONO);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Rack: 1x YM2608 OPNA (6 FM + 3 SSG = 9 channels)");
    } else {
        rack_set_single(cli->rack, CHIP_SID, CH_ROUTE_MONO);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Rack: 1x SID (3 channels)");
    }
    gui->voice_bank = 0;
    gui->active_voice = 0;
    SDL_UnlockMutex(cli->lock);
}

static bool gui_load_text_listing(DisasmListing *out, const char *text) {
    cpu6502_disasm_free(out);
    if (!text) return false;
    int cap = 256;
    out->lines = (char **)malloc((size_t)cap * sizeof(char *));
    if (!out->lines) return false;
    out->count = 0;
    out->cap = cap;

    const char *p = text;
    while (*p) {
        const char *nl = strchr(p, '\n');
        size_t len = nl ? (size_t)(nl - p) : strlen(p);
        if (len > 0 && p[len - 1] == '\r') len--;
        if (out->count >= out->cap) {
            int ncap = out->cap * 2;
            char **nlns = (char **)realloc(out->lines, (size_t)ncap * sizeof(char *));
            if (!nlns) break;
            out->lines = nlns;
            out->cap = ncap;
        }
        char *ln = (char *)malloc(len + 1);
        if (!ln) break;
        memcpy(ln, p, len);
        ln[len] = '\0';
        out->lines[out->count++] = ln;
        if (!nl) break;
        p = nl + 1;
    }
    return true;
}

bool gui_handle_event(GuiState *gui, const SDL_Event *ev, CliContext *cli) {
    if (ev->type == SDL_QUIT ||
        (ev->type == SDL_WINDOWEVENT && ev->window.event == SDL_WINDOWEVENT_CLOSE)) {
        SDL_LockMutex(cli->lock);
        *cli->quit_flag = true;
        SDL_UnlockMutex(cli->lock);
        return false;
    }

    /* Modal 6502 disassembly dialog */
    if (gui->dis_dialog_open) {
        const int dx = 100, dy = 60, dw = 840, dh = 660;
        const int lh = dh - 96, row_h = 14, vis_rows = lh / row_h;
        int max_scr = gui->dis_listing.count - vis_rows;
        if (max_scr < 0) max_scr = 0;

        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE || sym == SDLK_RETURN) {
                gui->dis_dialog_open = false;
            } else if (sym == SDLK_UP) {
                if (gui->dis_scroll > 0) gui->dis_scroll--;
            } else if (sym == SDLK_DOWN) {
                if (gui->dis_scroll < max_scr) gui->dis_scroll++;
            } else if (sym == SDLK_PAGEUP) {
                gui->dis_scroll -= vis_rows;
                if (gui->dis_scroll < 0) gui->dis_scroll = 0;
            } else if (sym == SDLK_PAGEDOWN) {
                gui->dis_scroll += vis_rows;
                if (gui->dis_scroll > max_scr) gui->dis_scroll = max_scr;
            } else if (sym == SDLK_HOME) {
                gui->dis_scroll = 0;
            } else if (sym == SDLK_END) {
                gui->dis_scroll = max_scr;
            }
            return true;
        }
        if (ev->type == SDL_MOUSEWHEEL) {
            gui->dis_scroll -= ev->wheel.y * 4;
            if (gui->dis_scroll < 0) gui->dis_scroll = 0;
            if (gui->dis_scroll > max_scr) gui->dis_scroll = max_scr;
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            if (pt_in(mx, my, dx + dw - 196, dy + dh - 36, 84, 24)) {
                gui->dis_dialog_open = false;
                gui->save_dialog_open = true;
                gui->save_is_export = false;
                gui->save_is_listing = true;
                snprintf(gui->save_filename, sizeof(gui->save_filename),
                         gui->dis_is_script ? "script.rslab" : "disasm.asm");
                return true;
            }
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 36, 84, 24)) {
                gui->dis_dialog_open = false;
            }
        }
        return true;
    }

    /* Modal save / export dialog */
    if (gui->save_dialog_open) {
        const int dx = 180, dy = 180, dw = 680, dh = 230;
        if (ev->type == SDL_TEXTINPUT) {
            size_t cur = strlen(gui->save_filename);
            size_t add = strlen(ev->text.text);
            if (cur + add < sizeof(gui->save_filename) - 1) {
                strcat(gui->save_filename, ev->text.text);
            }
            return true;
        }
        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE) {
                gui->save_dialog_open = false;
            } else if (sym == SDLK_BACKSPACE) {
                size_t len = strlen(gui->save_filename);
                if (len > 0) gui->save_filename[len - 1] = '\0';
            } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                execute_save_dialog(gui, cli);
            }
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 38, 84, 26)) {
                gui->save_dialog_open = false;
                return true;
            }
            if (gui->save_is_export) {
                if (pt_in(mx, my, dx + 130, dy + 132, 90, 24)) {
                    gui->export_format = 0;
                    set_save_ext(gui->save_filename, sizeof(gui->save_filename), ".sid");
                    return true;
                }
                if (pt_in(mx, my, dx + 228, dy + 132, 90, 24)) {
                    gui->export_format = 1;
                    set_save_ext(gui->save_filename, sizeof(gui->save_filename), ".wav");
                    return true;
                }
            }
            /* [DIR...] button to change output directory */
            if (pt_in(mx, my, dx + dw - 106, dy + 42, 88, 22)) {
                gui->save_dialog_open = false;
                gui->load_dialog_open = true;
                gui->pick_dir_mode = true;
                browser_scan_dir(gui, gui->save_dir[0] ? gui->save_dir : ".");
                return true;
            }
            if (pt_in(mx, my, dx + dw - 196, dy + dh - 38, 88, 26)) {
                execute_save_dialog(gui, cli);
                return true;
            }
        }
        return true;
    }

    /* Modal file load dialog */
    if (gui->load_dialog_open) {
        const int dx = 140, dy = 90, dw = 760, dh = 560;
        const int lx = dx + 16, ly = dy + 44, lw = dw - 32, lh = dh - 96;
        const int row_h = 20, vis_rows = lh / row_h;

        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE) {
                gui->load_dialog_open = false;
                if (gui->pick_dir_mode) {
                    gui->pick_dir_mode = false;
                    gui->save_dialog_open = true;
                }
            } else if (sym == SDLK_UP && gui->browser_sel > 0) {
                gui->browser_sel--;
                if (gui->browser_sel < gui->browser_scroll) gui->browser_scroll = gui->browser_sel;
            } else if (sym == SDLK_DOWN && gui->browser_sel < gui->browser_count - 1) {
                gui->browser_sel++;
                if (gui->browser_sel >= gui->browser_scroll + vis_rows) {
                    gui->browser_scroll = gui->browser_sel - vis_rows + 1;
                }
            } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                browser_activate_entry(gui, cli, gui->browser_sel);
            }
            return true;
        }
        if (ev->type == SDL_MOUSEWHEEL) {
            gui->browser_scroll -= ev->wheel.y * 3;
            int max_scr = gui->browser_count - vis_rows;
            if (max_scr < 0) max_scr = 0;
            if (gui->browser_scroll < 0) gui->browser_scroll = 0;
            if (gui->browser_scroll > max_scr) gui->browser_scroll = max_scr;
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            /* Close [X] or [CANCEL] or outside dialog */
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 36, 84, 24)) {
                gui->load_dialog_open = false;
                if (gui->pick_dir_mode) {
                    gui->pick_dir_mode = false;
                    gui->save_dialog_open = true;
                }
                return true;
            }
            /* [USE THIS DIR] in pick_dir_mode */
            if (gui->pick_dir_mode && pt_in(mx, my, dx + 136, dy + dh - 36, 136, 24)) {
                snprintf(gui->save_dir, sizeof(gui->save_dir), "%s", gui->browser_dir);
                gui->load_dialog_open = false;
                gui->pick_dir_mode = false;
                gui->save_dialog_open = true;
                return true;
            }
            /* Quick shortcut: examples/ */
            if (pt_in(mx, my, dx + 16, dy + dh - 36, 110, 24)) {
                browser_scan_dir(gui, "examples");
                return true;
            }
            /* Click list row */
            if (pt_in(mx, my, lx, ly, lw, lh)) {
                int r_idx = gui->browser_scroll + (my - ly) / row_h;
                if (r_idx >= 0 && r_idx < gui->browser_count) {
                    gui->browser_sel = r_idx;
                    browser_activate_entry(gui, cli, r_idx);
                }
            }
        }
        return true;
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
                    char echo[220], reply[200];
                    snprintf(echo, sizeof(echo), "> %s", gui->cmd_input);
                    cmd_log_push(gui, echo);
                    bool cont = cli_execute(cli, gui->cmd_input, reply, sizeof(reply));
                    cmd_log_push(gui, reply);
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
                    gui->cmd_input[0] = '\0';
                    if (!cont) return false;
                }
            }
            return true;
        }

        if (sym == SDLK_RETURN || sym == SDLK_SLASH || sym == SDLK_COLON || sym == SDLK_TAB) {
            gui->cmd_focused = true;
            return true;
        }
        if (sym == SDLK_SPACE) {
            SDL_LockMutex(cli->lock);
            if (!cli->script->loaded) {
                script_start_demo_for_rack(cli->script, cli->rack);
            } else {
                cli->script->running = !cli->script->running;
                if (!cli->script->running) {
                    rack_silence_all(cli->rack);
                }
            }
            bool playing = cli->script->running;
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", playing ? "Playing" : "Paused");
            return true;
        }
        if (sym == SDLK_F1) { gui->active_voice = gui->voice_bank * 3 + 0; return true; }
        if (sym == SDLK_F2) { gui->active_voice = gui->voice_bank * 3 + 1; return true; }
        if (sym == SDLK_F3) { gui->active_voice = gui->voice_bank * 3 + 2; return true; }
    }

    if (ev->type == SDL_MOUSEMOTION && gui->scrubbing) {
        scrub_to_x(cli, ev->motion.x);
        return true;
    }

    if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
        int mx = ev->button.x, my = ev->button.y;

        gui->cmd_focused = pt_in(mx, my, 16, 646, 1008, 120);

        /* Scrubber bar */
        if (pt_in(mx, my, 370, 42, 480, 26)) {
            gui->scrubbing = true;
            scrub_to_x(cli, mx);
            return true;
        }

        /* 1. Load... dialog button */
        if (pt_in(mx, my, 156, 8, 86, 24)) {
            gui->load_dialog_open = true;
            gui->pick_dir_mode = false;
            browser_scan_dir(gui, gui->browser_dir[0] ? gui->browser_dir : ".");
            return true;
        }

        /* 2. Play / Pause button */
        if (pt_in(mx, my, 250, 8, 86, 24)) {
            SDL_LockMutex(cli->lock);
            if (!cli->script->loaded) {
                script_start_demo_for_rack(cli->script, cli->rack);
            } else {
                cli->script->running = !cli->script->running;
                if (!cli->script->running) {
                    rack_silence_all(cli->rack);
                }
            }
            bool playing = cli->script->running;
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", playing ? "Playing" : "Paused");
            return true;
        }

        /* 3. Rack / Chip cycle button */
        if (pt_in(mx, my, 344, 8, 150, 24)) {
            cycle_rack_preset(gui, cli);
            return true;
        }

        /* 4. Stereo button */
        if (pt_in(mx, my, 502, 8, 115, 24)) {
            SDL_LockMutex(cli->lock);
            bool next = !cli->rack->stereo;
            rack_set_stereo(cli->rack, next);
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Stereo: %s", next ? "ON" : "OFF");
            return true;
        }

        /* 5. Save (.rslab) button */
        if (pt_in(mx, my, 625, 8, 76, 24)) {
            gui->save_dialog_open = true;
            gui->save_is_export = false;
            gui->save_is_listing = false;
            snprintf(gui->save_filename, sizeof(gui->save_filename), "output.rslab");
            return true;
        }

        /* 6. Export (.sid / .wav) button */
        if (pt_in(mx, my, 709, 8, 86, 24)) {
            gui->save_dialog_open = true;
            gui->save_is_export = true;
            gui->save_is_listing = false;
            snprintf(gui->save_filename, sizeof(gui->save_filename),
                     gui->export_format == 0 ? "output.sid" : "output.wav");
            return true;
        }

        /* 7. Disassembly (.sid) button */
        if (pt_in(mx, my, 801, 8, 40, 24)) {
            SDL_LockMutex(cli->lock);
            if (cli->script->sid_raw && cli->script->sid_raw_len > 0) {
                cpu6502_disasm_free(&gui->dis_listing);
                if (cpu6502_disasm_sid(cli->script->sid_raw, cli->script->sid_raw_len,
                                       cli->script->sid_stats, &gui->dis_listing)) {
                    gui->dis_is_script = false;
                    snprintf(gui->dis_title, sizeof(gui->dis_title), "6502 DISASSEMBLY (2-PASS)");
                    gui->dis_scroll = 0;
                    gui->dis_dialog_open = true;
                } else {
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "Failed to disassemble .sid.");
                }
            } else {
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Load a .sid file first to view disassembly.");
            }
            SDL_UnlockMutex(cli->lock);
            return true;
        }

        /* 8. SoundScript (.rslab) viewer button */
        if (pt_in(mx, my, 845, 8, 40, 24)) {
            SDL_LockMutex(cli->lock);
            if (cli->script->script_text && cli->script->script_text[0]) {
                if (gui_load_text_listing(&gui->dis_listing, cli->script->script_text)) {
                    gui->dis_is_script = true;
                    snprintf(gui->dis_title, sizeof(gui->dis_title), "SOUNDSCRIPT (.rslab)");
                    gui->dis_scroll = 0;
                    gui->dis_dialog_open = true;
                } else {
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "Out of memory loading script view.");
                }
            } else {
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Load a .sid or .rslab file first to view script.");
            }
            SDL_UnlockMutex(cli->lock);
            return true;
        }

        /* Vol - / + */
        if (pt_in(mx, my, 960, 8, 24, 24)) {
            SDL_LockMutex(cli->lock);
            uint8_t v = cli->rack->master_vol;
            if (v > 0) v--;
            rack_set_vol(cli->rack, v);
            SDL_UnlockMutex(cli->lock);
            return true;
        }
        if (pt_in(mx, my, 992, 8, 24, 24)) {
            SDL_LockMutex(cli->lock);
            uint8_t v = cli->rack->master_vol;
            if (v < 15) v++;
            rack_set_vol(cli->rack, v);
            SDL_UnlockMutex(cli->lock);
            return true;
        }

        /* Preset buttons (SID slot 0) */
        for (int p = 0; p < PRESET_COUNT; p++) {
            int col = p % 4;
            int row = p / 4;
            int bx = 548 + col * 118;
            int by = 102 + row * 28;
            if (pt_in(mx, my, bx, by, 112, 22)) {
                SDL_LockMutex(cli->lock);
                if (cli->rack->chips[0].type == CHIP_SID) {
                    sid_demo_stop(&cli->rack->chips[0].sid);
                    sid_load_preset(&cli->rack->chips[0].sid, (SidPreset)p);
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "Loaded SID preset: %s", sid_preset_name((SidPreset)p));
                } else {
                    /* Apply abstract wave/ADSR preset to YM channel 0 */
                    if (p == PRESET_BASS) rack_set_voice_wave(cli->rack, 0, SID_CTRL_SAW);
                    else if (p == PRESET_PAD) rack_set_voice_wave(cli->rack, 0, SID_CTRL_TRI);
                    else if (p == PRESET_NOISE_DRUM) rack_set_voice_wave(cli->rack, 0, SID_CTRL_NOISE);
                    else rack_set_voice_wave(cli->rack, 0, SID_CTRL_PULSE);
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "Applied timbre to v1");
                }
                SDL_UnlockMutex(cli->lock);
                return true;
            }
        }

        /* Voice bank < > buttons (x=960..1024, y=186..208) */
        if (pt_in(mx, my, 956, 186, 28, 22)) {
            if (gui->voice_bank > 0) gui->voice_bank--;
            return true;
        }
        if (pt_in(mx, my, 988, 186, 28, 22)) {
            SDL_LockMutex(cli->lock);
            int max_b = (rack_total_voices(cli->rack) - 1) / 3;
            SDL_UnlockMutex(cli->lock);
            if (gui->voice_bank < max_b) gui->voice_bank++;
            return true;
        }

        /* Filter LP/BP/HP toggles (apply to all SIDs) */
        const uint8_t fbits[3] = {SID_FILT_LP, SID_FILT_BP, SID_FILT_HP};
        for (int i = 0; i < 3; i++) {
            if (pt_in(mx, my, 548 + i * 44, 186, 38, 20)) {
                SDL_LockMutex(cli->lock);
                for (int c = 0; c < cli->rack->num_chips; c++) {
                    if (cli->rack->chips[c].type == CHIP_SID) {
                        sid_poke(&cli->rack->chips[c].sid, 0x18, cli->rack->chips[c].sid.regs[0x18] ^ fbits[i]);
                    }
                }
                SDL_UnlockMutex(cli->lock);
                return true;
            }
        }
        for (int i = 0; i < 3; i++) {
            if (pt_in(mx, my, 700 + i * 36, 186, 30, 20)) {
                SDL_LockMutex(cli->lock);
                if (cli->rack->chips[0].type == CHIP_SID) {
                    sid_poke(&cli->rack->chips[0].sid, 0x17, cli->rack->chips[0].sid.regs[0x17] ^ (1 << i));
                }
                SDL_UnlockMutex(cli->lock);
                return true;
            }
        }

        /* Voice panels (y=228..388) */
        for (int slot = 0; slot < 3; slot++) {
            int gv = gui->voice_bank * 3 + slot;
            int vx = 16 + slot * 340;
            int vy = 228;
            if (!pt_in(mx, my, vx, vy, 328, 160)) continue;

            SDL_LockMutex(cli->lock);
            int tv = rack_total_voices(cli->rack);
            if (gv >= tv) { SDL_UnlockMutex(cli->lock); continue; }

            if (pt_in(mx, my, vx + 256, vy + 6, 62, 20)) {
                bool m = !rack_is_voice_muted(cli->rack, gv);
                rack_set_voice_muted(cli->rack, gv, m);
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Voice %d %s", gv + 1, m ? "MUTED" : "UNMUTED");
                SDL_UnlockMutex(cli->lock);
                return true;
            }

            if (pt_in(mx, my, vx, vy, 328, 26)) {
                gui->active_voice = gv;
                SDL_UnlockMutex(cli->lock);
                return true;
            }

            const uint8_t wbits[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
            for (int w = 0; w < 4; w++) {
                if (pt_in(mx, my, vx + 12 + w * 46, vy + 52, 40, 20)) {
                    int c, lv;
                    if (rack_map_voice(cli->rack, gv, &c, &lv) && cli->rack->chips[c].type == CHIP_SID) {
                        uint16_t addr = (uint16_t)(lv * 7 + 4);
                        sid_poke(&cli->rack->chips[c].sid, addr, cli->rack->chips[c].sid.regs[addr] ^ wbits[w]);
                    } else {
                        rack_set_voice_wave(cli->rack, gv, wbits[w]);
                    }
                    SDL_UnlockMutex(cli->lock);
                    return true;
                }
            }

            const uint8_t cbits[3] = {SID_CTRL_GATE, SID_CTRL_SYNC, SID_CTRL_RING};
            for (int cb = 0; cb < 3; cb++) {
                if (pt_in(mx, my, vx + 12 + cb * 56, vy + 78, 50, 20)) {
                    if (cb == 0) {
                        rack_set_voice_gate(cli->rack, gv, !rack_get_voice_gate(cli->rack, gv));
                    } else {
                        int c, lv;
                        if (rack_map_voice(cli->rack, gv, &c, &lv) && cli->rack->chips[c].type == CHIP_SID) {
                            uint16_t addr = (uint16_t)(lv * 7 + 4);
                            sid_poke(&cli->rack->chips[c].sid, addr, cli->rack->chips[c].sid.regs[addr] ^ cbits[cb]);
                        }
                    }
                    SDL_UnlockMutex(cli->lock);
                    return true;
                }
            }

            if (pt_in(mx, my, vx + 12, vy + 130, 170, 24)) {
                int rel = mx - (vx + 12);
                int pan = (rel * 255) / 169;
                if (pan < 0) pan = 0; if (pan > 255) pan = 255;
                rack_set_voice_pan(cli->rack, gv, (uint8_t)pan);
                SDL_UnlockMutex(cli->lock);
                return true;
            }
            SDL_UnlockMutex(cli->lock);
        }

    }

    if (ev->type == SDL_MOUSEBUTTONUP && ev->button.button == SDL_BUTTON_LEFT) {
        gui->scrubbing = false;
    }

    return true;
}

void gui_render(GuiState *gui, CliContext *cli) {
    SoundRack snap;
    bool doc_loaded = false, doc_running = false, has_sid = false;
    double doc_elapsed = 0.0, doc_total = 0.0;
    int doc_blocks = 0;
    char doc_name[128] = {0};

    SDL_LockMutex(cli->lock);
    snap = *cli->rack;
    doc_loaded = cli->script->loaded;
    doc_running = cli->script->running;
    has_sid = (cli->script->sid_raw != NULL && cli->script->sid_raw_len > 0);
    doc_elapsed = cli->script->elapsed_sec;
    doc_total = cli->script->total_sec > 0.0 ? cli->script->total_sec : script_total_duration_sec(cli->script);
    doc_blocks = cli->script->num_blocks;
    snprintf(doc_name, sizeof(doc_name), "%s",
             cli->script->title[0] ? cli->script->title :
             (cli->script->filename[0] ? cli->script->filename : "(Live / No Document)"));
    SDL_UnlockMutex(cli->lock);

    SDL_Renderer *r = gui->renderer;
    set_col(r, C_BG);
    SDL_RenderClear(r);

    bool stereo = snap.stereo;
    uint8_t vol = snap.master_vol;
    int total_v = rack_total_voices(&snap);

    /* 1. Top Header Bar */
    fill_rect(r, 0, 0, WIN_W, 38, C_PANEL);
    draw_rect(r, 0, 38, WIN_W, 1, C_BORDER);
    draw_text(r, 16, 12, "RETRO SOUND LAB", C_CYAN, 1);

    /* 1. Load... button */
    fill_rect(r, 156, 8, 86, 24, C_ACCENT);
    draw_rect(r, 156, 8, 86, 24, C_BORDER);
    draw_text(r, 169, 16, "LOAD...", C_TEXT, 1);

    /* 2. Play / Pause button */
    fill_rect(r, 250, 8, 86, 24, doc_running ? (Color){120, 35, 95, 255} : (Color){24, 95, 55, 255});
    draw_rect(r, 250, 8, 86, 24, doc_running ? C_MAGENTA : C_GREEN);
    draw_text(r, 267, 16, doc_running ? "PAUSE" : "PLAY", C_TEXT, 1);

    /* 3. Rack / Chip button */
    char rbuf[32];
    snprintf(rbuf, sizeof(rbuf), "%dx %s (%dCH)",
             snap.num_chips, chip_type_name(snap.chips[0].type), total_v);
    fill_rect(r, 344, 8, 150, 24, C_ACCENT);
    draw_rect(r, 344, 8, 150, 24, C_CYAN);
    draw_text(r, 354, 16, rbuf, C_TEXT, 1);

    /* 4. Stereo button */
    fill_rect(r, 502, 8, 115, 24, stereo ? (Color){24, 95, 55, 255} : (Color){105, 75, 20, 255});
    draw_rect(r, 502, 8, 115, 24, stereo ? C_GREEN : C_AMBER);
    draw_text(r, 512, 16, stereo ? "STEREO: ON" : "STEREO: OFF", C_TEXT, 1);

    /* 5. Save (.rslab) button */
    fill_rect(r, 625, 8, 76, 24, C_ACCENT);
    draw_rect(r, 625, 8, 76, 24, C_BORDER);
    draw_text(r, 636, 16, "SAVE...", C_TEXT, 1);

    /* 6. Export (.sid / .wav) button */
    fill_rect(r, 709, 8, 86, 24, C_ACCENT);
    draw_rect(r, 709, 8, 86, 24, C_BORDER);
    draw_text(r, 718, 16, "EXPORT...", C_TEXT, 1);

    /* 7. Disassembly (.sid) & Script (.rslab) buttons */
    bool has_scr = (cli->script->script_text && cli->script->script_text[0]);
    fill_rect(r, 801, 8, 40, 24, has_sid ? C_ACCENT : C_BG);
    draw_rect(r, 801, 8, 40, 24, has_sid ? C_AMBER : C_BORDER);
    draw_text(r, 809, 16, "DIS", has_sid ? C_AMBER : C_DIM, 1);

    fill_rect(r, 845, 8, 40, 24, has_scr ? C_ACCENT : C_BG);
    draw_rect(r, 845, 8, 40, 24, has_scr ? C_CYAN : C_BORDER);
    draw_text(r, 853, 16, "SCR", has_scr ? C_CYAN : C_DIM, 1);

    /* Volume */
    char vbuf[24];
    snprintf(vbuf, sizeof(vbuf), "VOL:%2d", vol);
    draw_text(r, 892, 16, vbuf, C_TEXT, 1);
    fill_rect(r, 960, 8, 24, 24, C_ACCENT); draw_rect(r, 960, 8, 24, 24, C_BORDER);
    draw_text(r, 968, 16, "-", C_TEXT, 1);
    fill_rect(r, 992, 8, 24, 24, C_ACCENT); draw_rect(r, 992, 8, 24, 24, C_BORDER);
    draw_text(r, 1000, 16, "+", C_TEXT, 1);

    /* 1b. Document & Time Scrubber Bar (y=42..68) */
    fill_rect(r, 16, 42, 1008, 26, C_PANEL);
    draw_rect(r, 16, 42, 1008, 26, C_BORDER);
    char dbuf[48];
    if (doc_loaded) {
        snprintf(dbuf, sizeof(dbuf), "DOC: %.26s (%d)", doc_name, doc_blocks);
    } else {
        snprintf(dbuf, sizeof(dbuf), "DOC: (Live / No Document)");
    }
    draw_text(r, 24, 51, dbuf, doc_loaded ? C_TEXT : C_DIM, 1);

    /* Scrubber track (x=370..850, y=49..61) */
    const int scx = 370, scy = 49, scw = 480, sch = 12;
    fill_rect(r, scx, scy, scw, sch, C_BG);
    draw_rect(r, scx, scy, scw, sch, C_BORDER);
    if (doc_loaded && doc_total > 0.0) {
        double frac = doc_elapsed / doc_total;
        if (frac < 0.0) frac = 0.0; if (frac > 1.0) frac = 1.0;
        int fw = (int)(frac * (scw - 2));
        if (fw > 0) fill_rect(r, scx + 1, scy + 1, fw, sch - 2, doc_running ? C_CYAN : C_AMBER);
        int tx = scx + (int)(frac * (scw - 6));
        fill_rect(r, tx, scy - 2, 6, sch + 4, C_TEXT);
    }

    char tbuf[32];
    if (doc_loaded) {
        int em = (int)doc_elapsed / 60;
        double es = doc_elapsed - em * 60;
        int tm = (int)doc_total / 60;
        double ts = doc_total - tm * 60;
        snprintf(tbuf, sizeof(tbuf), "%02d:%04.1f / %02d:%04.1f", em, es, tm, ts);
    } else {
        snprintf(tbuf, sizeof(tbuf), "--:--.- / --:--.-");
    }
    draw_text(r, 864, 51, tbuf, doc_loaded ? C_AMBER : C_DIM, 1);

    /* 2. Oscilloscope Panel */
    fill_rect(r, 16, 76, 504, 142, C_PANEL);
    draw_rect(r, 16, 76, 504, 142, C_BORDER);
    draw_text(r, 24, 82, stereo ? "STEREO OSCILLOSCOPE (L=CYAN  R=MAGENTA)" : "MONO OSCILLOSCOPE", C_DIM, 1);

    int sx = 24, sw = 488;
    if (stereo) {
        int mid_l = 124, mid_r = 182;
        set_col(r, (Color){45, 50, 85, 255});
        SDL_RenderDrawLine(r, sx, mid_l, sx + sw, mid_l);
        SDL_RenderDrawLine(r, sx, mid_r, sx + sw, mid_r);

        set_col(r, C_CYAN);
        for (int i = 1; i < sw; i++) {
            int idx0 = (snap.scope_pos + (i - 1) * RACK_SCOPE_LEN / sw) % RACK_SCOPE_LEN;
            int idx1 = (snap.scope_pos + i * RACK_SCOPE_LEN / sw) % RACK_SCOPE_LEN;
            int y0 = mid_l - (int)(snap.scope_l[idx0] * 24.0f);
            int y1 = mid_l - (int)(snap.scope_l[idx1] * 24.0f);
            SDL_RenderDrawLine(r, sx + i - 1, y0, sx + i, y1);
        }
        set_col(r, C_MAGENTA);
        for (int i = 1; i < sw; i++) {
            int idx0 = (snap.scope_pos + (i - 1) * RACK_SCOPE_LEN / sw) % RACK_SCOPE_LEN;
            int idx1 = (snap.scope_pos + i * RACK_SCOPE_LEN / sw) % RACK_SCOPE_LEN;
            int y0 = mid_r - (int)(snap.scope_r[idx0] * 24.0f);
            int y1 = mid_r - (int)(snap.scope_r[idx1] * 24.0f);
            SDL_RenderDrawLine(r, sx + i - 1, y0, sx + i, y1);
        }
    } else {
        int mid_m = 153;
        set_col(r, (Color){45, 50, 85, 255});
        SDL_RenderDrawLine(r, sx, mid_m, sx + sw, mid_m);
        set_col(r, C_GREEN);
        for (int i = 1; i < sw; i++) {
            int idx0 = (snap.scope_pos + (i - 1) * RACK_SCOPE_LEN / sw) % RACK_SCOPE_LEN;
            int idx1 = (snap.scope_pos + i * RACK_SCOPE_LEN / sw) % RACK_SCOPE_LEN;
            int y0 = mid_m - (int)(snap.scope_l[idx0] * 48.0f);
            int y1 = mid_m - (int)(snap.scope_l[idx1] * 48.0f);
            SDL_RenderDrawLine(r, sx + i - 1, y0, sx + i, y1);
        }
    }

    /* 3. Presets, Filter & Voice Bank Panel */
    fill_rect(r, 536, 76, 488, 142, C_PANEL);
    draw_rect(r, 536, 76, 488, 142, C_BORDER);
    draw_text(r, 548, 84, "TIMBRE PRESETS (CLICK TO LOAD):", C_DIM, 1);

    for (int p = 0; p < PRESET_COUNT; p++) {
        int col = p % 4;
        int row = p / 4;
        int bx = 548 + col * 118;
        int by = 102 + row * 28;
        fill_rect(r, bx, by, 112, 22, C_ACCENT);
        draw_rect(r, bx, by, 112, 22, C_BORDER);
        draw_text(r, bx + 8, by + 7, sid_preset_name((SidPreset)p), C_TEXT, 1);
    }

    if (snap.chips[0].type == CHIP_SID) {
        const SidChip *sid0 = &snap.chips[0].sid;
        uint16_t fc = ((uint16_t)sid0->regs[0x16] << 3) | (sid0->regs[0x15] & 0x07);
        uint8_t res = (sid0->regs[0x17] >> 4) & 0x0F;
        uint8_t route = sid0->regs[0x17] & 0x07;
        uint8_t fmode = sid0->regs[0x18];
        char fbuf[64];
        snprintf(fbuf, sizeof(fbuf), "FILTER CUT:$%03X (%4d)  RES:%2d", fc, fc, res);
        draw_text(r, 548, 166, fbuf, C_AMBER, 1);

        const char *fnames[3] = {"LP", "BP", "HP"};
        const uint8_t fbits[3] = {SID_FILT_LP, SID_FILT_BP, SID_FILT_HP};
        for (int i = 0; i < 3; i++) {
            bool on = (fmode & fbits[i]) != 0;
            fill_rect(r, 548 + i * 44, 186, 38, 20, on ? (Color){40, 110, 80, 255} : C_BG);
            draw_rect(r, 548 + i * 44, 186, 38, 20, on ? C_GREEN : C_BORDER);
            draw_text(r, 558 + i * 44, 192, fnames[i], on ? C_TEXT : C_DIM, 1);
        }
        draw_text(r, 686, 192, "->", C_DIM, 1);
        for (int i = 0; i < 3; i++) {
            bool on = (route & (1 << i)) != 0;
            char lbl[4];
            snprintf(lbl, sizeof(lbl), "V%d", i + 1);
            fill_rect(r, 700 + i * 36, 186, 30, 20, on ? (Color){40, 90, 130, 255} : C_BG);
            draw_rect(r, 700 + i * 36, 186, 30, 20, on ? C_CYAN : C_BORDER);
            draw_text(r, 707 + i * 36, 192, lbl, on ? C_TEXT : C_DIM, 1);
        }
    } else {
        draw_text(r, 548, 170, "FM 4-OP SYNTHESIS ACTIVE (YM2612/YM2608)", C_AMBER, 1);
    }

    /* Voice Bank selector */
    char bbuf[24];
    snprintf(bbuf, sizeof(bbuf), "BANK %d/%d", gui->voice_bank + 1, (total_v + 2) / 3);
    draw_text(r, 868, 192, bbuf, C_DIM, 1);
    fill_rect(r, 956, 186, 28, 22, C_ACCENT); draw_rect(r, 956, 186, 28, 22, C_BORDER);
    draw_text(r, 966, 193, "<", C_TEXT, 1);
    fill_rect(r, 988, 186, 28, 22, C_ACCENT); draw_rect(r, 988, 186, 28, 22, C_BORDER);
    draw_text(r, 998, 193, ">", C_TEXT, 1);

    /* 4. Three Voice Cards (for active voice_bank) */
    for (int slot = 0; slot < 3; slot++) {
        int gv = gui->voice_bank * 3 + slot;
        int vx = 16 + slot * 340;
        int vy = 228;
        fill_rect(r, vx, vy, 328, 160, C_PANEL);

        int c_idx = 0, lv = 0;
        if (gv >= total_v || !rack_map_voice(&snap, gv, &c_idx, &lv)) {
            draw_rect(r, vx, vy, 328, 160, C_BORDER);
            draw_text(r, vx + 12, vy + 10, "(UNUSED SLOT)", C_DIM, 1);
            continue;
        }

        const ChipSlot *cs = &snap.chips[c_idx];
        bool selected = (gui->active_voice == gv);
        draw_rect(r, vx, vy, 328, 160, selected ? C_CYAN : C_BORDER);

        char hdr[48], nbuf[16];
        double hz = rack_get_voice_freq_hz(&snap, gv);
        sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));
        snprintf(hdr, sizeof(hdr), "V%d [%s:%s] %s",
                 gv + 1, chip_type_name(cs->type), chip_route_name(cs->route),
                 selected ? "[KBD]" : "");
        draw_text(r, vx + 12, vy + 10, hdr, selected ? C_CYAN : C_TEXT, 1);

        bool muted = rack_is_voice_muted(&snap, gv);
        fill_rect(r, vx + 256, vy + 6, 62, 20, muted ? (Color){145, 40, 50, 255} : C_BG);
        draw_rect(r, vx + 256, vy + 6, 62, 20, muted ? C_AMBER : C_BORDER);
        draw_text(r, vx + 266, vy + 12, muted ? "MUTED" : "MUTE", muted ? C_TEXT : C_DIM, 1);

        char freq_str[32];
        snprintf(freq_str, sizeof(freq_str), "%-3s %6.1f Hz", nbuf, hz);
        draw_text(r, vx + 12, vy + 30, freq_str, C_AMBER, 1);

        bool gate_on = rack_get_voice_gate(&snap, gv);

        if (cs->type == CHIP_SID) {
            int b = lv * 7;
            uint8_t ctrl = cs->sid.regs[b + 4];
            const char *wnames[4] = {"TRI", "SAW", "PLS", "NOI"};
            const uint8_t wbits[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
            for (int w = 0; w < 4; w++) {
                bool on = (ctrl & wbits[w]) != 0;
                int bx = vx + 12 + w * 46;
                fill_rect(r, bx, vy + 52, 40, 20, on ? (Color){40, 95, 130, 255} : C_BG);
                draw_rect(r, bx, vy + 52, 40, 20, on ? C_CYAN : C_BORDER);
                draw_text(r, bx + 8, vy + 58, wnames[w], on ? C_TEXT : C_DIM, 1);
            }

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

            uint8_t ad = cs->sid.regs[b + 5], sr = cs->sid.regs[b + 6];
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
            int env_h = (int)(cs->sid.voices[lv].env_level * 48.0f);
            fill_rect(r, vx + 304, vy + 46, 12, 48, C_BG);
            fill_rect(r, vx + 304, vy + 46 + (48 - env_h), 12, env_h, C_GREEN);
            draw_rect(r, vx + 304, vy + 46, 12, 48, C_BORDER);

            uint8_t pan = cs->sid.regs[0x1D + lv];
            char pbuf[24];
            snprintf(pbuf, sizeof(pbuf), "PAN $%02X (%s)", pan, stereo ? (pan < 96 ? "L" : (pan > 160 ? "R" : "C")) : "MONO");
            draw_text(r, vx + 12, vy + 114, pbuf, C_DIM, 1);
            fill_rect(r, vx + 12, vy + 132, 170, 14, C_BG);
            draw_rect(r, vx + 12, vy + 132, 170, 14, C_BORDER);
            int knob_x = vx + 12 + (pan * 162) / 255;
            fill_rect(r, knob_x, vy + 130, 8, 18, stereo ? C_CYAN : C_DIM);
        } else {
            /* YM2612 / YM2608 voice card */
            const char *wnames[4] = {"TRI", "SAW", "PLS", "NOI"};
            for (int w = 0; w < 4; w++) {
                int bx = vx + 12 + w * 46;
                fill_rect(r, bx, vy + 52, 40, 20, C_BG);
                draw_rect(r, bx, vy + 52, 40, 20, C_BORDER);
                draw_text(r, bx + 8, vy + 58, wnames[w], C_TEXT, 1);
            }
            fill_rect(r, vx + 12, vy + 78, 50, 20, gate_on ? (Color){35, 95, 60, 255} : C_BG);
            draw_rect(r, vx + 12, vy + 78, 50, 20, gate_on ? C_GREEN : C_BORDER);
            draw_text(r, vx + 21, vy + 84, "GATE", gate_on ? C_TEXT : C_DIM, 1);

            if (lv < 6) {
                char fm_info[32];
                snprintf(fm_info, sizeof(fm_info), "FM ALGO:%d FB:%d", cs->ym.fm[lv].algo, cs->ym.fm[lv].feedback);
                draw_text(r, vx + 72, vy + 84, fm_info, C_MAGENTA, 1);
                float env_l = cs->ym.fm[lv].ops[3].env_level;
                int env_h = (int)(env_l * 48.0f);
                fill_rect(r, vx + 304, vy + 46, 12, 48, C_BG);
                fill_rect(r, vx + 304, vy + 46 + (48 - env_h), 12, env_h, C_GREEN);
                draw_rect(r, vx + 304, vy + 46, 12, 48, C_BORDER);
            } else {
                draw_text(r, vx + 72, vy + 84, "SSG SQUARE/NOISE", C_CYAN, 1);
            }

            uint8_t pan = 128;
            if (lv < 6) {
                uint8_t plr = cs->ym.fm[lv].pan_lr;
                pan = (plr == 0x80) ? 0 : (plr == 0x40 ? 255 : 128);
            } else {
                pan = cs->ym.ssg[lv - 6].pan;
            }
            char pbuf[24];
            snprintf(pbuf, sizeof(pbuf), "PAN $%02X (%s)", pan, stereo ? (pan < 96 ? "L" : (pan > 160 ? "R" : "C")) : "MONO");
            draw_text(r, vx + 12, vy + 114, pbuf, C_DIM, 1);
            fill_rect(r, vx + 12, vy + 132, 170, 14, C_BG);
            draw_rect(r, vx + 12, vy + 132, 170, 14, C_BORDER);
            int knob_x = vx + 12 + (pan * 162) / 255;
            fill_rect(r, knob_x, vy + 130, 8, 18, stereo ? C_CYAN : C_DIM);
        }
    }

    /* 5. Real-Time Frequency Spectrum Analyzer (512-pt FFT, log-spaced 50Hz..12kHz) */
    {
        const int sxp = 16, sy = 398, swp = 1008, sh = 98;
        fill_rect(r, sxp, sy, swp, sh, C_PANEL);
        draw_rect(r, sxp, sy, swp, sh, C_BORDER);
        draw_text(r, sxp + 8, sy + 6, "REAL-TIME FREQUENCY SPECTRUM (50 Hz - 12 kHz)", C_DIM, 1);

        float re[RACK_SCOPE_LEN], im[RACK_SCOPE_LEN];
        for (int i = 0; i < RACK_SCOPE_LEN; i++) {
            int idx = (snap.scope_pos + i) % RACK_SCOPE_LEN;
            float s = 0.5f * (snap.scope_l[idx] + snap.scope_r[idx]);
            float win = 0.5f * (1.0f - cosf((float)(2.0 * M_PI * i / (RACK_SCOPE_LEN - 1))));
            re[i] = s * win;
            im[i] = 0.0f;
        }

        int n = RACK_SCOPE_LEN;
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
        const int gx = sxp + 12, gy = sy + 18, gw = swp - 24, gh = sh - 32;
        fill_rect(r, gx, gy, gw, gh, C_BG);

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
            float norm = (db + 60.0f) / 60.0f;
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

        const double lbl_freqs[7] = {60, 125, 250, 500, 1000, 4000, 10000};
        const char  *lbl_names[7] = {"60", "125", "250", "500", "1k", "4k", "10k"};
        for (int i = 0; i < 7; i++) {
            double pos = log(lbl_freqs[i] / 50.0) / log(12000.0 / 50.0);
            int lx = gx + (int)(pos * gw);
            draw_text(r, lx, gy + gh + 3, lbl_names[i], C_DIM, 1);
        }
    }

    /* 6. Live Register / Chip Status Map */
    fill_rect(r, 16, 506, 1008, 130, C_PANEL);
    draw_rect(r, 16, 506, 1008, 130, C_BORDER);

    int view_chip = 0, dummy_lv = 0;
    rack_map_voice(&snap, gui->voice_bank * 3, &view_chip, &dummy_lv);
    if (snap.chips[view_chip].type == CHIP_SID) {
        char rtitle[96];
        snprintf(rtitle, sizeof(rtitle), "LIVE SID+ REGISTER MAP (Chip %d: %s)  [$D400-$D420]",
                 view_chip, chip_route_name(snap.chips[view_chip].route));
        draw_text(r, 24, 514, rtitle, C_DIM, 1);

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
            int ry = 534 + row * 32;
            uint8_t val = sid_peek(&snap.chips[view_chip].sid, (uint16_t)(SID_BASE_ADDR + i));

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
    } else {
        const YmChip *ym = &snap.chips[view_chip].ym;
        char rtitle[96];
        snprintf(rtitle, sizeof(rtitle), "LIVE %s FM/SSG CHANNEL MAP (Chip %d: %s)",
                 chip_type_name(snap.chips[view_chip].type), view_chip,
                 chip_route_name(snap.chips[view_chip].route));
        draw_text(r, 24, 514, rtitle, C_DIM, 1);

        int nv = ym_voice_count(ym);
        for (int ch = 0; ch < nv; ch++) {
            int col = ch % 3;
            int row = ch / 3;
            int rx = 24 + col * 332;
            int ry = 534 + row * 32;
            bool on = ym_get_voice_gate(ym, ch);
            fill_rect(r, rx, ry, 320, 26, on ? (Color){36, 48, 86, 255} : C_BG);
            draw_rect(r, rx, ry, 320, 26, C_BORDER);
            char info[64];
            if (ch < 6) {
                snprintf(info, sizeof(info), "FM%d FN:$%03X B:%d ALG:%d FB:%d %s",
                         ch + 1, ym->fm[ch].fnum, ym->fm[ch].block,
                         ym->fm[ch].algo, ym->fm[ch].feedback, on ? "ON" : "off");
            } else {
                snprintf(info, sizeof(info), "SSG%d PER:$%03X %s %s",
                         ch - 5, ym->ssg[ch - 6].period,
                         ym->ssg[ch - 6].noise_on ? "NOI" : "TON", on ? "ON" : "off");
            }
            draw_text(r, rx + 8, ry + 9, info, on ? C_GREEN : C_DIM, 1);
        }
    }

    /* 7. CMD Console Window (y=646..766, h=120) & Status */
    fill_rect(r, 16, 646, 1008, 120, C_PANEL);
    draw_rect(r, 16, 646, 1008, 120, gui->cmd_focused ? C_CYAN : C_BORDER);
    draw_text(r, 24, 653, "CMD CONSOLE  [Click or press Enter / Tab to type]", C_DIM, 1);

    for (int i = 0; i < gui->cmd_log_count && i < 5; i++) {
        Color lc = (gui->cmd_log[i][0] == '>') ? C_CYAN : C_TEXT;
        draw_text(r, 24, 670 + i * 14, gui->cmd_log[i], lc, 1);
    }

    fill_rect(r, 20, 740, 1000, 22, C_BG);
    draw_rect(r, 20, 740, 1000, 22, gui->cmd_focused ? C_CYAN : C_BORDER);
    char cmd_disp[220];
    snprintf(cmd_disp, sizeof(cmd_disp), "CMD> %s%s", gui->cmd_input, gui->cmd_focused ? "_" : "");
    draw_text(r, 26, 747, cmd_disp, gui->cmd_focused ? C_TEXT : C_DIM, 1);

    draw_text(r, 16, 774, gui->status_msg, C_AMBER, 1);

    /* 9. Modal File Load Dialog (*.rslab, *.sid) */
    if (gui->load_dialog_open) {
        const int dx = 140, dy = 90, dw = 760, dh = 560;
        const int lx = dx + 16, ly = dy + 44, lw = dw - 32, lh = dh - 96;
        const int row_h = 20, vis_rows = lh / row_h;

        fill_rect(r, dx, dy, dw, dh, (Color){22, 24, 46, 255});
        draw_rect(r, dx, dy, dw, dh, C_CYAN);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);

        char hdr[160];
        snprintf(hdr, sizeof(hdr), "%s: %.52s",
                 gui->pick_dir_mode ? "CHOOSE OUTPUT DIR" : "LOAD (*.rslab / *.sid)",
                 gui->browser_dir);
        draw_text(r, dx + 14, dy + 14, hdr, C_CYAN, 1);

        /* Close [X] */
        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        /* File list box */
        fill_rect(r, lx, ly, lw, lh, C_BG);
        draw_rect(r, lx, ly, lw, lh, C_BORDER);

        for (int row = 0; row < vis_rows; row++) {
            int idx = gui->browser_scroll + row;
            if (idx >= gui->browser_count) break;
            int ry = ly + row * row_h;
            bool sel = (idx == gui->browser_sel);
            if (sel) fill_rect(r, lx + 2, ry + 1, lw - 4, row_h - 2, C_ACCENT);

            char line[160];
            if (gui->browser_entries[idx].is_dir) {
                snprintf(line, sizeof(line), "[DIR]  %s", gui->browser_entries[idx].name);
            } else {
                snprintf(line, sizeof(line), "       %s", gui->browser_entries[idx].name);
            }
            Color tc = gui->browser_entries[idx].is_dir ? C_AMBER : C_TEXT;
            draw_text(r, lx + 10, ry + 6, line, tc, 1);
        }

        /* Footer buttons */
        fill_rect(r, dx + 16, dy + dh - 36, 110, 24, C_ACCENT);
        draw_rect(r, dx + 16, dy + dh - 36, 110, 24, C_BORDER);
        draw_text(r, dx + 32, dy + dh - 28, "examples/", C_TEXT, 1);

        if (gui->pick_dir_mode) {
            fill_rect(r, dx + 136, dy + dh - 36, 136, 24, (Color){24, 95, 55, 255});
            draw_rect(r, dx + 136, dy + dh - 36, 136, 24, C_GREEN);
            draw_text(r, dx + 150, dy + dh - 28, "USE THIS DIR", C_TEXT, 1);
        }

        fill_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_BORDER);
        draw_text(r, dx + dw - 82, dy + dh - 28, "CANCEL", C_TEXT, 1);
    }

    /* 10. Modal Save / Export Dialog */
    if (gui->save_dialog_open) {
        const int dx = 180, dy = 180, dw = 680, dh = 230;
        fill_rect(r, dx, dy, dw, dh, (Color){22, 24, 46, 255});
        draw_rect(r, dx, dy, dw, dh, C_CYAN);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);

        const char *stitle = gui->save_is_export
            ? "EXPORT AUDIO / TUNE (.SID or .WAV)"
            : (gui->save_is_listing
                ? (gui->dis_is_script ? "SAVE SOUNDSCRIPT (.RSLAB)" : "SAVE 6502 DISASSEMBLY (.ASM)")
                : "SAVE RACK SCRIPT (.RSLAB)");
        draw_text(r, dx + 14, dy + 14, stitle, C_CYAN, 1);

        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        char dir_lbl[140];
        snprintf(dir_lbl, sizeof(dir_lbl), "DIR: %.62s", gui->save_dir[0] ? gui->save_dir : ".");
        draw_text(r, dx + 18, dy + 49, dir_lbl, C_DIM, 1);

        fill_rect(r, dx + dw - 106, dy + 42, 88, 22, C_ACCENT);
        draw_rect(r, dx + dw - 106, dy + 42, 88, 22, C_BORDER);
        draw_text(r, dx + dw - 86, dy + 49, "DIR...", C_TEXT, 1);

        draw_text(r, dx + 18, dy + 78, "FILENAME:", C_TEXT, 1);
        fill_rect(r, dx + 18, dy + 94, dw - 36, 26, C_BG);
        draw_rect(r, dx + 18, dy + 94, dw - 36, 26, C_CYAN);
        char fdisp[140];
        snprintf(fdisp, sizeof(fdisp), "%s_", gui->save_filename);
        draw_text(r, dx + 26, dy + 103, fdisp, C_TEXT, 1);

        if (gui->save_is_export) {
            draw_text(r, dx + 18, dy + 140, "FORMAT:", C_DIM, 1);
            bool is_sid = (gui->export_format == 0);
            fill_rect(r, dx + 130, dy + 132, 90, 24, is_sid ? (Color){40, 110, 80, 255} : C_BG);
            draw_rect(r, dx + 130, dy + 132, 90, 24, is_sid ? C_GREEN : C_BORDER);
            draw_text(r, dx + 152, dy + 140, ".SID", is_sid ? C_TEXT : C_DIM, 1);

            fill_rect(r, dx + 228, dy + 132, 90, 24, !is_sid ? (Color){40, 110, 80, 255} : C_BG);
            draw_rect(r, dx + 228, dy + 132, 90, 24, !is_sid ? C_GREEN : C_BORDER);
            draw_text(r, dx + 250, dy + 140, ".WAV", !is_sid ? C_TEXT : C_DIM, 1);
        }

        fill_rect(r, dx + dw - 196, dy + dh - 38, 88, 26, (Color){24, 95, 55, 255});
        draw_rect(r, dx + dw - 196, dy + dh - 38, 88, 26, C_GREEN);
        draw_text(r, dx + dw - 178, dy + dh - 29, gui->save_is_export ? "EXPORT" : "SAVE", C_TEXT, 1);

        fill_rect(r, dx + dw - 100, dy + dh - 38, 84, 26, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 38, 84, 26, C_BORDER);
        draw_text(r, dx + dw - 82, dy + dh - 29, "CANCEL", C_TEXT, 1);
    }

    /* 11. Modal 6502 Disassembly Dialog */
    if (gui->dis_dialog_open) {
        const int dx = 100, dy = 60, dw = 840, dh = 660;
        const int lx = dx + 16, ly = dy + 44, lw = dw - 32, lh = dh - 96;
        const int row_h = 14, vis_rows = lh / row_h;

        fill_rect(r, dx, dy, dw, dh, (Color){22, 24, 46, 255});
        draw_rect(r, dx, dy, dw, dh, C_AMBER);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);

        char hdr[128];
        snprintf(hdr, sizeof(hdr), "%s - %.44s  [%d/%d]",
                 gui->dis_title[0] ? gui->dis_title : "6502 DISASSEMBLY (2-PASS)",
                 doc_name, gui->dis_scroll + 1, gui->dis_listing.count);
        draw_text(r, dx + 14, dy + 14, hdr, gui->dis_is_script ? C_CYAN : C_AMBER, 1);

        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        fill_rect(r, lx, ly, lw, lh, C_BG);
        draw_rect(r, lx, ly, lw, lh, C_BORDER);

        for (int row = 0; row < vis_rows; row++) {
            int idx = gui->dis_scroll + row;
            if (idx >= gui->dis_listing.count) break;
            const char *ln = gui->dis_listing.lines[idx];
            if (!ln || !ln[0]) continue;
            int ry = ly + 4 + row * row_h;

            Color tc = C_TEXT;
            if (gui->dis_is_script) {
                if (ln[0] == '/' && ln[1] == '/') tc = C_DIM;
                else if (strncmp(ln, "cycle(", 6) == 0 || strncmp(ln, "beat(", 5) == 0 ||
                         strncmp(ln, "milli(", 6) == 0 || strncmp(ln, "every ", 6) == 0) tc = C_AMBER;
                else if (strncmp(ln, "chip", 4) == 0 || strncmp(ln, "stereo", 6) == 0 ||
                         strncmp(ln, "clock_hz", 8) == 0 || strncmp(ln, "loop_", 5) == 0 ||
                         strncmp(ln, "bpm", 3) == 0) tc = C_CYAN;
            } else {
                if (ln[0] == ';') tc = C_DIM;
                else if (strncmp(ln, "  .ORG", 6) == 0) tc = C_CYAN;
                else if (ln[0] != ' ' && ln[0] != '[') tc = C_AMBER; /* label */
                else if (strstr(ln, ".DATA")) tc = C_MAGENTA;
                else if (ln[0] == '[' && strncmp(ln + 1, "   .", 4) == 0) tc = C_DIM;
                else if (ln[0] == '[') tc = C_AMBER; /* executed instruction */
                else if (strstr(ln, "JSR") || strstr(ln, "JMP") || strstr(ln, "RTS")) tc = C_CYAN;
            }
            draw_text(r, lx + 8, ry, ln, tc, 1);
        }

        draw_text(r, dx + 16, dy + dh - 28, "Scroll: Wheel / Up / Down / PgUp / PgDn / Home / End", C_DIM, 1);
        fill_rect(r, dx + dw - 196, dy + dh - 36, 84, 24, (Color){24, 95, 55, 255});
        draw_rect(r, dx + dw - 196, dy + dh - 36, 84, 24, C_GREEN);
        draw_text(r, dx + dw - 176, dy + dh - 28, "SAVE...", C_TEXT, 1);
        fill_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_BORDER);
        draw_text(r, dx + dw - 78, dy + dh - 28, "CLOSE", C_TEXT, 1);
    }

    SDL_RenderPresent(r);
}
