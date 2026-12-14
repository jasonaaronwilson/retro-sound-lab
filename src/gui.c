#define _DEFAULT_SOURCE
#include "gui.h"
#include "fileio.h"
#include "font8x8.h"
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <math.h>
#include <dirent.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <errno.h>
#include <unistd.h>

#define WIN_W 1040
#define WIN_H 796

/* Responsive UI geometry & layout abstractions */
typedef struct {
    int x, y, w, h;
} UiRect;

static inline UiRect ui_rect(int x, int y, int w, int h) {
    UiRect r = { x, y, w, h };
    return r;
}

static inline bool ui_in(int mx, int my, UiRect rc) {
    return mx >= rc.x && mx < rc.x + rc.w && my >= rc.y && my < rc.y + rc.h;
}

typedef struct {
    int    w, h;
    int    status_y;
    UiRect top_bar;
    UiRect btn_load, btn_save, btn_play;
    UiRect mode_btns[6];
    UiRect vol_lbl, btn_vol_minus, btn_vol_plus;
    UiRect scrub_bar, scrub_track, time_lbl;
    UiRect workspace;
    UiRect top_left, top_right;
    /* Visual Player */
    UiRect vis_spec, vis_score;
    /* Console */
    UiRect console_log, console_input;
    /* Rack */
    UiRect rack_chips[4];
    /* Analysis */
    UiRect ana_body, ana_edit;
    /* Create */
    UiRect create_jam, create_tracks, create_roll;
    /* Instrument Design */
    UiRect instr_list, instr_units, instr_editor, instr_code, instr_kbd;
} GuiLayout;

static GuiLayout gui_compute_layout(int W, int H) {
    if (W < WIN_W) W = WIN_W;
    if (H < 760) H = 760;

    GuiLayout L;
    memset(&L, 0, sizeof(L));
    L.w = W;
    L.h = H;
    L.status_y = H - 22;

    L.top_bar       = ui_rect(0, 0, W, 38);
    L.btn_load      = ui_rect(156, 8, 76, 24);
    L.btn_save      = ui_rect(238, 8, 76, 24);
    L.btn_play      = ui_rect(320, 8, 76, 24);

    const int mx_pos[6] = {404, 478, 540, 626, 706, 778};
    const int mw_val[6] = {68, 56, 80, 74, 66, 62};
    for (int m = 0; m < 6; m++) {
        L.mode_btns[m] = ui_rect(mx_pos[m], 8, mw_val[m], 24);
    }

    L.btn_vol_plus  = ui_rect(W - 48, 8, 24, 24);
    L.btn_vol_minus = ui_rect(W - 80, 8, 24, 24);
    L.vol_lbl       = ui_rect(W - 148, 16, 60, 16);

    L.scrub_bar     = ui_rect(16, 42, W - 32, 26);
    L.scrub_track   = ui_rect(370, 49, W - 560, 12);
    L.time_lbl      = ui_rect(W - 176, 51, 152, 16);

    L.workspace     = ui_rect(16, 76, W - 32, H - 106);
    int half_w      = (L.workspace.w - 16) / 2;
    L.top_left      = ui_rect(16, 76, half_w, 142);
    L.top_right     = ui_rect(16 + half_w + 16, 76, L.workspace.w - half_w - 16, 142);

    L.vis_spec      = ui_rect(16, 226, L.workspace.w, 120);
    L.vis_score     = ui_rect(16, 354, L.workspace.w, H - 384);

    L.console_log   = ui_rect(22, 106, L.workspace.w - 12, L.workspace.h - 74);
    L.console_input = ui_rect(22, L.workspace.y + L.workspace.h - 34, L.workspace.w - 12, 26);

    for (int k = 0; k < 4; k++) {
        L.rack_chips[k] = ui_rect(16, 224 + k * 136, L.workspace.w, 132);
    }

    L.ana_body      = ui_rect(16, 228, L.workspace.w, H - 258);
    L.ana_edit      = ui_rect(L.ana_body.x + L.ana_body.w - 68, L.ana_body.y + 4, 60, 18);

    L.create_jam    = ui_rect(16, 226, L.workspace.w, 68);
    L.create_tracks = ui_rect(16, 302, L.workspace.w, 192);
    L.create_roll   = ui_rect(16, 502, L.workspace.w, H - 532);

    int ilist_w     = 216;
    int icode_w     = (L.workspace.w >= 1240) ? 340 : 270;
    int imid_w      = L.workspace.w - ilist_w - icode_w - 24;
    int ikbd_h      = 96;
    int itop_h      = L.workspace.h - ikbd_h - 10;
    L.instr_list    = ui_rect(L.workspace.x, L.workspace.y, ilist_w, itop_h);
    L.instr_units   = ui_rect(L.workspace.x + ilist_w + 12, L.workspace.y, imid_w, 84);
    L.instr_editor  = ui_rect(L.workspace.x + ilist_w + 12, L.workspace.y + 92, imid_w, itop_h - 92);
    L.instr_code    = ui_rect(L.workspace.x + ilist_w + 12 + imid_w + 12, L.workspace.y, icode_w, itop_h);
    L.instr_kbd     = ui_rect(L.workspace.x, L.workspace.y + itop_h + 10, L.workspace.w, ikbd_h);
    return L;
}

#ifndef M_PI
#define M_PI 3.14159265358979323846
#endif

/* Retro C64-inspired palette */
typedef struct { uint8_t r, g, b, a; } Color;

typedef struct ScoreNote {
    double  start_sec;
    double  end_sec;
    uint8_t voice;
    uint8_t midi;
    uint8_t wave;
    uint8_t pan;
} ScoreNote;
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

static void cmd_log_push_line(GuiState *gui, const char *line) {
    if (!line || !line[0]) return;
    if (gui->cmd_log_count < 32) {
        snprintf(gui->cmd_log[gui->cmd_log_count++], 120, "%s", line);
    } else {
        for (int i = 0; i < 31; i++) {
            memcpy(gui->cmd_log[i], gui->cmd_log[i + 1], 120);
        }
        snprintf(gui->cmd_log[31], 120, "%s", line);
    }
}

static void cmd_log_push(GuiState *gui, const char *msg) {
    if (!msg || !msg[0]) return;
    const char *p = msg;
    while (*p) {
        const char *nl = strchr(p, '\n');
        if (!nl) {
            cmd_log_push_line(gui, p);
            break;
        }
        char line[120];
        size_t len = (size_t)(nl - p);
        if (len >= sizeof(line)) len = sizeof(line) - 1;
        memcpy(line, p, len);
        line[len] = '\0';
        cmd_log_push_line(gui, line);
        p = nl + 1;
    }
}

static void scrub_to_x(const GuiLayout *L, CliContext *cli, int mx) {
    const int sx = L->scrub_track.x, sw = L->scrub_track.w > 1 ? L->scrub_track.w : 1;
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
            if (!is_dir && !has_ext(ent->d_name, ".rslab") &&
                !has_ext(ent->d_name, ".sid") &&
                !has_ext(ent->d_name, ".vgz") &&
                !has_ext(ent->d_name, ".vgm")) {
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
        snprintf(cmd, sizeof(cmd), "load \"%s\"", full);
        cli_execute(cli, cmd, reply, sizeof(reply));
        cmd_log_push(gui, reply);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
        gui->load_dialog_open = false;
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

static void gui_default_save_name(CliContext *cli, const char *ext, char *out, size_t cap) {
    char src[128] = {0};
    SDL_LockMutex(cli->lock);
    snprintf(src, sizeof(src), "%s", cli->script->filename);
    SDL_UnlockMutex(cli->lock);

    const char *base = strrchr(src, '/');
    base = base ? (base + 1) : src;
    if (!base[0]) {
        snprintf(out, cap, "output%s", ext);
        return;
    }
    char stem[112];
    snprintf(stem, sizeof(stem), "%s", base);
    char *dot = strrchr(stem, '.');
    if (dot && dot != stem) *dot = '\0';
    snprintf(out, cap, "%s%s", stem, ext);
}

static bool has_ext_ci(const char *path, const char *ext) {
    size_t plen = strlen(path), elen = strlen(ext);
    return (plen >= elen && strcasecmp(path + plen - elen, ext) == 0);
}

static void execute_save_dialog(GuiState *gui, CliContext *cli, bool force) {
    if (!gui->save_filename[0]) return;
    char full[768];
    if (force && gui->confirm_overwrite_path[0]) {
        snprintf(full, sizeof(full), "%s", gui->confirm_overwrite_path);
    } else if (gui->save_filename[0] == '/') {
        snprintf(full, sizeof(full), "%s", gui->save_filename);
    } else {
        snprintf(full, sizeof(full), "%s/%s", gui->save_dir[0] ? gui->save_dir : ".", gui->save_filename);
    }

    if (!force) {
        struct stat st;
        if (stat(full, &st) == 0) {
            snprintf(gui->confirm_overwrite_path, sizeof(gui->confirm_overwrite_path), "%s", full);
            gui->save_dialog_open = false;
            gui->confirm_overwrite_open = true;
            return;
        }
    }

    char cmd[820], reply[200];
    if (has_ext_ci(full, ".asm") || (gui->save_is_listing && !has_ext_ci(full, ".sid") && !has_ext_ci(full, ".wav"))) {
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
        gui->confirm_overwrite_open = false;
        gui->confirm_overwrite_path[0] = '\0';
        return;
    }

    if (has_ext_ci(full, ".sid")) {
        snprintf(cmd, sizeof(cmd), "savesid %s", full);
    } else if (has_ext_ci(full, ".wav")) {
        snprintf(cmd, sizeof(cmd), "savewav %s", full);
    } else {
        snprintf(cmd, sizeof(cmd), "save %s", full);
    }
    cli_execute(cli, cmd, reply, sizeof(reply));
    cmd_log_push(gui, reply);
    snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
    gui->save_dialog_open = false;
    gui->confirm_overwrite_open = false;
    gui->confirm_overwrite_path[0] = '\0';
}

static bool cmd_in_path(const char *bin) {
    if (!bin || !bin[0]) return false;
    if (strchr(bin, '/')) return access(bin, X_OK) == 0;
    const char *path_env = getenv("PATH");
    if (!path_env) return false;
    char copy[2048];
    snprintf(copy, sizeof(copy), "%s", path_env);
    char *saveptr = NULL;
    for (char *dir = strtok_r(copy, ":", &saveptr); dir; dir = strtok_r(NULL, ":", &saveptr)) {
        char cand[1024];
        snprintf(cand, sizeof(cand), "%s/%s", dir[0] ? dir : ".", bin);
        if (access(cand, X_OK) == 0) return true;
    }
    return false;
}

static bool editor_is_gui(const char *ed) {
    if (!ed || !ed[0]) return false;
    if (strstr(ed, "-nw") || strstr(ed, "--no-window-system")) return false;
    char first[256];
    snprintf(first, sizeof(first), "%s", ed);
    for (int i = 0; first[i]; i++) {
        if (first[i] == ' ' || first[i] == '\t') { first[i] = '\0'; break; }
    }
    const char *base = strrchr(first, '/');
    base = base ? (base + 1) : first;
    static const char *const gui_eds[] = {
        "emacs", "gvim", "gedit", "xed", "kate", "kwrite",
        "mousepad", "leafpad", "pluma", "geany", "code", "codium",
        "subl", "xdg-open", NULL
    };
    for (int i = 0; gui_eds[i]; i++) {
        if (strcmp(base, gui_eds[i]) == 0) return true;
    }
    return false;
}

static const char *find_terminal_emulator(const char **out_flag1, const char **out_flag2) {
    *out_flag1 = "-e";
    *out_flag2 = NULL;
    const char *term_env = getenv("TERMINAL");
    if (term_env && term_env[0] && cmd_in_path(term_env)) return term_env;

    static const struct { const char *bin; const char *f1; const char *f2; } terms[] = {
        { "x-terminal-emulator", "-e", NULL },
        { "gnome-terminal",      "--wait", "--" },
        { "xfce4-terminal",      "--disable-server", "-x" },
        { "konsole",             "-e", NULL },
        { "mate-terminal",       "--disable-factory", "-x" },
        { "kitty",               "-e", NULL },
        { "alacritty",           "-e", NULL },
        { "xterm",               "-e", NULL },
    };
    for (size_t i = 0; i < sizeof(terms) / sizeof(terms[0]); i++) {
        if (cmd_in_path(terms[i].bin)) {
            *out_flag1 = terms[i].f1;
            *out_flag2 = terms[i].f2;
            return terms[i].bin;
        }
    }
    return NULL;
}

static void gui_edit_rslab_script(GuiState *gui, CliContext *cli) {
    if (gui->edit_pid > 0) {
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Editor already open (PID %d)...", gui->edit_pid);
        return;
    }

    char edit_path[768] = {0};
    SDL_LockMutex(cli->lock);
    if (!cli->script->script_text || !cli->script->script_text[0]) {
        SDL_UnlockMutex(cli->lock);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "No RSLAB Script loaded to edit.");
        return;
    }
    if (cli->script->filename[0] && has_ext_ci(cli->script->filename, ".rslab")) {
        snprintf(edit_path, sizeof(edit_path), "%s", cli->script->filename);
    } else {
        snprintf(edit_path, sizeof(edit_path), "/tmp/rslab_edit.rslab");
        FILE *f = fopen(edit_path, "wb");
        if (!f) {
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Cannot write temp file '%s'", edit_path);
            return;
        }
        fwrite(cli->script->script_text, 1, strlen(cli->script->script_text), f);
        fclose(f);
    }
    SDL_UnlockMutex(cli->lock);

    const char *ed = getenv("VISUAL");
    if (!ed || !ed[0]) ed = getenv("EDITOR");
    if (!ed || !ed[0]) ed = "nano";

    bool is_gui = editor_is_gui(ed);
    const char *tf1 = NULL, *tf2 = NULL;
    const char *term = is_gui ? NULL : find_terminal_emulator(&tf1, &tf2);

    pid_t pid = fork();
    if (pid < 0) {
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Failed to fork editor process");
        return;
    }
    if (pid == 0) {
        setsid();
        setenv("RSL_ED_FILE", edit_path, 1);
        char sh_cmd[1024];
        snprintf(sh_cmd, sizeof(sh_cmd), "%s \"$RSL_ED_FILE\"", ed);
        if (is_gui) {
            execl("/bin/sh", "sh", "-c", sh_cmd, (char *)NULL);
        } else if (term) {
            if (tf2) {
                execlp(term, term, tf1, tf2, "/bin/sh", "-c", sh_cmd, (char *)NULL);
            } else {
                execlp(term, term, tf1, "/bin/sh", "-c", sh_cmd, (char *)NULL);
            }
        } else if (isatty(STDIN_FILENO)) {
            execl("/bin/sh", "sh", "-c", sh_cmd, (char *)NULL);
        } else {
            execlp("xdg-open", "xdg-open", edit_path, (char *)NULL);
        }
        _exit(127);
    }

    gui->edit_pid = (int)pid;
    snprintf(gui->edit_pending_path, sizeof(gui->edit_pending_path), "%s", edit_path);
    snprintf(gui->status_msg, sizeof(gui->status_msg), "Editing in %s%s...",
             ed, (!is_gui && term) ? " (terminal)" : "");
}

static void gui_poll_editor(GuiState *gui) {
    if (gui->edit_pid <= 0) return;
    int status = 0;
    pid_t res = waitpid((pid_t)gui->edit_pid, &status, WNOHANG);
    if (res > 0 || (res < 0 && errno == ECHILD)) {
        gui->edit_pid = 0;
        snprintf(gui->confirm_reload_path, sizeof(gui->confirm_reload_path), "%s", gui->edit_pending_path);
        gui->edit_pending_path[0] = '\0';
        gui->confirm_reload_open = true;
    }
}

static void execute_reload_after_edit(GuiState *gui, CliContext *cli) {
    if (!gui->confirm_reload_path[0]) {
        gui->confirm_reload_open = false;
        return;
    }
    char cmd[820], reply[200];
    snprintf(cmd, sizeof(cmd), "load \"%s\"", gui->confirm_reload_path);
    cli_execute(cli, cmd, reply, sizeof(reply));
    cmd_log_push(gui, reply);
    snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
    gui->confirm_reload_open = false;
    gui->confirm_reload_path[0] = '\0';
}

bool gui_init(GuiState *gui) {
    memset(gui, 0, sizeof(*gui));
    gui->mode = GUI_MODE_VISUAL;
    gui->active_voice = 0;
    gui->voice_bank = 0;
    gui->scope_voice = -1;
    gui->analysis_sample_frames = sidfile_use_sample_frames();
    gui->analysis_window = 256;
    gui->analysis_view = 0;
    gui->score_window_sec = 8.0;
    gui->hover_voice = -1;
    gui->scr_selected_line = -1;
    gui->seq_bpm = 120;
    for (int i = 0; i < 24; i++) gui->midi_voice_note[i] = -1;
    gui->jam_metronome = true;
    gui->jam_leadin = true;
    gui->jam_rec_pad_ch = 9;    /* MIDI Ch 10 (drum pads) */
    gui->jam_rec_pad_note = 43; /* Pad 8 (Bank A top-right) */
    instr_bank_init(&gui->instr_bank);
    gui->instr_sel = 0;
    gui->instr_unit_sel = 0;
    gui->instr_oct = 3;
    gui->instr_held_note = -1;
    gui->jam_cur_instr = 2; /* warm_epiano */
    gui->jam_arm_track = -1;
    for (int s = 0; s < 16; s++) {
        gui->seq_note[0][s] = 0; /* C3 */
        gui->seq_note[1][s] = 5; /* C4 */
        gui->seq_note[2][s] = 7; /* E4 */
    }
    midi_init(&gui->midi);
    cmd_log_push(gui, "Retro Sound Lab CMD console ready. Type 'help', 'poke $D404 $21', or 'load <file>'.");
    if (gui->midi.connected) {
        char mmsg[128];
        snprintf(mmsg, sizeof(mmsg), "MIDI connected: %s (%d port%s)",
                 gui->midi.device_name, gui->midi.port_count, gui->midi.port_count == 1 ? "" : "s");
        cmd_log_push(gui, mmsg);
        snprintf(gui->status_msg, sizeof(gui->status_msg),
                 "MIDI detected: %s (%d port%s) | Click CREATE to jam or LOAD... to open files.",
                 gui->midi.device_name, gui->midi.port_count, gui->midi.port_count == 1 ? "" : "s");
    } else {
        snprintf(gui->status_msg, sizeof(gui->status_msg),
                 "No USB MIDI controller detected | Click LOAD... to open *.rslab/*.sid/*.vgz, or CMD> below.");
    }

    gui->window = SDL_CreateWindow(
        "Retro Sound Lab - Multi-Chip Rack (SID / YM2612 / YM2608)",
        SDL_WINDOWPOS_CENTERED, SDL_WINDOWPOS_CENTERED,
        WIN_W, WIN_H, SDL_WINDOW_SHOWN | SDL_WINDOW_RESIZABLE | SDL_WINDOW_MAXIMIZED
    );
    if (!gui->window) return false;
    SDL_SetWindowMinimumSize(gui->window, WIN_W, 760);
    SDL_GetWindowSize(gui->window, &gui->win_w, &gui->win_h);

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
    browser_scan_dir(gui, gui->browser_dir);
    return true;
}

void gui_destroy(GuiState *gui) {
    midi_close(&gui->midi);
    cpu6502_disasm_free(&gui->dis_listing);
    cpu6502_disasm_free(&gui->scr_listing);
    free(gui->score_notes);
    gui->score_notes = NULL;
    gui->score_count = 0;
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

static void gui_build_score_notes(GuiState *gui, CliContext *cli) {
    free(gui->score_notes);
    gui->score_notes = NULL;
    gui->score_count = 0;
    gui->score_voices = 0;

    SoundRack *sim = (SoundRack *)calloc(1, sizeof(SoundRack));
    RslabScript *sim_sc = (RslabScript *)malloc(sizeof(RslabScript));
    if (!sim || !sim_sc) {
        free(sim); free(sim_sc);
        return;
    }

    SDL_LockMutex(cli->lock);
    *sim = *cli->rack;
    bool ok = cli->script->loaded && script_clone(sim_sc, cli->script);
    SDL_UnlockMutex(cli->lock);

    if (!ok) {
        free(sim); free(sim_sc);
        return;
    }

    script_reset_playback(sim_sc);
    sim_sc->loaded = true;
    sim_sc->running = true;
    double dur = sim_sc->total_sec > 0.0 ? sim_sc->total_sec : script_total_duration_sec(sim_sc);
    if (dur <= 0.0) dur = 16.0;
    if (dur > 300.0) dur = 300.0;

    int tv = rack_total_voices(sim);
    if (tv > 24) tv = 24;
    gui->score_voices = tv;

    int cap = 1024;
    ScoreNote *notes = (ScoreNote *)malloc((size_t)cap * sizeof(ScoreNote));
    if (!notes) {
        script_free_clone(sim_sc);
        free(sim_sc); free(sim);
        return;
    }
    int count = 0;

    bool active[24] = {0};
    double st[24] = {0};
    uint8_t smidi[24] = {0}, swave[24] = {0}, span[24] = {0};

    const double dt = 0.01;
    int steps = (int)(dur / dt) + 1;
    for (int s = 0; s <= steps; s++) {
        double t = (double)s * dt;
        if (s > 0) script_tick(sim_sc, sim, dt);
        for (int v = 0; v < tv; v++) {
            bool gate = rack_get_voice_gate(sim, v);
            double hz = rack_get_voice_freq_hz(sim, v);
            int midi = (hz >= 15.0) ? (int)(69.0 + 12.0 * log2(hz / 440.0) + 0.5) : 0;
            if (midi < 0) midi = 0;
            if (midi > 127) midi = 127;

            uint8_t wave = 0, pan = 128;
            int c = 0, lv = 0;
            if (rack_map_voice(sim, v, &c, &lv) && sim->chips[c].type == CHIP_SID) {
                wave = (sim->chips[c].sid.regs[lv * 7 + 4] >> 4) & 0x0F;
                pan = sim->chips[c].sid.regs[30 + lv];
            }

            if (active[v] && (!gate || (midi > 0 && midi != smidi[v]))) {
                if (count >= cap && cap < 65536) {
                    int ncap = cap * 2;
                    ScoreNote *nn = (ScoreNote *)realloc(notes, (size_t)ncap * sizeof(ScoreNote));
                    if (nn) { notes = nn; cap = ncap; }
                }
                if (count < cap) {
                    notes[count++] = (ScoreNote){
                        .start_sec = st[v], .end_sec = t,
                        .voice = (uint8_t)v, .midi = smidi[v],
                        .wave = swave[v], .pan = span[v]
                    };
                }
                active[v] = false;
            }
            if (!active[v] && gate && midi > 0) {
                active[v] = true;
                st[v] = t;
                smidi[v] = (uint8_t)midi;
                swave[v] = wave;
                span[v] = pan;
            }
        }
    }
    for (int v = 0; v < tv; v++) {
        if (active[v] && count < cap) {
            notes[count++] = (ScoreNote){
                .start_sec = st[v], .end_sec = dur,
                .voice = (uint8_t)v, .midi = smidi[v],
                .wave = swave[v], .pan = span[v]
            };
        }
    }

    gui->score_notes = notes;
    gui->score_count = count;
    gui->score_bpm = (sim_sc->bpm > 20.0) ? sim_sc->bpm : 120.0;

    script_free_clone(sim_sc);
    free(sim_sc);
    free(sim);
}

static void gui_sync_analysis_listings(GuiState *gui, CliContext *cli) {
    bool rebuild_score = false;
    SDL_LockMutex(cli->lock);
    uint32_t gen = cli->script->doc_gen;
    if (gen != gui->cached_doc_gen) {
        cpu6502_disasm_free(&gui->dis_listing);
        if (cli->script->sid_raw && cli->script->sid_raw_len > 0) {
            cpu6502_disasm_sid(cli->script->sid_raw, cli->script->sid_raw_len,
                               cli->script->sid_stats, &gui->dis_listing);
        }
        cpu6502_disasm_free(&gui->scr_listing);
        if (cli->script->script_text && cli->script->script_text[0]) {
            gui_load_text_listing(&gui->scr_listing, cli->script->script_text);
        }
        gui->dis_scroll = 0;
        gui->scr_scroll = 0;
        gui->scr_selected_line = -1;
        gui->inspect_valid = false;
        gui->inspect_time_sec = 0.0;
        gui->cached_doc_gen = gen;
        rebuild_score = true;
    }
    SDL_UnlockMutex(cli->lock);
    if (rebuild_score) {
        gui_build_score_notes(gui, cli);
    }
}

static bool gui_parse_line_time_sec(const char *ln, double bpm, double clk, double *out_sec) {
    if (!ln) return false;
    while (*ln == ' ' || *ln == '\t') ln++;
    if (strncasecmp(ln, "cycle(", 6) == 0) {
        double c = strtod(ln + 6, NULL);
        *out_sec = c / (clk > 0.0 ? clk : 985248.0);
        return true;
    }
    if (strncasecmp(ln, "beat(", 5) == 0) {
        double b = strtod(ln + 5, NULL);
        *out_sec = b * (60.0 / (bpm > 0.0 ? bpm : 120.0));
        return true;
    }
    if (strncasecmp(ln, "milli(", 6) == 0) {
        double m = strtod(ln + 6, NULL);
        *out_sec = m / 1000.0;
        return true;
    }
    return false;
}

static void gui_eval_rslab_at_time(GuiState *gui, CliContext *cli, double target_sec) {
    SoundRack *sim = (SoundRack *)calloc(1, sizeof(SoundRack));
    RslabScript *sim_sc = (RslabScript *)malloc(sizeof(RslabScript));
    if (!sim || !sim_sc) {
        free(sim); free(sim_sc);
        return;
    }

    SDL_LockMutex(cli->lock);
    *sim = *cli->rack;
    bool ok = script_clone(sim_sc, cli->script);
    SDL_UnlockMutex(cli->lock);

    if (!ok) {
        free(sim); free(sim_sc);
        return;
    }

    rack_reset(sim);
    if (sim->num_chips > 0) {
        if (gui->inspect_chip < 0) gui->inspect_chip = 0;
        if (gui->inspect_chip >= sim->num_chips) gui->inspect_chip = sim->num_chips - 1;
    }
    sim_sc->loaded = true;
    sim_sc->running = true; /* preserve gate bits during seek */
    script_seek(sim_sc, sim, target_sec);

    gui->inspect_time_sec = sim_sc->elapsed_sec;
    gui->inspect_valid = true;
    if (sim->num_chips > 0) {
        const ChipSlot *cs = &sim->chips[gui->inspect_chip];
        gui->inspect_chip_type = cs->type;
        if (cs->type == CHIP_SID) {
            for (int i = 0; i < SID_NUM_REGS; i++) {
                gui->inspect_regs[i] = sid_peek(&cs->sid, (uint16_t)(SID_BASE_ADDR + i));
            }
        }
    }

    script_free_clone(sim_sc);
    free(sim_sc);
    free(sim);
}

static bool gui_line_block_time(const char *ln, double bpm, double clk, double prev_t, double *out_t) {
    if (!ln) return false;
    const char *p = ln;
    while (*p == ' ' || *p == '\t') p++;
    bool rel = false;
    if (*p == '+') {
        rel = true;
        p++;
        while (*p == ' ' || *p == '\t') p++;
    }
    double dt = 0.0;
    if (!gui_parse_line_time_sec(p, bpm, clk, &dt)) return false;
    *out_t = rel ? (prev_t + dt) : dt;
    return true;
}

static void gui_select_script_block(GuiState *gui, CliContext *cli, int idx, double t, bool show_header) {
    if (idx < 0 || idx >= gui->scr_listing.count) return;
    gui->scr_selected_line = idx;
    const int vis_rows = 26;
    if (show_header && idx < vis_rows) {
        gui->scr_scroll = 0;
    } else if (idx < gui->scr_scroll) {
        gui->scr_scroll = idx;
    } else if (idx >= gui->scr_scroll + vis_rows) {
        gui->scr_scroll = idx - vis_rows + 1;
    }
    int max_s = gui->scr_listing.count - vis_rows;
    if (max_s < 0) max_s = 0;
    if (gui->scr_scroll < 0) gui->scr_scroll = 0;
    if (gui->scr_scroll > max_s) gui->scr_scroll = max_s;

    SDL_LockMutex(cli->lock);
    if (cli->script->loaded) {
        script_seek(cli->script, cli->rack, t);
    }
    SDL_UnlockMutex(cli->lock);
    gui_eval_rslab_at_time(gui, cli, t);
}

static void gui_nav_script_block(GuiState *gui, CliContext *cli, SDL_Keycode sym) {
    if (gui->scr_listing.count <= 0) return;
    SDL_LockMutex(cli->lock);
    double bpm = cli->script->bpm;
    double clk = cli->script->clock_hz;
    SDL_UnlockMutex(cli->lock);

    int first_idx = -1, last_idx = -1, prev_idx = -1, next_idx = -1;
    double first_t = 0.0, last_t = 0.0, prev_blk_t = 0.0, next_blk_t = 0.0;
    double cur_t = 0.0;
    int sel = gui->scr_selected_line;

    for (int i = 0; i < gui->scr_listing.count; i++) {
        double t = 0.0;
        if (!gui_line_block_time(gui->scr_listing.lines[i], bpm, clk, cur_t, &t)) continue;
        cur_t = t;
        if (first_idx < 0) { first_idx = i; first_t = t; }
        last_idx = i; last_t = t;
        if (sel >= 0 && i < sel) { prev_idx = i; prev_blk_t = t; }
        if (sel >= 0 && i > sel && next_idx < 0) { next_idx = i; next_blk_t = t; }
    }

    if (first_idx < 0) return;
    if (sym == SDLK_HOME) {
        gui_select_script_block(gui, cli, first_idx, first_t, true);
    } else if (sym == SDLK_END) {
        gui_select_script_block(gui, cli, last_idx, last_t, false);
    } else if (sym == SDLK_UP) {
        if (prev_idx >= 0) gui_select_script_block(gui, cli, prev_idx, prev_blk_t, prev_idx == first_idx);
        else gui_select_script_block(gui, cli, first_idx, first_t, true);
    } else if (sym == SDLK_DOWN) {
        if (sel < 0) gui_select_script_block(gui, cli, first_idx, first_t, true);
        else if (next_idx >= 0) gui_select_script_block(gui, cli, next_idx, next_blk_t, false);
        else gui_select_script_block(gui, cli, last_idx, last_t, false);
    }
}

static void gui_scroll_script_to_time(GuiState *gui, double target_sec, double bpm, double clk) {
    if (gui->scr_listing.count <= 0) return;
    int best_idx = -1;
    double best_diff = 1e30;
    double prev_t = 0.0;
    for (int i = 0; i < gui->scr_listing.count; i++) {
        const char *ln = gui->scr_listing.lines[i];
        if (!ln) continue;
        const char *p = ln;
        while (*p == ' ' || *p == '\t') p++;
        bool rel = false;
        if (*p == '+') {
            rel = true;
            p++;
            while (*p == ' ' || *p == '\t') p++;
        }
        double dt = 0.0;
        if (gui_parse_line_time_sec(p, bpm, clk, &dt)) {
            double t = rel ? (prev_t + dt) : dt;
            prev_t = t;
            double d = fabs(t - target_sec);
            if (d < best_diff) {
                best_diff = d;
                best_idx = i;
            }
        }
    }
    if (best_idx >= 0) {
        gui->scr_selected_line = best_idx;
        const int vis_rows = 26;
        int scroll = best_idx - 4;
        if (scroll < 0) scroll = 0;
        int max_s = gui->scr_listing.count - vis_rows;
        if (max_s < 0) max_s = 0;
        if (scroll > max_s) scroll = max_s;
        gui->scr_scroll = scroll;
    }
}

static void gui_toggle_play_pause(GuiState *gui, CliContext *cli) {
    SDL_LockMutex(cli->lock);
    if (!cli->script->loaded) {
        script_start_demo_for_rack(cli->script, cli->rack);
    } else {
        cli->script->running = !cli->script->running;
        if (!cli->script->running) {
            rack_silence_all(cli->rack);
        } else {
            script_seek(cli->script, cli->rack, cli->script->elapsed_sec);
        }
    }
    bool playing = cli->script->running;
    double elapsed = cli->script->elapsed_sec;
    double bpm = cli->script->bpm;
    double clk = cli->script->clock_hz;
    SDL_UnlockMutex(cli->lock);
    if (!playing) {
        gui_scroll_script_to_time(gui, elapsed, bpm, clk);
        gui_eval_rslab_at_time(gui, cli, elapsed);
    }
    snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", playing ? "Playing" : "Paused");
}

static void gui_sync_script_to_scrub(GuiState *gui, CliContext *cli) {
    if (gui->mode != GUI_MODE_ANALYSIS || gui->analysis_view == 1) return;
    SDL_LockMutex(cli->lock);
    double t = cli->script->elapsed_sec;
    double bpm = cli->script->bpm;
    double clk = cli->script->clock_hz;
    SDL_UnlockMutex(cli->lock);
    if (gui->analysis_view == 0) gui_scroll_script_to_time(gui, t, bpm, clk);
    gui_eval_rslab_at_time(gui, cli, t);
}

static void gui_reimport_analysis(GuiState *gui, CliContext *cli) {
    char fname[128] = {0};
    int song = 1;
    SDL_LockMutex(cli->lock);
    snprintf(fname, sizeof(fname), "%s", cli->script->filename);
    song = cli->script->sid_current_song > 0 ? cli->script->sid_current_song : 1;
    SDL_UnlockMutex(cli->lock);

    if (!fname[0]) {
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Load a .sid file first to re-import.");
        return;
    }
    setenv("RSLAB_SAMPLE_FRAMES", gui->analysis_sample_frames ? "true" : "false", 1);
    char wbuf[16];
    snprintf(wbuf, sizeof(wbuf), "%d", gui->analysis_window);
    setenv("RSLAB_CYCLE_WINDOW", wbuf, 1);

    char cmd[200], reply[200];
    snprintf(cmd, sizeof(cmd), "loadsid \"%s\" %d", fname, song);
    cli_execute(cli, cmd, reply, sizeof(reply));
    cmd_log_push(gui, reply);
    snprintf(gui->status_msg, sizeof(gui->status_msg), "%s", reply);
}

static const InstrumentDef *gui_get_bank_instr(const GuiState *gui, int idx) {
    if (gui->instr_bank.count <= 0) return NULL;
    if (idx < 0 || idx >= gui->instr_bank.count) idx = 0;
    return &gui->instr_bank.items[idx];
}

static const char *gui_instr_wave_sym(uint8_t wave) {
    if (wave & SID_CTRL_NOISE) return "NOISE";
    if (wave & SID_CTRL_PULSE) return "PULSE";
    if (wave & SID_CTRL_SAW)   return "SAW";
    return "TRI";
}

static void gui_emit_unit_setup(char *buf, size_t cap, size_t *len, int voice_1based, const InstrumentUnit *u, const char *instr_id) {
    if (!u || !u->enabled) return;
    if (u->kind == INSTR_UNIT_FM) {
        const char *patch_sym = NULL;
        if (strcmp(instr_id, "warm_epiano") == 0) patch_sym = "EPIANO";
        else if (strcmp(instr_id, "handbell") == 0 || strcmp(instr_id, "hybrid_bell_pad") == 0) patch_sym = "HANDBELL";
        else if (strcmp(instr_id, "synth_bass") == 0) patch_sym = "BASS";
        else if (strcmp(instr_id, "chiptune_lead") == 0) patch_sym = "LEAD";
        if (patch_sym) {
            *len += (size_t)snprintf(buf + *len, cap - *len, "v%d.patch = %s; ", voice_1based, patch_sym);
        }
        *len += (size_t)snprintf(buf + *len, cap - *len,
                                 "v%d.algo = %u; v%d.fb = %u; v%d.pan = %u;\n",
                                 voice_1based, (unsigned)u->algo,
                                 voice_1based, (unsigned)u->fb,
                                 voice_1based, (unsigned)u->pan);
    } else {
        *len += (size_t)snprintf(buf + *len, cap - *len,
                                 "v%d.wave = %s; v%d.pw = %u; v%d.attack = %u; v%d.decay = %u; v%d.sustain = %u; v%d.release = %u; v%d.pan = %u;",
                                 voice_1based, gui_instr_wave_sym(u->wave),
                                 voice_1based, (unsigned)u->pw,
                                 voice_1based, (unsigned)u->attack,
                                 voice_1based, (unsigned)u->decay,
                                 voice_1based, (unsigned)u->sustain,
                                 voice_1based, (unsigned)u->release,
                                 voice_1based, (unsigned)u->pan);
        if (u->detune_cents != 0) {
            *len += (size_t)snprintf(buf + *len, cap - *len, " v%d.virt_detune = %d;", voice_1based, (int)u->detune_cents);
        }
        *len += (size_t)snprintf(buf + *len, cap - *len, "\n");
    }
}

static void gui_apply_live_patch(GuiState *gui, CliContext *cli) {
    const InstrumentDef *def = gui_get_bank_instr(gui, gui->jam_cur_instr);
    if (!def) return;
    SDL_LockMutex(cli->lock);
    instr_ensure_rack_for_def(cli->rack, def);
    SDL_UnlockMutex(cli->lock);
}

static void gui_bake_jam_tracks(GuiState *gui, CliContext *cli) {
    bool any_solo = false;
    int used_tracks = 0, active_tracks = 0, total_ev = 0;
    double max_beat = 0.0;
    for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) {
        if (!gui->jam_tracks[t].used) continue;
        used_tracks++;
        if (gui->jam_tracks[t].solo && !gui->jam_tracks[t].muted) any_solo = true;
    }
    for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) {
        const JamTrack *tr = &gui->jam_tracks[t];
        if (!tr->used || tr->muted) continue;
        if (any_solo && !tr->solo) continue;
        active_tracks++;
        const InstrumentDef *def = gui_get_bank_instr(gui, tr->instr);
        int mul = (def && def->unit_count >= 2 && def->units[1].enabled) ? 2 : 1;
        total_ev += tr->event_count * mul;
        if (tr->event_count > 0) {
            double b = tr->events[tr->event_count - 1].beat;
            if (b > max_beat) max_beat = b;
        }
    }

    SDL_LockMutex(cli->lock);
    SoundRack snap = *cli->rack;
    SDL_UnlockMutex(cli->lock);

    if (active_tracks == 0 || total_ev == 0) {
        SDL_LockMutex(cli->lock);
        script_stop_demo(cli->script, cli->rack);
        script_init(cli->script);
        SDL_UnlockMutex(cli->lock);
        snprintf(gui->status_msg, sizeof(gui->status_msg),
                 used_tracks == 0 ? "No recorded tracks yet." : "Active tracks muted or empty.");
        gui_apply_live_patch(gui, cli);
        return;
    }

    typedef struct {
        double  beat;
        int     voice;
        uint8_t midi_note;
        bool    gate_on;
        bool    is_drum;
    } MergedEv;

    MergedEv *merged = (MergedEv *)calloc((size_t)total_ev, sizeof(MergedEv));
    if (!merged) return;

    int tv = rack_total_voices(&snap);
    int tv_mel = (tv > 1) ? (tv - 1) : tv;
    if (tv_mel < 1) tv_mel = 1;
    int slice = tv_mel / active_tracks;
    if (slice < 1) slice = 1;

    size_t cap = 8192 + (size_t)total_ev * 72;
    char *buf = (char *)malloc(cap);
    if (!buf) { free(merged); return; }
    size_t len = 0;

    int bpm = gui->seq_bpm > 20 ? gui->seq_bpm : 120;
    int loop_beats = ((int)(max_beat / 4.0) + 1) * 4;
    if (loop_beats < 4) loop_beats = 4;

    len += (size_t)snprintf(buf + len, cap - len,
        "// Recorded Multi-Track MIDI Jam (%s)\n",
        gui->midi.connected ? gui->midi.device_name : "MIDI Controller");
    for (int c = 0; c < snap.num_chips && len + 64 < cap; c++) {
        len += (size_t)snprintf(buf + len, cap - len, "chip[%d] = %s, %s;\n",
                                c, chip_type_name(snap.chips[c].type), chip_route_name(snap.chips[c].route));
    }
    len += (size_t)snprintf(buf + len, cap - len,
        "bpm = %d;\nloop_beats = %d;\nvol = %u;\nstereo = %s;\n\n",
        bpm, loop_beats, snap.master_vol, snap.stereo ? "STEREO_ON" : "MONO");

    int mcount = 0;
    int t_idx = 0;
    for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) {
        const JamTrack *tr = &gui->jam_tracks[t];
        if (!tr->used || tr->muted) continue;
        if (any_solo && !tr->solo) continue;
        const InstrumentDef *def = gui_get_bank_instr(gui, tr->instr);
        int base_v = (t_idx * slice) % tv_mel;
        int span = (t_idx == active_tracks - 1) ? (tv_mel - base_v) : slice;
        if (span < 1) span = 1;

        bool has_u2 = (def && def->unit_count >= 2 && def->units[1].enabled && span >= 2);
        int span1 = has_u2 ? (span / 2) : span;
        int span2 = has_u2 ? (span - span1) : 0;
        if (span1 < 1) span1 = 1;

        if (def) {
            len += (size_t)snprintf(buf + len, cap - len, "// Track %d: instrument \"%s\"\n", t + 1, def->id);
            for (int sv = 0; sv < span1 && len + 128 < cap; sv++) {
                gui_emit_unit_setup(buf, cap, &len, base_v + sv + 1, &def->units[0], def->id);
            }
            if (has_u2) {
                for (int sv = 0; sv < span2 && len + 128 < cap; sv++) {
                    gui_emit_unit_setup(buf, cap, &len, base_v + span1 + sv + 1, &def->units[1], def->id);
                }
            }
        }

        double u2_delay_beats = has_u2 ? (((double)def->units[1].delay_ms / 1000.0) * ((double)bpm / 60.0)) : 0.0;
        for (int e = 0; e < tr->event_count; e++) {
            const JamEvent *je = &tr->events[e];
            int mapped_v = je->is_drum ? (tv - 1) : (base_v + (je->voice % span1));
            merged[mcount++] = (MergedEv){ je->beat, mapped_v, je->midi_note, je->gate_on, je->is_drum };
            if (has_u2 && !je->is_drum && mcount < total_ev) {
                int mapped_v2 = base_v + span1 + (je->voice % span2);
                merged[mcount++] = (MergedEv){ je->beat + u2_delay_beats, mapped_v2, je->midi_note, je->gate_on, false };
            }
        }
        t_idx++;
    }
    len += (size_t)snprintf(buf + len, cap - len, "\n");

    for (int i = 1; i < mcount; i++) {
        MergedEv key = merged[i];
        int j = i - 1;
        while (j >= 0 && merged[j].beat > key.beat) {
            merged[j + 1] = merged[j];
            j--;
        }
        merged[j + 1] = key;
    }

    int i = 0;
    while (i < mcount && len + 128 < cap) {
        double bt = merged[i].beat;
        len += (size_t)snprintf(buf + len, cap - len, "beat(%.3f) {", bt);
        while (i < mcount && fabs(merged[i].beat - bt) < 0.002 && len + 96 < cap) {
            const MergedEv *me = &merged[i];
            if (me->gate_on) {
                if (me->is_drum) {
                    len += (size_t)snprintf(buf + len, cap - len, " v%d.wave = %s; v%d.freq = %s; v%d.gate = ON;",
                                            me->voice + 1, me->midi_note >= 38 ? "NOISE" : "TRI",
                                            me->voice + 1, me->midi_note >= 38 ? "C5" : "G1", me->voice + 1);
                } else {
                    double hz = 440.0 * pow(2.0, ((double)me->midi_note - 69.0) / 12.0);
                    char nbuf[16];
                    sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));
                    len += (size_t)snprintf(buf + len, cap - len, " v%d.freq = %s; v%d.gate = ON;",
                                            me->voice + 1, nbuf, me->voice + 1);
                }
            } else {
                len += (size_t)snprintf(buf + len, cap - len, " v%d.gate = OFF;", me->voice + 1);
            }
            i++;
        }
        len += (size_t)snprintf(buf + len, cap - len, " }\n");
    }
    free(merged);

    char err[160] = {0};
    SDL_LockMutex(cli->lock);
    script_stop_demo(cli->script, cli->rack);
    script_init(cli->script);
    snprintf(cli->script->title, sizeof(cli->script->title), "Multi-Track MIDI Jam (%d tracks)", active_tracks);
    bool ok = script_parse_text(cli->script, cli->rack, buf, err, sizeof(err));
    if (ok) {
        cli->script->script_text = buf;
        cli->script->doc_gen++;
        cli->script->loaded = true;
        cli->script->running = false;
        script_reset_playback(cli->script);
    } else {
        free(buf);
    }
    SDL_UnlockMutex(cli->lock);

    gui_apply_live_patch(gui, cli);
    if (ok) {
        snprintf(gui->status_msg, sizeof(gui->status_msg),
                 "Baked %d track%s (%d events, %d beats) to RSLAB Script!",
                 active_tracks, active_tracks == 1 ? "" : "s", mcount, loop_beats);
    } else {
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Jam parse error: %s", err);
    }
}

static void gui_start_jam_record(GuiState *gui, CliContext *cli) {
    SDL_LockMutex(cli->lock);
    cli->script->running = false;
    instr_audition_stop_all(&gui->instr_audition, cli->rack);
    rack_silence_all(cli->rack);
    SDL_UnlockMutex(cli->lock);
    gui_apply_live_patch(gui, cli);

    if (gui->jam_arm_track >= 0 && gui->jam_arm_track < GUI_MAX_JAM_TRACKS &&
        gui->jam_tracks[gui->jam_arm_track].used) {
        gui->jam_cur_instr = gui->jam_tracks[gui->jam_arm_track].instr;
    }

    gui->seq_playing = false;
    gui->jam_event_count = 0;
    for (int i = 0; i < 24; i++) gui->midi_voice_note[i] = -1;
    gui->jam_start_ms = SDL_GetTicks();
    gui->jam_leadin_step = 0;
    gui->jam_metro_beat = 0;

    if (gui->jam_leadin) {
        gui->jam_state = JAM_LEADIN;
        SDL_LockMutex(cli->lock);
        rack_trigger_metronome(cli->rack, true);
        SDL_UnlockMutex(cli->lock);
        gui->jam_leadin_step = 1;
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Lead-in: 2 half notes, then 4 quarter notes...");
    } else {
        gui->jam_state = JAM_RECORDING;
        SDL_LockMutex(cli->lock);
        if (cli->script->loaded && cli->script->num_blocks > 0) {
            script_seek(cli->script, cli->rack, 0.0);
            cli->script->running = true;
        }
        if (gui->jam_metronome) {
            rack_trigger_metronome(cli->rack, true);
            gui->jam_metro_beat = 1;
        }
        SDL_UnlockMutex(cli->lock);
        const InstrumentDef *def = gui_get_bank_instr(gui, gui->jam_cur_instr);
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Recording %s track! Play notes or pads...",
                 def ? def->id : "instrument");
    }
}

static void gui_stop_jam_record(GuiState *gui, CliContext *cli) {
    JamState prev = gui->jam_state;
    gui->jam_state = JAM_IDLE;

    SDL_LockMutex(cli->lock);
    cli->script->running = false;
    for (int i = 0; i < 24; i++) gui->midi_voice_note[i] = -1;
    instr_audition_stop_all(&gui->instr_audition, cli->rack);
    rack_silence_all(cli->rack);
    SDL_UnlockMutex(cli->lock);

    if (prev != JAM_RECORDING || gui->jam_event_count == 0) {
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Jam recording stopped (no events captured).");
        return;
    }

    int slot = gui->jam_arm_track;
    if (slot < 0 || slot >= GUI_MAX_JAM_TRACKS) {
        for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) {
            if (!gui->jam_tracks[t].used) { slot = t; break; }
        }
        if (slot < 0) slot = GUI_MAX_JAM_TRACKS - 1;
    }

    JamTrack *tr = &gui->jam_tracks[slot];
    tr->used = true;
    tr->instr = gui->jam_cur_instr;
    tr->muted = false;
    tr->solo = false;
    int cnt = gui->jam_event_count;
    if (cnt > GUI_MAX_TRACK_EVENTS) cnt = GUI_MAX_TRACK_EVENTS;
    tr->event_count = cnt;
    memcpy(tr->events, gui->jam_events, (size_t)cnt * sizeof(JamEvent));

    /* Advance to auto-new-track for the next recording pass */
    gui->jam_arm_track = -1;
    gui_bake_jam_tracks(gui, cli);
}

static void gui_poll_midi_and_jam(GuiState *gui, CliContext *cli) {
    uint32_t now = SDL_GetTicks();
    double bpm = (double)(gui->seq_bpm > 20 ? gui->seq_bpm : 120);
    double beat_ms = 60000.0 / bpm;

    if (gui->jam_state == JAM_LEADIN) {
        static const double lead_beats[6] = { 0.0, 2.0, 4.0, 5.0, 6.0, 7.0 };
        double el_beats = (double)(now - gui->jam_start_ms) / beat_ms;
        while (gui->jam_leadin_step < 6 && el_beats >= lead_beats[gui->jam_leadin_step]) {
            bool accent = (gui->jam_leadin_step == 0 || gui->jam_leadin_step == 2);
            SDL_LockMutex(cli->lock);
            rack_trigger_metronome(cli->rack, accent);
            SDL_UnlockMutex(cli->lock);
            gui->jam_leadin_step++;
        }
        if (el_beats >= 8.0) {
            gui->jam_state = JAM_RECORDING;
            gui->jam_start_ms = now;
            gui->jam_metro_beat = 0;
            SDL_LockMutex(cli->lock);
            if (cli->script->loaded && cli->script->num_blocks > 0) {
                script_seek(cli->script, cli->rack, 0.0);
                cli->script->running = true;
            }
            if (gui->jam_metronome) {
                rack_trigger_metronome(cli->rack, true);
                gui->jam_metro_beat = 1;
            }
            SDL_UnlockMutex(cli->lock);
            const InstrumentDef *def = gui_get_bank_instr(gui, gui->jam_cur_instr);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Recording %s track! Play notes or pads...",
                     def ? def->id : "instrument");
        }
    } else if (gui->jam_state == JAM_RECORDING && gui->jam_metronome) {
        double el_beats = (double)(now - gui->jam_start_ms) / beat_ms;
        while ((double)gui->jam_metro_beat <= el_beats) {
            bool accent = (gui->jam_metro_beat % 4) == 0;
            SDL_LockMutex(cli->lock);
            rack_trigger_metronome(cli->rack, accent);
            SDL_UnlockMutex(cli->lock);
            gui->jam_metro_beat++;
        }
    }

    MidiEvent evs[32];
    int n = midi_poll(&gui->midi, evs, 32);
    if (n <= 0) return;

    SDL_LockMutex(cli->lock);
    int tv = rack_total_voices(cli->rack);
    if (tv < 1) tv = 1;
    if (tv > 24) tv = 24;

    for (int i = 0; i < n; i++) {
        MidiEvent *ev = &evs[i];
        if (ev->type == MIDI_EV_RECORD) {
            SDL_UnlockMutex(cli->lock);
            if (gui->jam_state == JAM_IDLE) gui_start_jam_record(gui, cli);
            else gui_stop_jam_record(gui, cli);
            SDL_LockMutex(cli->lock);
            continue;
        }
        if (ev->type == MIDI_EV_START) {
            SDL_UnlockMutex(cli->lock);
            if (gui->jam_state != JAM_IDLE) gui_stop_jam_record(gui, cli);
            else gui_toggle_play_pause(gui, cli);
            SDL_LockMutex(cli->lock);
            continue;
        }
        if (ev->type == MIDI_EV_STOP) {
            SDL_UnlockMutex(cli->lock);
            if (gui->jam_state != JAM_IDLE) gui_stop_jam_record(gui, cli);
            else if (cli->script->running) gui_toggle_play_pause(gui, cli);
            SDL_LockMutex(cli->lock);
            continue;
        }
        if (ev->type == MIDI_EV_NOTE_ON) {
            if (gui->mode == GUI_MODE_INSTR && gui->instr_sel >= 0 && gui->instr_sel < gui->instr_bank.count) {
                const InstrumentDef *def = &gui->instr_bank.items[gui->instr_sel];
                instr_audition_note_on(&gui->instr_audition, cli->rack, def, ev->note, ev->velocity, now, 0);
                double hz = 440.0 * pow(2.0, ((double)ev->note - 69.0) / 12.0);
                sid_hz_to_note_name(hz, gui->midi_last_note, sizeof(gui->midi_last_note));
                continue;
            }
            if (gui->jam_rec_pad_learn) {
                gui->jam_rec_pad_ch = ev->channel;
                gui->jam_rec_pad_note = ev->note;
                gui->jam_rec_pad_learn = false;
                snprintf(gui->status_msg, sizeof(gui->status_msg),
                         "Dedicated REC pad bound to Ch%u Note #%u!",
                         (unsigned)(ev->channel + 1), (unsigned)ev->note);
                continue;
            }
            if (ev->channel == gui->jam_rec_pad_ch && ev->note == gui->jam_rec_pad_note) {
                SDL_UnlockMutex(cli->lock);
                if (gui->jam_state == JAM_IDLE) gui_start_jam_record(gui, cli);
                else gui_stop_jam_record(gui, cli);
                SDL_LockMutex(cli->lock);
                continue;
            }
            bool is_drum = (ev->channel == 9);
            int target_v = -1;
            if (is_drum) {
                target_v = tv - 1;
                int c_idx = 0, lv = 0;
                if (rack_map_voice(cli->rack, target_v, &c_idx, &lv) && cli->rack->chips[c_idx].type != CHIP_SID) {
                    if (ev->note < 38) {
                        ym_set_algo(&cli->rack->chips[c_idx].ym, lv, 4);
                        ym_set_feedback(&cli->rack->chips[c_idx].ym, lv, 6);
                        rack_set_voice_adsr(cli->rack, target_v, 0, 2, 0, 2);
                        rack_set_voice_freq_hz(cli->rack, target_v, 55.0);
                    } else if (ev->note <= 40) {
                        ym_set_algo(&cli->rack->chips[c_idx].ym, lv, 0);
                        ym_set_feedback(&cli->rack->chips[c_idx].ym, lv, 7);
                        rack_set_voice_adsr(cli->rack, target_v, 0, 3, 0, 2);
                        rack_set_voice_freq_hz(cli->rack, target_v, 220.0);
                    } else {
                        ym_set_algo(&cli->rack->chips[c_idx].ym, lv, 7);
                        ym_set_feedback(&cli->rack->chips[c_idx].ym, lv, 7);
                        rack_set_voice_adsr(cli->rack, target_v, 0, 1, 0, 1);
                        rack_set_voice_freq_hz(cli->rack, target_v, 880.0);
                    }
                } else {
                    rack_set_voice_wave(cli->rack, target_v, ev->note >= 38 ? SID_CTRL_NOISE : SID_CTRL_TRI);
                    rack_set_voice_freq_hz(cli->rack, target_v, ev->note >= 38 ? 523.25 : 55.0);
                }
                rack_set_voice_gate(cli->rack, target_v, true);
                snprintf(gui->midi_last_note, sizeof(gui->midi_last_note), "PAD %u", ev->note);
            } else if (gui->mode == GUI_MODE_CREATE) {
                const InstrumentDef *def = gui_get_bank_instr(gui, gui->jam_cur_instr);
                target_v = (int)(ev->note % 6);
                double hz = 440.0 * pow(2.0, ((double)ev->note - 69.0) / 12.0);
                sid_hz_to_note_name(hz, gui->midi_last_note, sizeof(gui->midi_last_note));
                if (def) {
                    instr_audition_note_on(&gui->instr_audition, cli->rack, def, ev->note, ev->velocity, now, 0);
                }
            } else {
                int key_tv = (tv > 1) ? (tv - 1) : tv;
                for (int k = 0; k < key_tv; k++) {
                    int cand = (gui->active_voice + k) % key_tv;
                    if (gui->midi_voice_note[cand] == ev->note) { target_v = cand; break; }
                }
                if (target_v < 0) {
                    for (int k = 0; k < key_tv; k++) {
                        int cand = (gui->active_voice + k) % key_tv;
                        if (gui->midi_voice_note[cand] < 0) { target_v = cand; break; }
                    }
                }
                if (target_v < 0) {
                    target_v = 0;
                    for (int k = 1; k < key_tv; k++) {
                        if (gui->midi_voice_age[k] < gui->midi_voice_age[target_v]) target_v = k;
                    }
                }
                double hz = 440.0 * pow(2.0, ((double)ev->note - 69.0) / 12.0);
                sid_hz_to_note_name(hz, gui->midi_last_note, sizeof(gui->midi_last_note));
                gui->midi_voice_note[target_v] = ev->note;
                gui->midi_voice_age[target_v] = ++gui->midi_note_seq;
                rack_set_voice_freq_hz(cli->rack, target_v, hz);
                rack_set_voice_gate(cli->rack, target_v, true);
            }

            if (gui->jam_state == JAM_RECORDING && gui->jam_event_count < GUI_MAX_JAM_EVENTS) {
                double bt = (double)(now - gui->jam_start_ms) / beat_ms;
                gui->jam_events[gui->jam_event_count++] = (JamEvent){ bt, target_v, ev->note, true, is_drum, ev->velocity };
            }
        } else if (ev->type == MIDI_EV_NOTE_OFF) {
            if (gui->mode == GUI_MODE_INSTR) {
                instr_audition_note_off(&gui->instr_audition, cli->rack, ev->note);
                continue;
            }
            if (ev->channel == gui->jam_rec_pad_ch && ev->note == gui->jam_rec_pad_note) {
                continue;
            }
            bool is_drum = (ev->channel == 9);
            if (is_drum) {
                int target_v = tv - 1;
                rack_set_voice_gate(cli->rack, target_v, false);
                if (gui->jam_state == JAM_RECORDING && gui->jam_event_count < GUI_MAX_JAM_EVENTS) {
                    double bt = (double)(now - gui->jam_start_ms) / beat_ms;
                    gui->jam_events[gui->jam_event_count++] = (JamEvent){ bt, target_v, ev->note, false, true, 0 };
                }
            } else if (gui->mode == GUI_MODE_CREATE) {
                instr_audition_note_off(&gui->instr_audition, cli->rack, ev->note);
                if (gui->jam_state == JAM_RECORDING && gui->jam_event_count < GUI_MAX_JAM_EVENTS) {
                    double bt = (double)(now - gui->jam_start_ms) / beat_ms;
                    gui->jam_events[gui->jam_event_count++] = (JamEvent){ bt, (int)(ev->note % 6), ev->note, false, false, 0 };
                }
            } else {
                for (int k = 0; k < tv; k++) {
                    if (gui->midi_voice_note[k] == ev->note) {
                        gui->midi_voice_note[k] = -1;
                        rack_set_voice_gate(cli->rack, k, false);
                        if (gui->jam_state == JAM_RECORDING && gui->jam_event_count < GUI_MAX_JAM_EVENTS) {
                            double bt = (double)(now - gui->jam_start_ms) / beat_ms;
                            gui->jam_events[gui->jam_event_count++] = (JamEvent){ bt, k, ev->note, false, false, 0 };
                        }
                    }
                }
            }
        } else if (ev->type == MIDI_EV_PITCHBEND) {
            double semis = ((double)ev->value / 8192.0) * 2.0;
            for (int k = 0; k < tv; k++) {
                if (gui->midi_voice_note[k] >= 0) {
                    double hz = 440.0 * pow(2.0, ((double)gui->midi_voice_note[k] - 69.0 + semis) / 12.0);
                    rack_set_voice_freq_hz(cli->rack, k, hz);
                }
            }
        }
    }
    SDL_UnlockMutex(cli->lock);
}

static void gui_ve_load_from_scrubber(GuiState *gui, CliContext *cli) {
    SoundRack *sim = (SoundRack *)calloc(1, sizeof(SoundRack));
    RslabScript *sim_sc = (RslabScript *)malloc(sizeof(RslabScript));
    if (!sim || !sim_sc) {
        free(sim); free(sim_sc);
        return;
    }

    SDL_LockMutex(cli->lock);
    *sim = *cli->rack;
    bool has_sc = cli->script->loaded && script_clone(sim_sc, cli->script);
    double target_sec = cli->script->elapsed_sec;
    SDL_UnlockMutex(cli->lock);

    if (has_sc) {
        sim_sc->loaded = true;
        sim_sc->running = true;
        script_seek(sim_sc, sim, target_sec);
    }

    int tv = rack_total_voices(sim);
    if (tv < 1) tv = 1;
    if (gui->ve_voice < 0) gui->ve_voice = 0;
    if (gui->ve_voice >= tv) gui->ve_voice = tv - 1;

    int c = 0, lv = 0;
    if (rack_map_voice(sim, gui->ve_voice, &c, &lv) && sim->chips[c].type == CHIP_SID) {
        const SidChip *sid = &sim->chips[c].sid;
        int b = lv * 7;
        uint8_t ctrl = sid->regs[b + 4];
        uint8_t ad   = sid->regs[b + 5];
        uint8_t sr   = sid->regs[b + 6];
        gui->ve_wave    = ctrl & 0xF0;
        gui->ve_pw      = (uint16_t)(sid->regs[b + 2] | ((uint16_t)(sid->regs[b + 3] & 0x0F) << 8));
        gui->ve_attack  = (ad >> 4) & 0x0F;
        gui->ve_decay   = ad & 0x0F;
        gui->ve_sustain = (sr >> 4) & 0x0F;
        gui->ve_release = sr & 0x0F;
        gui->ve_sync    = (ctrl & SID_CTRL_SYNC) != 0;
        gui->ve_ring    = (ctrl & SID_CTRL_RING) != 0;
        gui->ve_filter  = (sid->regs[0x17] & (1 << lv)) != 0;
        gui->ve_pan     = sid->regs[30 + lv];
    } else {
        gui->ve_wave    = SID_CTRL_SAW;
        gui->ve_pw      = 2048;
        gui->ve_attack  = 1;
        gui->ve_decay   = 5;
        gui->ve_sustain = 10;
        gui->ve_release = 5;
        gui->ve_sync    = false;
        gui->ve_ring    = false;
        gui->ve_filter  = false;
        gui->ve_pan     = 128;
    }

    double hz = rack_get_voice_freq_hz(sim, gui->ve_voice);
    if (hz >= 15.0) {
        int m = (int)(69.0 + 12.0 * log2(hz / 440.0) + 0.5);
        if (m < 24) m = 24;
        if (m > 108) m = 108;
        gui->ve_note_midi = m;
    } else if (gui->ve_note_midi < 24 || gui->ve_note_midi > 108) {
        gui->ve_note_midi = 60; /* C4 */
    }

    if (has_sc) script_free_clone(sim_sc);
    free(sim_sc);
    free(sim);
}

static void gui_ve_apply_to_rack(GuiState *gui, CliContext *cli, bool update_note_gate) {
    SDL_LockMutex(cli->lock);
    int c = 0, lv = 0;
    if (rack_map_voice(cli->rack, gui->ve_voice, &c, &lv) && cli->rack->chips[c].type == CHIP_SID) {
        SidChip *sid = &cli->rack->chips[c].sid;
        int b = lv * 7;
        sid_poke(sid, (uint16_t)(b + 2), (uint8_t)(gui->ve_pw & 0xFF));
        sid_poke(sid, (uint16_t)(b + 3), (uint8_t)((gui->ve_pw >> 8) & 0x0F));
        sid_poke(sid, (uint16_t)(b + 5), (uint8_t)((gui->ve_attack << 4) | (gui->ve_decay & 0x0F)));
        sid_poke(sid, (uint16_t)(b + 6), (uint8_t)((gui->ve_sustain << 4) | (gui->ve_release & 0x0F)));
        uint8_t ctrl = (uint8_t)(gui->ve_wave & 0xF0);
        if (gui->ve_sync) ctrl |= SID_CTRL_SYNC;
        if (gui->ve_ring) ctrl |= SID_CTRL_RING;
        if (update_note_gate ? gui->ve_playing : ((sid->regs[b + 4] & SID_CTRL_GATE) != 0)) {
            ctrl |= SID_CTRL_GATE;
        }
        sid_poke(sid, (uint16_t)(b + 4), ctrl);
        uint8_t resv = sid->regs[0x17];
        if (gui->ve_filter) resv |= (uint8_t)(1 << lv);
        else                resv &= (uint8_t)~(1 << lv);
        sid_poke(sid, 0x17, resv);
        sid_set_pan(sid, lv, gui->ve_pan);
    } else {
        rack_set_voice_wave(cli->rack, gui->ve_voice, gui->ve_wave);
        rack_set_voice_adsr(cli->rack, gui->ve_voice, gui->ve_attack, gui->ve_decay, gui->ve_sustain, gui->ve_release);
        rack_set_voice_pan(cli->rack, gui->ve_voice, gui->ve_pan);
        if (update_note_gate) rack_set_voice_gate(cli->rack, gui->ve_voice, gui->ve_playing);
    }
    if (update_note_gate) {
        double hz = 440.0 * pow(2.0, (double)(gui->ve_note_midi - 69) / 12.0);
        rack_set_voice_freq_hz(cli->rack, gui->ve_voice, hz);
    }
    SDL_UnlockMutex(cli->lock);
}

static void gui_ve_load_preset(GuiState *gui, int p) {
    switch (p) {
        case 0: /* LEAD */
            gui->ve_wave = SID_CTRL_SAW; gui->ve_pw = 2048;
            gui->ve_attack = 1; gui->ve_decay = 5; gui->ve_sustain = 11; gui->ve_release = 5;
            gui->ve_sync = false; gui->ve_ring = false; gui->ve_filter = false;
            break;
        case 1: /* BASS */
            gui->ve_wave = SID_CTRL_PULSE; gui->ve_pw = 1024;
            gui->ve_attack = 0; gui->ve_decay = 6; gui->ve_sustain = 8; gui->ve_release = 4;
            gui->ve_sync = false; gui->ve_ring = false; gui->ve_filter = true;
            break;
        case 2: /* PAD */
            gui->ve_wave = SID_CTRL_SAW; gui->ve_pw = 2048;
            gui->ve_attack = 7; gui->ve_decay = 4; gui->ve_sustain = 11; gui->ve_release = 8;
            gui->ve_sync = false; gui->ve_ring = false; gui->ve_filter = true;
            break;
        case 3: /* PLUCK */
            gui->ve_wave = SID_CTRL_PULSE; gui->ve_pw = 737;
            gui->ve_attack = 0; gui->ve_decay = 6; gui->ve_sustain = 0; gui->ve_release = 3;
            gui->ve_sync = false; gui->ve_ring = false; gui->ve_filter = false;
            break;
        case 4: /* ORGAN */
            gui->ve_wave = SID_CTRL_TRI | SID_CTRL_PULSE; gui->ve_pw = 2048;
            gui->ve_attack = 0; gui->ve_decay = 0; gui->ve_sustain = 15; gui->ve_release = 2;
            gui->ve_sync = false; gui->ve_ring = false; gui->ve_filter = false;
            break;
        case 5: /* PERC */
            gui->ve_wave = SID_CTRL_NOISE; gui->ve_pw = 2048;
            gui->ve_attack = 0; gui->ve_decay = 5; gui->ve_sustain = 0; gui->ve_release = 3;
            gui->ve_sync = false; gui->ve_ring = false; gui->ve_filter = false;
            break;
    }
}

static void gui_ve_write_to_init(GuiState *gui, CliContext *cli) {
    char wbuf[64] = {0};
    if ((gui->ve_wave & 0xF0) == 0) {
        snprintf(wbuf, sizeof(wbuf), "WAVE_OFF");
    } else {
        const char *wn[4] = {"TRI", "SAW", "PULSE", "NOISE"};
        const uint8_t wb[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
        for (int i = 0; i < 4; i++) {
            if (gui->ve_wave & wb[i]) {
                if (wbuf[0]) strncat(wbuf, " | ", sizeof(wbuf) - strlen(wbuf) - 1);
                strncat(wbuf, wn[i], sizeof(wbuf) - strlen(wbuf) - 1);
            }
        }
    }
    double pw_pct = (double)gui->ve_pw * 100.0 / 4096.0;
    int vn = gui->ve_voice + 1;
    char blk[512];
    snprintf(blk, sizeof(blk),
             "cycle(0) {\n"
             "    v%d.pan = %u;\n"
             "    v%d.wave = %s;\n"
             "    v%d.pw = %.1f%%;\n"
             "    v%d.attack = %u;\n"
             "    v%d.decay = %u;\n"
             "    v%d.sustain = %u;\n"
             "    v%d.release = %u;\n"
             "    v%d.sync = %u;\n"
             "    v%d.ring = %u;\n"
             "    v%d.filter = %s;\n"
             "}\n",
             vn, gui->ve_pan, vn, wbuf, vn, pw_pct,
             vn, gui->ve_attack, vn, gui->ve_decay, vn, gui->ve_sustain, vn, gui->ve_release,
             vn, gui->ve_sync ? 1u : 0u, vn, gui->ve_ring ? 1u : 0u,
             vn, gui->ve_filter ? "ON" : "OFF");

    SDL_LockMutex(cli->lock);
    const char *old = cli->script->script_text;
    size_t blk_len = strlen(blk);
    char *new_txt = NULL;
    if (!old || !old[0]) {
        new_txt = (char *)malloc(128 + blk_len);
        if (new_txt) snprintf(new_txt, 128 + blk_len, "chip = SID;\nstereo = STEREO_ON;\n\n%s", blk);
    } else {
        /* Insert right after the last cycle(0) { ... } block, or before first timed block */
        const char *ins = NULL;
        const char *scan = old;
        const char *c0 = NULL;
        while ((c0 = strstr(scan, "cycle(0)")) != NULL) {
            const char *brace = strchr(c0, '{');
            const char *close = brace ? strchr(brace, '}') : NULL;
            if (close) {
                ins = close + 1;
                if (*ins == '\r') ins++;
                if (*ins == '\n') ins++;
                scan = ins;
            } else {
                break;
            }
        }
        if (!ins) {
            const char *b0 = strstr(old, "beat(");
            const char *c1 = strstr(old, "cycle(");
            const char *m0 = strstr(old, "milli(");
            ins = old + strlen(old);
            if (b0 && b0 < ins) ins = b0;
            if (c1 && c1 < ins) ins = c1;
            if (m0 && m0 < ins) ins = m0;
        }
        size_t pre = (size_t)(ins - old);
        size_t suf = strlen(ins);
        new_txt = (char *)malloc(pre + blk_len + suf + 4);
        if (new_txt) {
            memcpy(new_txt, old, pre);
            memcpy(new_txt + pre, blk, blk_len);
            memcpy(new_txt + pre + blk_len, ins, suf);
            new_txt[pre + blk_len + suf] = '\0';
        }
    }

    bool ok = false;
    char err[160] = {0};
    if (new_txt) {
        /* Re-parse while preserving sid_raw / sid_stats / metadata */
        uint8_t *sraw = cli->script->sid_raw; cli->script->sid_raw = NULL;
        size_t sraw_len = cli->script->sid_raw_len; cli->script->sid_raw_len = 0;
        Cpu6502Stats *sstats = cli->script->sid_stats; cli->script->sid_stats = NULL;
        char *shdr = cli->script->sid_header_report; cli->script->sid_header_report = NULL;
        char fname[256], title[128], auth[64], rel[64], warn[256];
        snprintf(fname, sizeof(fname), "%s", cli->script->filename);
        snprintf(title, sizeof(title), "%s", cli->script->title);
        snprintf(auth, sizeof(auth), "%s", cli->script->sid_author);
        snprintf(rel, sizeof(rel), "%s", cli->script->sid_released);
        snprintf(warn, sizeof(warn), "%s", cli->script->sid_warning);
        int ssongs = cli->script->sid_songs, scsong = cli->script->sid_current_song;
        bool sntsc = cli->script->sid_is_ntsc;

        script_init(cli->script);
        cli->script->sid_raw = sraw;
        cli->script->sid_raw_len = sraw_len;
        cli->script->sid_stats = sstats;
        cli->script->sid_header_report = shdr;
        snprintf(cli->script->filename, sizeof(cli->script->filename), "%s", fname);
        snprintf(cli->script->title, sizeof(cli->script->title), "%s", title);
        snprintf(cli->script->sid_author, sizeof(cli->script->sid_author), "%s", auth);
        snprintf(cli->script->sid_released, sizeof(cli->script->sid_released), "%s", rel);
        snprintf(cli->script->sid_warning, sizeof(cli->script->sid_warning), "%s", warn);
        cli->script->sid_songs = ssongs;
        cli->script->sid_current_song = scsong;
        cli->script->sid_is_ntsc = sntsc;

        ok = script_parse_text(cli->script, cli->rack, new_txt, err, sizeof(err));
        if (ok) {
            cli->script->script_text = new_txt;
            cli->script->doc_gen++;
            cli->script->loaded = true;
            script_reset_playback(cli->script);
        } else {
            free(new_txt);
        }
    }
    SDL_UnlockMutex(cli->lock);

    if (ok) {
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Wrote v%d init settings to cycle(0)!", vn);
    } else {
        snprintf(gui->status_msg, sizeof(gui->status_msg), "Write init error: %s", err);
    }
}

static void gui_open_voice_editor(GuiState *gui, CliContext *cli, int gv) {
    bool was_playing = false;
    double elapsed = 0.0, bpm = 120.0, clk = 985248.0;
    SDL_LockMutex(cli->lock);
    if (cli->script->running) {
        was_playing = true;
        cli->script->running = false;
        rack_silence_all(cli->rack);
        elapsed = cli->script->elapsed_sec;
        bpm = cli->script->bpm;
        clk = cli->script->clock_hz;
    }
    SDL_UnlockMutex(cli->lock);
    if (was_playing) {
        gui_scroll_script_to_time(gui, elapsed, bpm, clk);
        gui_eval_rslab_at_time(gui, cli, elapsed);
    }
    gui->ve_voice = gv;
    gui->ve_playing = false;
    gui_ve_load_from_scrubber(gui, cli);
    gui->voice_dialog_open = true;
}

static void gui_visual_voice_rect(int px, int py, int pw, int ph, int total_v, int gv, int *bx, int *by, int *cw, int *ch) {
    int cols = (total_v <= 6) ? 3 : ((total_v <= 12) ? 4 : 6);
    int rows = (total_v + cols - 1) / cols;
    if (rows < 1) rows = 1;
    const int pad = 8, gap = 4;
    int w = (pw - pad * 2 - (cols - 1) * gap) / cols;
    int h = (ph - pad * 2 - (rows - 1) * gap) / rows;
    int c = gv % cols, row = gv / cols;
    *bx = px + pad + c * (w + gap);
    *by = py + pad + row * (h + gap);
    *cw = w;
    *ch = h;
}

static void gui_dense_voice_rect(int total_v, int gv, int *ox, int *oy, int *ow, int *oh) {
    int cols = (total_v <= 6) ? 3 : 6;
    int rows = (total_v + cols - 1) / cols;
    if (rows < 1) rows = 1;
    int gap = 4;
    int w = (1008 - (cols - 1) * gap) / cols;
    int h = (160 - (rows - 1) * gap) / rows;
    int col = gv % cols;
    int row = gv / cols;
    *ox = 16 + col * (w + gap);
    *oy = 228 + row * (h + gap);
    *ow = w;
    *oh = h;
}

static void gui_draw_sid_reg_map(SDL_Renderer *r, int x, int y, const uint8_t regs[SID_NUM_REGS]) {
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
        int rx = x + col * 90;
        int ry = y + row * 32;
        uint8_t val = regs[i];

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
}

static void gui_draw_code_line(SDL_Renderer *r, int x, int y, const char *ln, bool is_script) {
    Color tc = C_TEXT;
    if (is_script) {
        if (ln[0] == '/' && ln[1] == '/') tc = C_DIM;
        else if (strncmp(ln, "cycle(", 6) == 0 || strncmp(ln, "beat(", 5) == 0 ||
                 strncmp(ln, "milli(", 6) == 0 || strncmp(ln, "every ", 6) == 0) tc = C_AMBER;
        else if (strncmp(ln, "chip", 4) == 0 || strncmp(ln, "stereo", 6) == 0 ||
                 strncmp(ln, "clock_hz", 8) == 0 || strncmp(ln, "loop_", 5) == 0 ||
                 strncmp(ln, "bpm", 3) == 0) tc = C_CYAN;
    } else {
        if (ln[0] == ';') tc = C_DIM;
        else if (strncmp(ln, "  .ORG", 6) == 0) tc = C_CYAN;
        else if (ln[0] != ' ' && ln[0] != '[') tc = C_AMBER;
        else if (strstr(ln, ".DATA")) tc = C_MAGENTA;
        else if (ln[0] == '[' && strncmp(ln + 1, "   .", 4) == 0) tc = C_DIM;
        else if (ln[0] == '[') tc = C_AMBER;
        else if (strstr(ln, "JSR") || strstr(ln, "JMP") || strstr(ln, "RTS")) tc = C_CYAN;
    }
    draw_text(r, x, y, ln, tc, 1);
}

/* ===== Instrument Design Tab (GUI_MODE_INSTR) Helpers ===== */

static void instr_stepper_rects(int x, int y, int w, UiRect *btn_m, UiRect *btn_p) {
    *btn_m = ui_rect(x, y, 20, 20);
    *btn_p = ui_rect(x + w - 20, y, 20, 20);
}

static void instr_draw_stepper(SDL_Renderer *r, int x, int y, int w, const char *val, Color col) {
    UiRect bm, bp;
    instr_stepper_rects(x, y, w, &bm, &bp);
    fill_rect(r, bm.x, bm.y, bm.w, bm.h, C_ACCENT);
    draw_rect(r, bm.x, bm.y, bm.w, bm.h, C_BORDER);
    draw_text(r, bm.x + 6, bm.y + 6, "-", C_TEXT, 1);

    fill_rect(r, bm.x + bm.w + 2, y, w - 44, 20, C_BG);
    draw_rect(r, bm.x + bm.w + 2, y, w - 44, 20, C_BORDER);
    int tx = x + (w - (int)strlen(val) * 8) / 2;
    draw_text(r, tx, y + 6, val, col, 1);

    fill_rect(r, bp.x, bp.y, bp.w, bp.h, C_ACCENT);
    draw_rect(r, bp.x, bp.y, bp.w, bp.h, C_BORDER);
    draw_text(r, bp.x + 6, bp.y + 6, "+", C_TEXT, 1);
}

static int instr_kbd_white_semis[7] = {0, 2, 4, 5, 7, 9, 11};
static int instr_kbd_black_after[7] = {1, 3, -1, 6, 8, 10, -1};

static UiRect instr_kbd_area(UiRect kbd_panel) {
    return ui_rect(kbd_panel.x + 224, kbd_panel.y + 8, kbd_panel.w - 232, kbd_panel.h - 16);
}

static int gui_instr_kbd_hit(UiRect kbd_panel, int base_oct, int mx, int my) {
    UiRect ka = instr_kbd_area(kbd_panel);
    if (!ui_in(mx, my, ka)) return -1;
    const int nwhite = 14;
    double kw = (double)ka.w / (double)nwhite;
    int bh = (ka.h * 58) / 100;
    int bw = (int)(kw * 0.62);
    if (bw < 10) bw = 10;

    /* Check black keys first (they sit on top of white keys) */
    if (my < ka.y + bh) {
        for (int i = 0; i < nwhite; i++) {
            int semi = instr_kbd_black_after[i % 7];
            if (semi < 0) continue;
            int bx = ka.x + (int)((i + 1) * kw) - bw / 2;
            if (mx >= bx && mx < bx + bw) {
                int oct = base_oct + (i / 7);
                return (oct + 1) * 12 + semi;
            }
        }
    }
    int wi = (int)((mx - ka.x) / kw);
    if (wi < 0) wi = 0;
    if (wi >= nwhite) wi = nwhite - 1;
    int oct = base_oct + (wi / 7);
    return (oct + 1) * 12 + instr_kbd_white_semis[wi % 7];
}

static void gui_instr_draw_adsr(SDL_Renderer *r, UiRect box, uint8_t a, uint8_t d, uint8_t s, uint8_t rel) {
    fill_rect(r, box.x, box.y, box.w, box.h, C_BG);
    draw_rect(r, box.x, box.y, box.w, box.h, C_BORDER);
    draw_text(r, box.x + 6, box.y + 4, "ADSR SHAPE", C_DIM, 1);

    int gx = box.x + 8, gy = box.y + 18, gw = box.w - 16, gh = box.h - 26;
    if (gw < 24 || gh < 16) return;

    float af = 0.05f + 0.25f * ((float)(a & 15) / 15.0f);
    float df = 0.06f + 0.24f * ((float)(d & 15) / 15.0f);
    float sf = (float)(s & 15) / 15.0f;
    float rf = 0.06f + 0.24f * ((float)(rel & 15) / 15.0f);

    int x0 = gx;
    int y0 = gy + gh;
    int x1 = gx + (int)(af * gw);
    int y1 = gy;
    int x2 = x1 + (int)(df * gw);
    int y2 = gy + (int)((1.0f - sf) * gh);
    int x3 = gx + gw - (int)(rf * gw);
    if (x3 < x2 + 8) x3 = x2 + 8;
    if (x3 > gx + gw - 4) x3 = gx + gw - 4;
    int x4 = gx + gw;

    set_col(r, C_CYAN);
    SDL_RenderDrawLine(r, x0, y0, x1, y1);
    SDL_RenderDrawLine(r, x1, y1, x2, y2);
    SDL_RenderDrawLine(r, x2, y2, x3, y2);
    SDL_RenderDrawLine(r, x3, y2, x4, y0);
    set_col(r, C_GREEN);
    fill_rect(r, x1 - 2, y1 - 2, 4, 4, C_GREEN);
    fill_rect(r, x2 - 2, y2 - 2, 4, 4, C_AMBER);
    fill_rect(r, x3 - 2, y2 - 2, 4, 4, C_AMBER);
}

static void gui_instr_draw_fm_algo(SDL_Renderer *r, UiRect box, uint8_t algo, uint8_t fb) {
    fill_rect(r, box.x, box.y, box.w, box.h, C_BG);
    draw_rect(r, box.x, box.y, box.w, box.h, C_BORDER);
    char hdr[40];
    snprintf(hdr, sizeof(hdr), "ALGO %u ROUTING (FB:%u)", (unsigned)(algo & 7), (unsigned)(fb & 7));
    draw_text(r, box.x + 6, box.y + 4, hdr, C_DIM, 1);

    /* Relative node coords (0..100) for OP1..OP4 per YM2612 algorithm 0..7 */
    static const int nx[8][4] = {
        {14, 38, 62, 86}, /* 0: 1->2->3->4 */
        {16, 16, 52, 84}, /* 1: (1+2)->3->4 */
        {16, 34, 58, 84}, /* 2: (1+(2->3))->4 */
        {16, 46, 46, 84}, /* 3: ((1->2)+3)->4 */
        {24, 72, 24, 72}, /* 4: (1->2) + (3->4) */
        {18, 74, 74, 74}, /* 5: 1->(2+3+4) */
        {22, 74, 74, 74}, /* 6: (1->2) + 3 + 4 */
        {16, 39, 62, 85}  /* 7: 1 + 2 + 3 + 4 */
    };
    static const int ny[8][4] = {
        {55, 55, 55, 55},
        {35, 75, 55, 55},
        {32, 74, 74, 55},
        {35, 35, 75, 55},
        {35, 35, 75, 75},
        {55, 28, 55, 82},
        {32, 32, 58, 82},
        {55, 55, 55, 55}
    };
    static const int edges[8][4][2] = {
        {{0,1},{1,2},{2,3},{-1,-1}},
        {{0,2},{1,2},{2,3},{-1,-1}},
        {{0,3},{1,2},{2,3},{-1,-1}},
        {{0,1},{1,3},{2,3},{-1,-1}},
        {{0,1},{2,3},{-1,-1},{-1,-1}},
        {{0,1},{0,2},{0,3},{-1,-1}},
        {{0,1},{-1,-1},{-1,-1},{-1,-1}},
        {{-1,-1},{-1,-1},{-1,-1},{-1,-1}}
    };

    int a = algo & 7;
    int px[4], py[4];
    int gx = box.x + 8, gy = box.y + 18, gw = box.w - 16, gh = box.h - 24;
    for (int i = 0; i < 4; i++) {
        px[i] = gx + (nx[a][i] * gw) / 100;
        py[i] = gy + (ny[a][i] * gh) / 100;
    }

    set_col(r, C_DIM);
    for (int e = 0; e < 4; e++) {
        int u = edges[a][e][0], v = edges[a][e][1];
        if (u < 0 || v < 0) break;
        SDL_RenderDrawLine(r, px[u], py[u], px[v], py[v]);
    }

    for (int i = 0; i < 4; i++) {
        bool car = instr_fm_op_is_carrier((uint8_t)a, i);
        Color c = car ? C_CYAN : C_AMBER;
        fill_rect(r, px[i] - 11, py[i] - 9, 22, 18, C_PANEL);
        draw_rect(r, px[i] - 11, py[i] - 9, 22, 18, c);
        char lbl[4];
        snprintf(lbl, sizeof(lbl), "%d", i + 1);
        draw_text(r, px[i] - 4, py[i] - 4, lbl, c, 1);
    }
}

static bool gui_handle_instr_click(GuiState *gui, CliContext *cli, const GuiLayout *L, int mx, int my) {
    if (gui->instr_sel < 0) gui->instr_sel = 0;
    if (gui->instr_sel >= gui->instr_bank.count) gui->instr_sel = gui->instr_bank.count - 1;
    InstrumentDef *def = &gui->instr_bank.items[gui->instr_sel];
    if (gui->instr_unit_sel < 0) gui->instr_unit_sel = 0;
    if (gui->instr_unit_sel >= def->unit_count) gui->instr_unit_sel = def->unit_count - 1;
    InstrumentUnit *u = &def->units[gui->instr_unit_sel];

    gui->instr_id_focused = false;

    /* 1. Left Column: Instrument Bank */
    if (ui_in(mx, my, L->instr_list)) {
        int bx = L->instr_list.x + 8;
        int bw = (L->instr_list.w - 24) / 3;
        int by = L->instr_list.y + 24;
        if (pt_in(mx, my, bx, by, bw, 22)) {
            int ni = instr_bank_add_new(&gui->instr_bank, "custom");
            if (ni >= 0) {
                gui->instr_sel = ni;
                gui->instr_unit_sel = 0;
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Created instrument \"%s\".", gui->instr_bank.items[ni].id);
            }
            return true;
        }
        if (pt_in(mx, my, bx + bw + 4, by, bw, 22)) {
            int ni = instr_bank_duplicate(&gui->instr_bank, gui->instr_sel);
            if (ni >= 0) {
                gui->instr_sel = ni;
                gui->instr_unit_sel = 0;
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Duplicated to \"%s\".", gui->instr_bank.items[ni].id);
            }
            return true;
        }
        if (pt_in(mx, my, bx + (bw + 4) * 2, by, bw, 22)) {
            if (instr_bank_delete(&gui->instr_bank, gui->instr_sel)) {
                if (gui->instr_sel >= gui->instr_bank.count) gui->instr_sel = gui->instr_bank.count - 1;
                gui->instr_unit_sel = 0;
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Deleted instrument.");
            }
            return true;
        }
        /* ID edit box */
        if (pt_in(mx, my, L->instr_list.x + 8, L->instr_list.y + 52, L->instr_list.w - 16, 24)) {
            gui->instr_id_focused = true;
            return true;
        }
        /* Bank items */
        int list_y = L->instr_list.y + 84;
        for (int i = 0; i < gui->instr_bank.count; i++) {
            int iy = list_y + i * 26;
            if (iy + 24 > L->instr_list.y + L->instr_list.h - 4) break;
            if (pt_in(mx, my, L->instr_list.x + 8, iy, L->instr_list.w - 16, 24)) {
                gui->instr_sel = i;
                gui->instr_unit_sel = 0;
                gui->instr_code_scroll = 0;
                return true;
            }
        }
        return true;
    }

    /* 2. Center Top: Multi-Unit Bar */
    if (ui_in(mx, my, L->instr_units)) {
        int ux = L->instr_units.x + 8;
        int uy = L->instr_units.y + 8;
        for (int i = 0; i < def->unit_count; i++) {
            if (pt_in(mx, my, ux + i * 70, uy, 66, 24)) {
                gui->instr_unit_sel = i;
                return true;
            }
        }
        int ax = ux + def->unit_count * 70 + 4;
        if (def->unit_count < INSTR_MAX_UNITS && pt_in(mx, my, ax, uy, 56, 24)) {
            instr_unit_init_subtractive(&def->units[def->unit_count]);
            def->units[def->unit_count].delay_ms = 16;
            gui->instr_unit_sel = def->unit_count;
            def->unit_count++;
            return true;
        }
        int dx = ax + (def->unit_count < INSTR_MAX_UNITS ? 60 : 0);
        if (def->unit_count > 1 && pt_in(mx, my, dx, uy, 56, 24)) {
            for (int i = gui->instr_unit_sel; i < def->unit_count - 1; i++) {
                def->units[i] = def->units[i + 1];
            }
            def->unit_count--;
            if (gui->instr_unit_sel >= def->unit_count) gui->instr_unit_sel = def->unit_count - 1;
            return true;
        }
        if (pt_in(mx, my, L->instr_units.x + L->instr_units.w - 64, uy, 56, 24)) {
            u->enabled = !u->enabled;
            return true;
        }

        /* Row 2: KIND / DELAY / PAN / DETUNE */
        int r2y = L->instr_units.y + 44;
        if (pt_in(mx, my, ux, r2y, 112, 22)) {
            u->kind = (u->kind == INSTR_UNIT_SUBTRACTIVE) ? INSTR_UNIT_FM : INSTR_UNIT_SUBTRACTIVE;
            return true;
        }
        UiRect bm, bp;
        int sx = ux + 122;
        instr_stepper_rects(sx, r2y, 108, &bm, &bp);
        if (ui_in(mx, my, bm)) { u->delay_ms = u->delay_ms >= 5 ? u->delay_ms - 5 : 0; return true; }
        if (ui_in(mx, my, bp)) { u->delay_ms = u->delay_ms <= 495 ? u->delay_ms + 5 : 500; return true; }

        sx += 116;
        instr_stepper_rects(sx, r2y, 104, &bm, &bp);
        if (ui_in(mx, my, bm)) { int p = (int)u->pan - 16; u->pan = (uint8_t)(p < 0 ? 0 : p); return true; }
        if (ui_in(mx, my, bp)) { int p = (int)u->pan + 16; u->pan = (uint8_t)(p > 255 ? 255 : p); return true; }

        sx += 112;
        instr_stepper_rects(sx, r2y, 108, &bm, &bp);
        if (ui_in(mx, my, bm)) { int d = (int)u->detune_cents - 2; u->detune_cents = (int8_t)(d < -50 ? -50 : d); return true; }
        if (ui_in(mx, my, bp)) { int d = (int)u->detune_cents + 2; u->detune_cents = (int8_t)(d > 50 ? 50 : d); return true; }
        return true;
    }

    /* 3. Center Main: Unit Parameter Editor */
    if (ui_in(mx, my, L->instr_editor)) {
        int ex = L->instr_editor.x + 10;
        int ey = L->instr_editor.y;
        UiRect bm, bp;

        if (u->kind == INSTR_UNIT_SUBTRACTIVE) {
            /* Oscillator waves */
            static const uint8_t wbits[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
            for (int w = 0; w < 4; w++) {
                if (pt_in(mx, my, ex + w * 68, ey + 26, 62, 22)) {
                    u->wave = wbits[w];
                    return true;
                }
            }
            /* PW stepper */
            instr_stepper_rects(ex + 286, ey + 26, 130, &bm, &bp);
            if (ui_in(mx, my, bm)) { int v = (int)u->pw - 256; u->pw = (uint16_t)(v < 128 ? 128 : v); return true; }
            if (ui_in(mx, my, bp)) { int v = (int)u->pw + 256; u->pw = (uint16_t)(v > 3968 ? 3968 : v); return true; }

            /* ADSR steppers (4 rows) */
            uint8_t *adsr_ptrs[4] = {&u->attack, &u->decay, &u->sustain, &u->release};
            for (int k = 0; k < 4; k++) {
                int ry = ey + 82 + k * 26;
                instr_stepper_rects(ex + 76, ry, 140, &bm, &bp);
                if (ui_in(mx, my, bm)) { if (*adsr_ptrs[k] > 0) (*adsr_ptrs[k])--; return true; }
                if (ui_in(mx, my, bp)) { if (*adsr_ptrs[k] < 15) (*adsr_ptrs[k])++; return true; }
            }

            /* Filter section */
            int fy = ey + 216;
            if (pt_in(mx, my, ex, fy, 64, 22)) { u->filter_on = !u->filter_on; return true; }
            static const uint8_t fmodes[3] = {SID_FILT_LP, SID_FILT_BP, SID_FILT_HP};
            for (int fm = 0; fm < 3; fm++) {
                if (pt_in(mx, my, ex + 72 + fm * 46, fy, 42, 22)) { u->filter_mode = fmodes[fm]; return true; }
            }
            instr_stepper_rects(ex + 76, fy + 30, 140, &bm, &bp);
            if (ui_in(mx, my, bm)) { int v = (int)u->filter_cutoff - 64; u->filter_cutoff = (uint16_t)(v < 0 ? 0 : v); return true; }
            if (ui_in(mx, my, bp)) { int v = (int)u->filter_cutoff + 64; u->filter_cutoff = (uint16_t)(v > 2047 ? 2047 : v); return true; }

            instr_stepper_rects(ex + 296, fy + 30, 120, &bm, &bp);
            if (ui_in(mx, my, bm)) { if (u->filter_res > 0) u->filter_res--; return true; }
            if (ui_in(mx, my, bp)) { if (u->filter_res < 15) u->filter_res++; return true; }

            /* LFO section */
            int ly = ey + 306;
            for (int t = 0; t < 4; t++) {
                if (pt_in(mx, my, ex + t * 68, ly, 62, 22)) { u->lfo_target = (uint8_t)t; return true; }
            }
            instr_stepper_rects(ex + 76, ly + 30, 140, &bm, &bp);
            if (ui_in(mx, my, bm)) { u->lfo_rate_hz -= 0.5f; if (u->lfo_rate_hz < 0.5f) u->lfo_rate_hz = 0.5f; return true; }
            if (ui_in(mx, my, bp)) { u->lfo_rate_hz += 0.5f; if (u->lfo_rate_hz > 12.0f) u->lfo_rate_hz = 12.0f; return true; }

            instr_stepper_rects(ex + 296, ly + 30, 120, &bm, &bp);
            int dstep = (u->lfo_target == INSTR_LFO_FREQ) ? 4 : 40;
            if (ui_in(mx, my, bm)) { int v = (int)u->lfo_depth - dstep; u->lfo_depth = (uint16_t)(v < 0 ? 0 : v); return true; }
            if (ui_in(mx, my, bp)) { int v = (int)u->lfo_depth + dstep; u->lfo_depth = (uint16_t)(v > 500 ? 500 : v); return true; }
        } else {
            /* FM Algorithm 0..7 */
            for (int a = 0; a < 8; a++) {
                int ax = ex + (a % 4) * 44;
                int ay = ey + 26 + (a / 4) * 26;
                if (pt_in(mx, my, ax, ay, 40, 22)) { u->algo = (uint8_t)a; return true; }
            }
            /* FB stepper */
            instr_stepper_rects(ex + 40, ey + 82, 132, &bm, &bp);
            if (ui_in(mx, my, bm)) { if (u->fb > 0) u->fb--; return true; }
            if (ui_in(mx, my, bp)) { if (u->fb < 7) u->fb++; return true; }

            /* 4-Operator matrix */
            int mat_y = ey + 132;
            int col_w = (L->instr_editor.w - 64) / 7;
            if (col_w < 54) col_w = 54;
            for (int op = 0; op < 4; op++) {
                int oy = mat_y + 20 + op * 68;
                InstrFmOp *o = &u->ops[op];
                uint8_t *ptrs[7] = {&o->mul, &o->tl, &o->ar, &o->dr, &o->sl, &o->rr, &o->vel_sens};
                uint8_t  maxv[7] = {15, 127, 31, 31, 15, 15, 7};
                uint8_t  step[7] = {1, 4, 2, 2, 1, 1, 1};
                for (int c = 0; c < 7; c++) {
                    int cx = ex + 44 + c * col_w;
                    /* Top half = +, Bottom half = - */
                    if (pt_in(mx, my, cx, oy + 20, col_w - 4, 18)) {
                        int v = (int)*ptrs[c] + step[c];
                        *ptrs[c] = (uint8_t)(v > maxv[c] ? maxv[c] : v);
                        return true;
                    }
                    if (pt_in(mx, my, cx, oy + 40, col_w - 4, 18)) {
                        int v = (int)*ptrs[c] - step[c];
                        *ptrs[c] = (uint8_t)(v < 0 ? 0 : v);
                        return true;
                    }
                }
            }
        }
        return true;
    }

    /* 4. Right Column: RSLAB Code Preview */
    if (ui_in(mx, my, L->instr_code)) {
        if (pt_in(mx, my, L->instr_code.x + L->instr_code.w - 116, L->instr_code.y + 4, 52, 20)) {
            char code[2048];
            instr_format_rslab(def, code, sizeof(code));
            SDL_SetClipboardText(code);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Copied instrument \"%s\" .rslab block to clipboard!", def->id);
            return true;
        }
        if (pt_in(mx, my, L->instr_code.x + L->instr_code.w - 58, L->instr_code.y + 4, 50, 20)) {
            char code[2048];
            instr_format_rslab(def, code, sizeof(code));
            cmd_log_push(gui, code);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Logged instrument \"%s\" to Console.", def->id);
            return true;
        }
        return true;
    }

    /* 5. Bottom Strip: Audition Controls & 2-Octave Piano Keyboard */
    if (ui_in(mx, my, L->instr_kbd)) {
        int kx = L->instr_kbd.x + 8;
        int ky = L->instr_kbd.y + 10;
        if (pt_in(mx, my, kx, ky, 98, 24)) {
            int note = (gui->instr_oct + 1) * 12; /* C of current octave */
            SDL_LockMutex(cli->lock);
            instr_audition_note_on(&gui->instr_audition, cli->rack, def, note, 110, SDL_GetTicks(), 750);
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Auditioning \"%s\" (C%d)...", def->id, gui->instr_oct);
            return true;
        }
        if (pt_in(mx, my, kx + 104, ky, 106, 24)) {
            int root = (gui->instr_oct + 1) * 12;
            uint32_t now = SDL_GetTicks();
            SDL_LockMutex(cli->lock);
            instr_audition_note_on(&gui->instr_audition, cli->rack, def, root, 108, now, 1100);
            instr_audition_note_on(&gui->instr_audition, cli->rack, def, root + 4, 102, now + 90, 1010);
            instr_audition_note_on(&gui->instr_audition, cli->rack, def, root + 7, 104, now + 180, 920);
            SDL_UnlockMutex(cli->lock);
            snprintf(gui->status_msg, sizeof(gui->status_msg), "Auditioning \"%s\" C%d major chord...", def->id, gui->instr_oct);
            return true;
        }
        if (pt_in(mx, my, kx, ky + 32, 64, 24)) {
            SDL_LockMutex(cli->lock);
            instr_audition_stop_all(&gui->instr_audition, cli->rack);
            SDL_UnlockMutex(cli->lock);
            return true;
        }
        UiRect bm, bp;
        instr_stepper_rects(kx + 72, ky + 34, 138, &bm, &bp);
        if (ui_in(mx, my, bm)) { if (gui->instr_oct > 1) gui->instr_oct--; return true; }
        if (ui_in(mx, my, bp)) { if (gui->instr_oct < 6) gui->instr_oct++; return true; }

        int hit_note = gui_instr_kbd_hit(L->instr_kbd, gui->instr_oct, mx, my);
        if (hit_note >= 0) {
            SDL_LockMutex(cli->lock);
            if (gui->instr_held_note >= 0) {
                instr_audition_note_off(&gui->instr_audition, cli->rack, gui->instr_held_note);
            }
            gui->instr_held_note = hit_note;
            instr_audition_note_on(&gui->instr_audition, cli->rack, def, hit_note, 112, SDL_GetTicks(), 0);
            SDL_UnlockMutex(cli->lock);
            return true;
        }
        return true;
    }
    return false;
}

static void gui_render_instr_tab(SDL_Renderer *r, GuiState *gui, const GuiLayout *L) {
    if (gui->instr_sel < 0) gui->instr_sel = 0;
    if (gui->instr_sel >= gui->instr_bank.count) gui->instr_sel = gui->instr_bank.count - 1;
    InstrumentDef *def = &gui->instr_bank.items[gui->instr_sel];
    if (gui->instr_unit_sel < 0) gui->instr_unit_sel = 0;
    if (gui->instr_unit_sel >= def->unit_count) gui->instr_unit_sel = def->unit_count - 1;
    InstrumentUnit *u = &def->units[gui->instr_unit_sel];

    /* 1. Left Column: Instrument Bank */
    fill_rect(r, L->instr_list.x, L->instr_list.y, L->instr_list.w, L->instr_list.h, C_PANEL);
    draw_rect(r, L->instr_list.x, L->instr_list.y, L->instr_list.w, L->instr_list.h, C_CYAN);
    draw_text(r, L->instr_list.x + 8, L->instr_list.y + 7, "INSTRUMENTS", C_CYAN, 1);

    int bx = L->instr_list.x + 8;
    int bw = (L->instr_list.w - 24) / 3;
    int by = L->instr_list.y + 24;
    const char *act_lbl[3] = {"+NEW", "DUP", "DEL"};
    Color act_col[3] = {C_GREEN, C_CYAN, C_AMBER};
    for (int i = 0; i < 3; i++) {
        int x = bx + i * (bw + 4);
        fill_rect(r, x, by, bw, 22, C_ACCENT);
        draw_rect(r, x, by, bw, 22, act_col[i]);
        int tx = x + (bw - (int)strlen(act_lbl[i]) * 8) / 2;
        draw_text(r, tx, by + 7, act_lbl[i], act_col[i], 1);
    }

    /* ID edit box */
    fill_rect(r, L->instr_list.x + 8, L->instr_list.y + 52, L->instr_list.w - 16, 24, C_BG);
    draw_rect(r, L->instr_list.x + 8, L->instr_list.y + 52, L->instr_list.w - 16, 24,
              gui->instr_id_focused ? C_CYAN : C_BORDER);
    char idbuf[64];
    snprintf(idbuf, sizeof(idbuf), "ID:%s%s", def->id, gui->instr_id_focused ? "_" : "");
    draw_text(r, L->instr_list.x + 12, L->instr_list.y + 60, idbuf, gui->instr_id_focused ? C_CYAN : C_TEXT, 1);

    int list_y = L->instr_list.y + 84;
    for (int i = 0; i < gui->instr_bank.count; i++) {
        int iy = list_y + i * 26;
        if (iy + 24 > L->instr_list.y + L->instr_list.h - 4) break;
        bool sel = (i == gui->instr_sel);
        const InstrumentDef *d = &gui->instr_bank.items[i];
        fill_rect(r, L->instr_list.x + 8, iy, L->instr_list.w - 16, 24, sel ? (Color){36, 62, 102, 255} : C_BG);
        draw_rect(r, L->instr_list.x + 8, iy, L->instr_list.w - 16, 24, sel ? C_CYAN : C_BORDER);
        char row[40];
        snprintf(row, sizeof(row), "%.18s", d->id);
        draw_text(r, L->instr_list.x + 14, iy + 8, row, sel ? C_TEXT : C_DIM, 1);
        char badge[8];
        snprintf(badge, sizeof(badge), "%dU", d->unit_count);
        draw_text(r, L->instr_list.x + L->instr_list.w - 34, iy + 8, badge, sel ? C_AMBER : C_DIM, 1);
    }

    /* 2. Center Top: Multi-Unit Bar */
    fill_rect(r, L->instr_units.x, L->instr_units.y, L->instr_units.w, L->instr_units.h, C_PANEL);
    draw_rect(r, L->instr_units.x, L->instr_units.y, L->instr_units.w, L->instr_units.h, C_BORDER);
    int ux = L->instr_units.x + 8;
    int uy = L->instr_units.y + 8;
    for (int i = 0; i < def->unit_count; i++) {
        bool sel = (i == gui->instr_unit_sel);
        const InstrumentUnit *ui = &def->units[i];
        Color uc = ui->enabled ? (ui->kind == INSTR_UNIT_FM ? C_AMBER : C_GREEN) : C_DIM;
        fill_rect(r, ux + i * 70, uy, 66, 24, sel ? (Color){36, 62, 102, 255} : C_BG);
        draw_rect(r, ux + i * 70, uy, 66, 24, sel ? uc : C_BORDER);
        char ulbl[12];
        snprintf(ulbl, sizeof(ulbl), "U%d:%s", i + 1, ui->kind == INSTR_UNIT_FM ? "FM" : "SUB");
        draw_text(r, ux + i * 70 + 8, uy + 8, ulbl, sel ? uc : C_DIM, 1);
    }
    int ax = ux + def->unit_count * 70 + 4;
    if (def->unit_count < INSTR_MAX_UNITS) {
        fill_rect(r, ax, uy, 56, 24, C_ACCENT);
        draw_rect(r, ax, uy, 56, 24, C_GREEN);
        draw_text(r, ax + 5, uy + 8, "+UNIT", C_GREEN, 1);
    }
    int dx = ax + (def->unit_count < INSTR_MAX_UNITS ? 60 : 0);
    if (def->unit_count > 1) {
        fill_rect(r, dx, uy, 56, 24, C_ACCENT);
        draw_rect(r, dx, uy, 56, 24, C_AMBER);
        draw_text(r, dx + 5, uy + 8, "-UNIT", C_AMBER, 1);
    }
    int onx = L->instr_units.x + L->instr_units.w - 64;
    fill_rect(r, onx, uy, 56, 24, u->enabled ? (Color){24, 88, 52, 255} : C_BG);
    draw_rect(r, onx, uy, 56, 24, u->enabled ? C_GREEN : C_BORDER);
    draw_text(r, onx + (u->enabled ? 18 : 14), uy + 8, u->enabled ? "ON" : "OFF", u->enabled ? C_GREEN : C_DIM, 1);

    /* Row 2: KIND / DELAY / PAN / DETUNE */
    int r2y = L->instr_units.y + 44;
    bool is_fm = (u->kind == INSTR_UNIT_FM);
    fill_rect(r, ux, r2y, 112, 22, is_fm ? (Color){92, 62, 22, 255} : (Color){24, 78, 58, 255});
    draw_rect(r, ux, r2y, 112, 22, is_fm ? C_AMBER : C_GREEN);
    draw_text(r, ux + (is_fm ? 24 : 12), r2y + 7, is_fm ? "FM SYNTH" : "SUBTRACTIVE", is_fm ? C_AMBER : C_GREEN, 1);

    char sbuf[24];
    int sx = ux + 122;
    draw_text(r, sx + 28, r2y - 11, "DELAY", C_DIM, 1);
    snprintf(sbuf, sizeof(sbuf), "%dms", u->delay_ms);
    instr_draw_stepper(r, sx, r2y, 108, sbuf, C_CYAN);

    sx += 116;
    draw_text(r, sx + 38, r2y - 11, "PAN", C_DIM, 1);
    if (u->pan < 96) snprintf(sbuf, sizeof(sbuf), "L%u", (unsigned)u->pan);
    else if (u->pan > 160) snprintf(sbuf, sizeof(sbuf), "R%u", (unsigned)u->pan);
    else snprintf(sbuf, sizeof(sbuf), "CTR");
    instr_draw_stepper(r, sx, r2y, 104, sbuf, C_TEXT);

    sx += 112;
    draw_text(r, sx + 26, r2y - 11, "DETUNE", C_DIM, 1);
    snprintf(sbuf, sizeof(sbuf), "%+dc", (int)u->detune_cents);
    instr_draw_stepper(r, sx, r2y, 108, sbuf, C_AMBER);

    /* 3. Center Main: Parameter Editor */
    fill_rect(r, L->instr_editor.x, L->instr_editor.y, L->instr_editor.w, L->instr_editor.h, C_PANEL);
    draw_rect(r, L->instr_editor.x, L->instr_editor.y, L->instr_editor.w, L->instr_editor.h, is_fm ? C_AMBER : C_GREEN);
    int ex = L->instr_editor.x + 10;
    int ey = L->instr_editor.y;

    if (!is_fm) {
        draw_text(r, ex, ey + 8, "OSCILLATOR", C_GREEN, 1);
        static const char *wnames[4] = {"TRI", "SAW", "PULSE", "NOISE"};
        static const uint8_t wbits[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
        for (int w = 0; w < 4; w++) {
            bool act = (u->wave & wbits[w]) != 0;
            fill_rect(r, ex + w * 68, ey + 26, 62, 22, act ? (Color){28, 78, 52, 255} : C_BG);
            draw_rect(r, ex + w * 68, ey + 26, 62, 22, act ? C_GREEN : C_BORDER);
            int tx = ex + w * 68 + (62 - (int)strlen(wnames[w]) * 8) / 2;
            draw_text(r, tx, ey + 33, wnames[w], act ? C_GREEN : C_DIM, 1);
        }
        draw_text(r, ex + 286, ey + 8, "PULSE WIDTH", C_DIM, 1);
        snprintf(sbuf, sizeof(sbuf), "PW %d%%", (u->pw * 100 + 2047) / 4095);
        instr_draw_stepper(r, ex + 286, ey + 26, 130, sbuf, C_CYAN);

        /* ADSR */
        draw_text(r, ex, ey + 64, "ENVELOPE (ADSR)", C_CYAN, 1);
        static const char *albl[4] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
        uint8_t aval[4] = {u->attack, u->decay, u->sustain, u->release};
        for (int k = 0; k < 4; k++) {
            int ry = ey + 82 + k * 26;
            draw_text(r, ex, ry + 6, albl[k], C_TEXT, 1);
            snprintf(sbuf, sizeof(sbuf), "%2u / 15", (unsigned)aval[k]);
            instr_draw_stepper(r, ex + 76, ry, 140, sbuf, C_CYAN);
        }
        int gbox_x = ex + 232;
        int gbox_w = L->instr_editor.w - 252;
        if (gbox_w > 90) {
            gui_instr_draw_adsr(r, ui_rect(gbox_x, ey + 80, gbox_w, 106), u->attack, u->decay, u->sustain, u->release);
        }

        /* Filter */
        int fy = ey + 216;
        draw_text(r, ex, fy - 16, "MULTIMODE FILTER", C_AMBER, 1);
        fill_rect(r, ex, fy, 64, 22, u->filter_on ? (Color){92, 62, 22, 255} : C_BG);
        draw_rect(r, ex, fy, 64, 22, u->filter_on ? C_AMBER : C_BORDER);
        draw_text(r, ex + 10, fy + 7, u->filter_on ? "FILT:ON" : "FILT:--", u->filter_on ? C_AMBER : C_DIM, 1);

        static const char *fnames[3] = {"LP", "BP", "HP"};
        static const uint8_t fmodes[3] = {SID_FILT_LP, SID_FILT_BP, SID_FILT_HP};
        for (int fm = 0; fm < 3; fm++) {
            bool act = (u->filter_mode == fmodes[fm]);
            fill_rect(r, ex + 72 + fm * 46, fy, 42, 22, act ? (Color){36, 62, 102, 255} : C_BG);
            draw_rect(r, ex + 72 + fm * 46, fy, 42, 22, act ? C_CYAN : C_BORDER);
            draw_text(r, ex + 72 + fm * 46 + 13, fy + 7, fnames[fm], act ? C_CYAN : C_DIM, 1);
        }

        draw_text(r, ex, fy + 36, "CUTOFF", C_TEXT, 1);
        snprintf(sbuf, sizeof(sbuf), "%4u", (unsigned)u->filter_cutoff);
        instr_draw_stepper(r, ex + 76, fy + 30, 140, sbuf, C_AMBER);

        draw_text(r, ex + 232, fy + 36, "RES", C_TEXT, 1);
        snprintf(sbuf, sizeof(sbuf), "%2u / 15", (unsigned)u->filter_res);
        instr_draw_stepper(r, ex + 296, fy + 30, 120, sbuf, C_AMBER);

        /* LFO */
        int ly = ey + 306;
        draw_text(r, ex, ly - 16, "LFO MODULATION", C_MAGENTA, 1);
        static const char *lnames[4] = {"OFF", "FREQ", "PW", "CUTOFF"};
        for (int t = 0; t < 4; t++) {
            bool act = (u->lfo_target == (uint8_t)t);
            fill_rect(r, ex + t * 68, ly, 62, 22, act ? (Color){92, 28, 78, 255} : C_BG);
            draw_rect(r, ex + t * 68, ly, 62, 22, act ? C_MAGENTA : C_BORDER);
            int tx = ex + t * 68 + (62 - (int)strlen(lnames[t]) * 8) / 2;
            draw_text(r, tx, ly + 7, lnames[t], act ? C_MAGENTA : C_DIM, 1);
        }
        draw_text(r, ex, ly + 36, "RATE", C_TEXT, 1);
        snprintf(sbuf, sizeof(sbuf), "%.1f Hz", (double)u->lfo_rate_hz);
        instr_draw_stepper(r, ex + 76, ly + 30, 140, sbuf, C_MAGENTA);

        draw_text(r, ex + 232, ly + 36, "DEPTH", C_TEXT, 1);
        snprintf(sbuf, sizeof(sbuf), "%u", (unsigned)u->lfo_depth);
        instr_draw_stepper(r, ex + 296, ly + 30, 120, sbuf, C_MAGENTA);
    } else {
        /* FM Algorithm & Feedback */
        draw_text(r, ex, ey + 8, "FM ALGORITHM (0..7)", C_AMBER, 1);
        for (int a = 0; a < 8; a++) {
            bool act = (u->algo == (uint8_t)a);
            int ax2 = ex + (a % 4) * 44;
            int ay2 = ey + 26 + (a / 4) * 26;
            fill_rect(r, ax2, ay2, 40, 22, act ? (Color){92, 62, 22, 255} : C_BG);
            draw_rect(r, ax2, ay2, 40, 22, act ? C_AMBER : C_BORDER);
            char ab[8];
            snprintf(ab, sizeof(ab), "A%d", a);
            draw_text(r, ax2 + 12, ay2 + 7, ab, act ? C_AMBER : C_DIM, 1);
        }
        draw_text(r, ex, ey + 88, "FB", C_TEXT, 1);
        snprintf(sbuf, sizeof(sbuf), "%u / 7", (unsigned)u->fb);
        instr_draw_stepper(r, ex + 40, ey + 82, 132, sbuf, C_AMBER);

        int dbox_x = ex + 190;
        int dbox_w = L->instr_editor.w - 210;
        if (dbox_w > 120) {
            gui_instr_draw_fm_algo(r, ui_rect(dbox_x, ey + 14, dbox_w, 96), u->algo, u->fb);
        }

        /* 4-Operator Matrix */
        int mat_y = ey + 132;
        draw_text(r, ex, mat_y, "4-OPERATOR MATRIX  (CYAN=CARRIER  AMBER=MOD  CLICK TOP:+ / BOT:-)", C_CYAN, 1);
        int col_w = (L->instr_editor.w - 64) / 7;
        if (col_w < 54) col_w = 54;
        static const char *cols[7] = {"MUL", "TL", "AR", "DR", "SL", "RR", "VEL"};

        for (int op = 0; op < 4; op++) {
            int oy = mat_y + 20 + op * 68;
            bool car = instr_fm_op_is_carrier(u->algo, op);
            Color oc = car ? C_CYAN : C_AMBER;
            fill_rect(r, ex, oy, L->instr_editor.w - 20, 62, C_BG);
            draw_rect(r, ex, oy, L->instr_editor.w - 20, 62, oc);

            char oplbl[8];
            snprintf(oplbl, sizeof(oplbl), "OP%d", op + 1);
            draw_text(r, ex + 6, oy + 14, oplbl, oc, 1);
            draw_text(r, ex + 6, oy + 32, car ? "CAR" : "MOD", C_DIM, 1);

            const InstrFmOp *o = &u->ops[op];
            uint8_t vals[7] = {o->mul, o->tl, o->ar, o->dr, o->sl, o->rr, o->vel_sens};
            for (int c = 0; c < 7; c++) {
                int cx = ex + 44 + c * col_w;
                draw_text(r, cx + 6, oy + 4, cols[c], C_DIM, 1);
                fill_rect(r, cx, oy + 20, col_w - 4, 18, C_PANEL);
                draw_rect(r, cx, oy + 20, col_w - 4, 18, C_BORDER);
                snprintf(sbuf, sizeof(sbuf), "+ %u", (unsigned)vals[c]);
                draw_text(r, cx + 6, oy + 25, sbuf, oc, 1);

                fill_rect(r, cx, oy + 40, col_w - 4, 18, C_ACCENT);
                draw_rect(r, cx, oy + 40, col_w - 4, 18, C_BORDER);
                draw_text(r, cx + (col_w - 12) / 2, oy + 45, "-", C_TEXT, 1);
            }
        }
    }

    /* 4. Right Column: Live .rslab Preview */
    fill_rect(r, L->instr_code.x, L->instr_code.y, L->instr_code.w, L->instr_code.h, C_PANEL);
    draw_rect(r, L->instr_code.x, L->instr_code.y, L->instr_code.w, L->instr_code.h, C_BORDER);
    draw_text(r, L->instr_code.x + 8, L->instr_code.y + 8, "RSLAB PREVIEW", C_CYAN, 1);

    int cpy_x = L->instr_code.x + L->instr_code.w - 116;
    fill_rect(r, cpy_x, L->instr_code.y + 4, 52, 20, C_ACCENT);
    draw_rect(r, cpy_x, L->instr_code.y + 4, 52, 20, C_GREEN);
    draw_text(r, cpy_x + 10, L->instr_code.y + 10, "COPY", C_GREEN, 1);

    int log_x = L->instr_code.x + L->instr_code.w - 58;
    fill_rect(r, log_x, L->instr_code.y + 4, 50, 20, C_ACCENT);
    draw_rect(r, log_x, L->instr_code.y + 4, 50, 20, C_CYAN);
    draw_text(r, log_x + 13, L->instr_code.y + 10, "LOG", C_CYAN, 1);

    fill_rect(r, L->instr_code.x + 6, L->instr_code.y + 28, L->instr_code.w - 12, L->instr_code.h - 34, C_BG);
    draw_rect(r, L->instr_code.x + 6, L->instr_code.y + 28, L->instr_code.w - 12, L->instr_code.h - 34, C_BORDER);

    char code[2048];
    instr_format_rslab(def, code, sizeof(code));
    int max_chars = (L->instr_code.w - 22) / 8;
    if (max_chars < 10) max_chars = 10;
    int max_lines = (L->instr_code.h - 44) / 14;
    const char *p = code;
    int line_no = 0;
    while (*p && (line_no - gui->instr_code_scroll) < max_lines) {
        const char *nl = strchr(p, '\n');
        int len = nl ? (int)(nl - p) : (int)strlen(p);
        if (line_no >= gui->instr_code_scroll) {
            char line[128];
            int clen = len < max_chars ? len : max_chars;
            if (clen >= (int)sizeof(line)) clen = (int)sizeof(line) - 1;
            memcpy(line, p, (size_t)clen);
            line[clen] = '\0';
            Color lc = C_TEXT;
            if (strstr(line, "instrument ")) lc = C_CYAN;
            else if (strstr(line, "unit ")) lc = C_GREEN;
            else if (strstr(line, "//")) lc = C_DIM;
            else if (strstr(line, "op ") || strstr(line, "algo")) lc = C_AMBER;
            draw_text(r, L->instr_code.x + 12, L->instr_code.y + 34 + (line_no - gui->instr_code_scroll) * 14, line, lc, 1);
        }
        line_no++;
        if (!nl) break;
        p = nl + 1;
    }

    /* 5. Bottom Strip: Audition Controls & 2-Octave Piano Keyboard */
    fill_rect(r, L->instr_kbd.x, L->instr_kbd.y, L->instr_kbd.w, L->instr_kbd.h, C_PANEL);
    draw_rect(r, L->instr_kbd.x, L->instr_kbd.y, L->instr_kbd.w, L->instr_kbd.h, C_GREEN);

    int kx = L->instr_kbd.x + 8;
    int ky = L->instr_kbd.y + 10;
    fill_rect(r, kx, ky, 98, 24, (Color){24, 88, 52, 255});
    draw_rect(r, kx, ky, 98, 24, C_GREEN);
    draw_text(r, kx + 12, ky + 8, "TEST NOTE", C_TEXT, 1);

    fill_rect(r, kx + 104, ky, 106, 24, (Color){36, 62, 102, 255});
    draw_rect(r, kx + 104, ky, 106, 24, C_CYAN);
    draw_text(r, kx + 116, ky + 8, "TEST CHORD", C_TEXT, 1);

    fill_rect(r, kx, ky + 32, 64, 24, (Color){115, 32, 42, 255});
    draw_rect(r, kx, ky + 32, 64, 24, C_AMBER);
    draw_text(r, kx + 16, ky + 40, "STOP", C_TEXT, 1);

    snprintf(sbuf, sizeof(sbuf), "OCT C%d-B%d", gui->instr_oct, gui->instr_oct + 1);
    instr_draw_stepper(r, kx + 72, ky + 34, 138, sbuf, C_AMBER);
    draw_text(r, kx, ky + 66, "Click keys or play MIDI!", C_DIM, 1);

    /* Draw 2-octave clickable keyboard */
    UiRect ka = instr_kbd_area(L->instr_kbd);
    const int nwhite = 14;
    double kw = (double)ka.w / (double)nwhite;
    for (int i = 0; i < nwhite; i++) {
        int note = (gui->instr_oct + 1 + (i / 7)) * 12 + instr_kbd_white_semis[i % 7];
        bool active = (gui->instr_held_note == note);
        for (int s = 0; s < INSTR_MAX_AUDITION_SLOTS && !active; s++) {
            if (gui->instr_audition.slots[s].active && gui->instr_audition.slots[s].midi_note == note) active = true;
        }
        int wx = ka.x + (int)(i * kw);
        int ww = (int)((i + 1) * kw) - (int)(i * kw) - 1;
        fill_rect(r, wx, ka.y, ww, ka.h, active ? C_CYAN : (Color){222, 228, 242, 255});
        draw_rect(r, wx, ka.y, ww, ka.h, C_BG);
        if (i % 7 == 0) {
            char clbl[6];
            snprintf(clbl, sizeof(clbl), "C%d", gui->instr_oct + (i / 7));
            draw_text(r, wx + 4, ka.y + ka.h - 14, clbl, C_BG, 1);
        }
    }
    int bh = (ka.h * 58) / 100;
    int bw2 = (int)(kw * 0.62);
    if (bw2 < 10) bw2 = 10;
    for (int i = 0; i < nwhite; i++) {
        int semi = instr_kbd_black_after[i % 7];
        if (semi < 0) continue;
        int note = (gui->instr_oct + 1 + (i / 7)) * 12 + semi;
        bool active = (gui->instr_held_note == note);
        for (int s = 0; s < INSTR_MAX_AUDITION_SLOTS && !active; s++) {
            if (gui->instr_audition.slots[s].active && gui->instr_audition.slots[s].midi_note == note) active = true;
        }
        int bx2 = ka.x + (int)((i + 1) * kw) - bw2 / 2;
        fill_rect(r, bx2, ka.y, bw2, bh, active ? C_GREEN : (Color){26, 30, 48, 255});
        draw_rect(r, bx2, ka.y, bw2, bh, C_BORDER);
    }
}

static int gui_find_score_note_at(const GuiState *gui, int px, int py, int pw, int ph, double cur_t, int mx, int my);
static bool gui_delete_jam_note(GuiState *gui, CliContext *cli, int score_idx);

static bool gui_handle_score_hdr_click(GuiState *gui, int px, int py, int pw, int mx, int my) {
    int hy = py + 4;
    if (pt_in(mx, my, px + pw - 278, hy, 46, 18)) { gui->score_sheet_mode = false; return true; }
    if (pt_in(mx, my, px + pw - 228, hy, 52, 18)) { gui->score_sheet_mode = true; return true; }
    if (pt_in(mx, my, px + pw - 168, hy, 26, 18)) {
        if (gui->score_window_sec > 2.0) gui->score_window_sec *= 0.5;
        return true;
    }
    if (pt_in(mx, my, px + pw - 36, hy, 26, 18)) {
        if (gui->score_window_sec < 64.0) gui->score_window_sec *= 2.0;
        return true;
    }
    return false;
}

bool gui_handle_event(GuiState *gui, const SDL_Event *ev, CliContext *cli) {
    if (ev->type == SDL_QUIT ||
        (ev->type == SDL_WINDOWEVENT && ev->window.event == SDL_WINDOWEVENT_CLOSE)) {
        SDL_LockMutex(cli->lock);
        *cli->quit_flag = true;
        SDL_UnlockMutex(cli->lock);
        return false;
    }
    if (ev->type == SDL_WINDOWEVENT &&
        (ev->window.event == SDL_WINDOWEVENT_SIZE_CHANGED ||
         ev->window.event == SDL_WINDOWEVENT_RESIZED)) {
        gui->win_w = ev->window.data1;
        gui->win_h = ev->window.data2;
        return true;
    }
    GuiLayout L = gui_compute_layout(gui->win_w, gui->win_h);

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

    /* Modal Register Inspector (SID+ map) dialog */
    if (gui->reg_dialog_open) {
        const int dx = 16, dy = 230, dw = 1008, dh = 200;
        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE || sym == SDLK_RETURN) {
                gui->reg_dialog_open = false;
            }
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 36, 84, 24)) {
                gui->reg_dialog_open = false;
            }
        }
        return true;
    }

    /* Modal Voice Editor & Presets dialog */
    if (gui->voice_dialog_open) {
        const int dx = 110, dy = 60, dw = 820, dh = 580;
        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE) {
                if (gui->ve_playing) {
                    gui->ve_playing = false;
                    gui_ve_apply_to_rack(gui, cli, true);
                }
                gui->voice_dialog_open = false;
            } else if (sym == SDLK_SPACE) {
                gui->ve_playing = !gui->ve_playing;
                gui_ve_apply_to_rack(gui, cli, true);
            }
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 42, 84, 28)) {
                if (gui->ve_playing) {
                    gui->ve_playing = false;
                    gui_ve_apply_to_rack(gui, cli, true);
                }
                gui->voice_dialog_open = false;
                return true;
            }
            /* Voice < / > and FROM SCRUBBER */
            if (pt_in(mx, my, dx + 16, dy + 48, 28, 22)) {
                if (gui->ve_playing) { gui->ve_playing = false; gui_ve_apply_to_rack(gui, cli, true); }
                if (gui->ve_voice > 0) gui->ve_voice--;
                gui_ve_load_from_scrubber(gui, cli);
                return true;
            }
            if (pt_in(mx, my, dx + 250, dy + 48, 28, 22)) {
                if (gui->ve_playing) { gui->ve_playing = false; gui_ve_apply_to_rack(gui, cli, true); }
                SDL_LockMutex(cli->lock);
                int tv = rack_total_voices(cli->rack);
                SDL_UnlockMutex(cli->lock);
                if (gui->ve_voice + 1 < tv) gui->ve_voice++;
                gui_ve_load_from_scrubber(gui, cli);
                return true;
            }
            if (pt_in(mx, my, dx + 292, dy + 48, 128, 22)) {
                gui_ve_load_from_scrubber(gui, cli);
                gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                return true;
            }
            /* Presets */
            for (int p = 0; p < 6; p++) {
                if (pt_in(mx, my, dx + 16 + p * 130, dy + 88, 122, 24)) {
                    gui_ve_load_preset(gui, p);
                    gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                    return true;
                }
            }
            /* Note < / >, OCT- / OCT+, PLAY NOTE */
            if (pt_in(mx, my, dx + 16, dy + 132, 28, 24)) {
                if (gui->ve_note_midi > 24) gui->ve_note_midi--;
                if (gui->ve_playing) gui_ve_apply_to_rack(gui, cli, true);
                return true;
            }
            if (pt_in(mx, my, dx + 180, dy + 132, 28, 24)) {
                if (gui->ve_note_midi < 108) gui->ve_note_midi++;
                if (gui->ve_playing) gui_ve_apply_to_rack(gui, cli, true);
                return true;
            }
            if (pt_in(mx, my, dx + 216, dy + 132, 48, 24)) {
                gui->ve_note_midi -= 12;
                if (gui->ve_note_midi < 24) gui->ve_note_midi = 24;
                if (gui->ve_playing) gui_ve_apply_to_rack(gui, cli, true);
                return true;
            }
            if (pt_in(mx, my, dx + 270, dy + 132, 48, 24)) {
                gui->ve_note_midi += 12;
                if (gui->ve_note_midi > 108) gui->ve_note_midi = 108;
                if (gui->ve_playing) gui_ve_apply_to_rack(gui, cli, true);
                return true;
            }
            if (pt_in(mx, my, dx + 334, dy + 132, 130, 24)) {
                gui->ve_playing = !gui->ve_playing;
                gui_ve_apply_to_rack(gui, cli, true);
                return true;
            }
            /* Waveforms: TRI / SAW / PULSE / NOISE */
            const uint8_t wb[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
            for (int w = 0; w < 4; w++) {
                if (pt_in(mx, my, dx + 16 + w * 96, dy + 180, 88, 26)) {
                    gui->ve_wave ^= wb[w];
                    gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                    return true;
                }
            }
            /* Sync / Ring / Filter */
            if (pt_in(mx, my, dx + 430, dy + 180, 88, 26)) {
                gui->ve_sync = !gui->ve_sync;
                gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                return true;
            }
            if (pt_in(mx, my, dx + 526, dy + 180, 88, 26)) {
                gui->ve_ring = !gui->ve_ring;
                gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                return true;
            }
            if (pt_in(mx, my, dx + 622, dy + 180, 96, 26)) {
                gui->ve_filter = !gui->ve_filter;
                gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                return true;
            }
            /* PW bar */
            if (pt_in(mx, my, dx + 16, dy + 236, 380, 22)) {
                int rel = mx - (dx + 16);
                int pw = (rel * 4095) / 379;
                if (pw < 0) pw = 0; if (pw > 4095) pw = 4095;
                gui->ve_pw = (uint16_t)pw;
                gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                return true;
            }
            /* PAN bar */
            if (pt_in(mx, my, dx + 430, dy + 236, 370, 22)) {
                int rel = mx - (dx + 430);
                int pan = (rel * 255) / 369;
                if (pan < 0) pan = 0; if (pan > 255) pan = 255;
                gui->ve_pan = (uint8_t)pan;
                gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                return true;
            }
            /* ADSR bars and - / + steppers */
            uint8_t *adsr[4] = {&gui->ve_attack, &gui->ve_decay, &gui->ve_sustain, &gui->ve_release};
            for (int i = 0; i < 4; i++) {
                int ay = dy + 292 + i * 44;
                if (pt_in(mx, my, dx + 120, ay, 24, 22)) {
                    if (*adsr[i] > 0) (*adsr[i])--;
                    gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                    return true;
                }
                if (pt_in(mx, my, dx + 150, ay, 480, 22)) {
                    int rel = mx - (dx + 150);
                    int v = (rel * 15) / 479;
                    if (v < 0) v = 0; if (v > 15) v = 15;
                    *adsr[i] = (uint8_t)v;
                    gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                    return true;
                }
                if (pt_in(mx, my, dx + 636, ay, 24, 22)) {
                    if (*adsr[i] < 15) (*adsr[i])++;
                    gui_ve_apply_to_rack(gui, cli, gui->ve_playing);
                    return true;
                }
            }
            /* WRITE TO INIT (cycle 0) */
            if (pt_in(mx, my, dx + 16, dy + dh - 42, 230, 28)) {
                gui_ve_write_to_init(gui, cli);
                return true;
            }
        }
        return true;
    }

    /* Modal SID Header & Warning dialog */
    if (gui->hdr_dialog_open) {
        const int dx = 140, dy = 80, dw = 760, dh = 580;
        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE || sym == SDLK_RETURN) {
                gui->hdr_dialog_open = false;
            }
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 36, 84, 24)) {
                gui->hdr_dialog_open = false;
            }
        }
        return true;
    }

    /* Modal Rack Configuration & Memory Layout dialog */
    /* Modal SID+ Register Detail popup */
    if (gui->reg_detail_open) {
        const int dx = 200, dy = 200, dw = 640, dh = 260;
        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE || sym == SDLK_RETURN) gui->reg_detail_open = false;
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 36, 84, 24)) {
                gui->reg_detail_open = false;
            }
        }
        return true;
    }

    /* Modal Overwrite Confirmation dialog */
    if (gui->confirm_overwrite_open) {
        const int dx = 220, dy = 240, dw = 600, dh = 160;
        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE) {
                gui->confirm_overwrite_open = false;
                gui->confirm_overwrite_path[0] = '\0';
            } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                execute_save_dialog(gui, cli, true);
            }
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 38, 84, 26)) {
                gui->confirm_overwrite_open = false;
                gui->confirm_overwrite_path[0] = '\0';
                return true;
            }
            if (pt_in(mx, my, dx + dw - 216, dy + dh - 38, 108, 26)) {
                execute_save_dialog(gui, cli, true);
                return true;
            }
        }
        return true;
    }

    /* Modal Reload-After-Edit Confirmation dialog */
    if (gui->confirm_reload_open) {
        const int dx = 200, dy = 230, dw = 640, dh = 180;
        if (ev->type == SDL_KEYDOWN) {
            SDL_Keycode sym = ev->key.keysym.sym;
            if (sym == SDLK_ESCAPE) {
                gui->confirm_reload_open = false;
                gui->confirm_reload_path[0] = '\0';
            } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                execute_reload_after_edit(gui, cli);
            }
            return true;
        }
        if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
            int mx = ev->button.x, my = ev->button.y;
            if (!pt_in(mx, my, dx, dy, dw, dh) ||
                pt_in(mx, my, dx + dw - 34, dy + 8, 24, 22) ||
                pt_in(mx, my, dx + dw - 100, dy + dh - 38, 84, 26)) {
                gui->confirm_reload_open = false;
                gui->confirm_reload_path[0] = '\0';
                return true;
            }
            if (pt_in(mx, my, dx + dw - 216, dy + dh - 38, 108, 26)) {
                execute_reload_after_edit(gui, cli);
                return true;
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
                execute_save_dialog(gui, cli, false);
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
            /* [DIR...] button to change output directory */
            if (pt_in(mx, my, dx + dw - 106, dy + 42, 88, 22)) {
                gui->save_dialog_open = false;
                gui->load_dialog_open = true;
                gui->pick_dir_mode = true;
                browser_scan_dir(gui, gui->save_dir[0] ? gui->save_dir : ".");
                return true;
            }
            if (pt_in(mx, my, dx + dw - 196, dy + dh - 38, 88, 26)) {
                execute_save_dialog(gui, cli, false);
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

    if (ev->type == SDL_TEXTINPUT && gui->mode == GUI_MODE_INSTR && gui->instr_id_focused) {
        InstrumentDef *def = &gui->instr_bank.items[gui->instr_sel];
        const char *txt = ev->text.text;
        for (size_t i = 0; txt[i]; i++) {
            char c = txt[i];
            if ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '-') {
                size_t len = strlen(def->id);
                if (len + 1 < sizeof(def->id)) {
                    def->id[len] = c;
                    def->id[len + 1] = '\0';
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

        if (gui->mode == GUI_MODE_INSTR && gui->instr_id_focused) {
            InstrumentDef *def = &gui->instr_bank.items[gui->instr_sel];
            if (sym == SDLK_BACKSPACE) {
                int len = (int)strlen(def->id);
                if (len > 0) def->id[len - 1] = '\0';
            } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                if (!def->id[0]) snprintf(def->id, sizeof(def->id), "instrument_%d", gui->instr_sel + 1);
                gui->instr_id_focused = false;
            }
            return true;
        }

        if (gui->cmd_focused) {
            if (sym == SDLK_BACKSPACE) {
                int len = (int)strlen(gui->cmd_input);
                if (len > 0) gui->cmd_input[len - 1] = '\0';
            } else if (sym == SDLK_RETURN || sym == SDLK_KP_ENTER) {
                if (gui->cmd_input[0]) {
                    char echo[220], reply[1024];
                    snprintf(echo, sizeof(echo), "> %s", gui->cmd_input);
                    cmd_log_push(gui, echo);
                    bool cont = cli_execute(cli, gui->cmd_input, reply, sizeof(reply));
                    cmd_log_push(gui, reply);
                    const char *nl = strchr(reply, '\n');
                    size_t slen = nl ? (size_t)(nl - reply) : strlen(reply);
                    if (slen >= sizeof(gui->status_msg)) slen = sizeof(gui->status_msg) - 1;
                    memcpy(gui->status_msg, reply, slen);
                    gui->status_msg[slen] = '\0';
                    gui->cmd_input[0] = '\0';
                    if (!cont) return false;
                }
            }
            return true;
        }

        if (gui->mode != GUI_MODE_VISUAL &&
            (sym == SDLK_RETURN || sym == SDLK_SLASH || sym == SDLK_COLON || sym == SDLK_TAB)) {
            gui->mode = GUI_MODE_CONSOLE;
            gui->cmd_focused = true;
            return true;
        }
        if (sym == SDLK_SPACE) {
            gui_toggle_play_pause(gui, cli);
            return true;
        }
        if (gui->mode == GUI_MODE_ANALYSIS && gui->analysis_view == 0 &&
            (sym == SDLK_HOME || sym == SDLK_END || sym == SDLK_UP || sym == SDLK_DOWN)) {
            gui_nav_script_block(gui, cli, sym);
            return true;
        }
        if (sym == SDLK_F1) { gui->active_voice = gui->voice_bank * 3 + 0; return true; }
        if (sym == SDLK_F2) { gui->active_voice = gui->voice_bank * 3 + 1; return true; }
        if (sym == SDLK_F3) { gui->active_voice = gui->voice_bank * 3 + 2; return true; }
        if (sym == SDLK_F4) { gui->mode = GUI_MODE_VISUAL; gui->cmd_focused = false; return true; }
        if (sym == SDLK_F5) { gui->mode = GUI_MODE_RACK; gui->cmd_focused = false; return true; }
        if (sym == SDLK_F6) { gui->mode = GUI_MODE_ANALYSIS; gui->cmd_focused = false; return true; }
        if (sym == SDLK_F7) { gui->mode = GUI_MODE_CREATE; gui->cmd_focused = false; return true; }
        if (sym == SDLK_F8) { gui->mode = GUI_MODE_CONSOLE; gui->cmd_focused = true; return true; }
        if (sym == SDLK_F9) { gui->mode = GUI_MODE_INSTR; gui->cmd_focused = false; return true; }
    }

    if (ev->type == SDL_MOUSEWHEEL) {
        int mx = 0, my = 0;
        SDL_GetMouseState(&mx, &my);
        if (gui->mode == GUI_MODE_INSTR && ui_in(mx, my, L.instr_code)) {
            gui->instr_code_scroll -= ev->wheel.y * 3;
            if (gui->instr_code_scroll < 0) gui->instr_code_scroll = 0;
            return true;
        }
        if (gui->mode == GUI_MODE_VISUAL && ui_in(mx, my, L.vis_score)) {
            SDL_LockMutex(cli->lock);
            if (cli->script->loaded) {
                double dur = cli->script->total_sec > 0.0 ? cli->script->total_sec : script_total_duration_sec(cli->script);
                double nt = cli->script->elapsed_sec - ev->wheel.y * (gui->score_window_sec * 0.12);
                if (nt < 0.0) nt = 0.0;
                if (nt > dur) nt = dur;
                script_seek(cli->script, cli->rack, nt);
            }
            SDL_UnlockMutex(cli->lock);
            return true;
        }
        if (gui->mode == GUI_MODE_ANALYSIS) {
            const int vis_rows = (L.ana_body.h - 32) / 14;
            if (pt_in(mx, my, 16, 228, 1008, 408)) {
                if (gui->analysis_view == 1) {
                    int max_s = gui->dis_listing.count - vis_rows;
                    if (max_s < 0) max_s = 0;
                    gui->dis_scroll -= ev->wheel.y * 4;
                    if (gui->dis_scroll < 0) gui->dis_scroll = 0;
                    if (gui->dis_scroll > max_s) gui->dis_scroll = max_s;
                } else if (gui->analysis_view == 0) {
                    int max_s = gui->scr_listing.count - vis_rows;
                    if (max_s < 0) max_s = 0;
                    gui->scr_scroll -= ev->wheel.y * 4;
                    if (gui->scr_scroll < 0) gui->scr_scroll = 0;
                    if (gui->scr_scroll > max_s) gui->scr_scroll = max_s;
                } else {
                    SDL_LockMutex(cli->lock);
                    if (cli->script->loaded) {
                        double dur = cli->script->total_sec > 0.0 ? cli->script->total_sec : script_total_duration_sec(cli->script);
                        double nt = cli->script->elapsed_sec - ev->wheel.y * (gui->score_window_sec * 0.12);
                        if (nt < 0.0) nt = 0.0;
                        if (nt > dur) nt = dur;
                        script_seek(cli->script, cli->rack, nt);
                    }
                    SDL_UnlockMutex(cli->lock);
                    gui_sync_script_to_scrub(gui, cli);
                }
                return true;
            }
        }
    }

    if (ev->type == SDL_MOUSEMOTION) {
        if (gui->scrubbing) {
            scrub_to_x(&L, cli, ev->motion.x);
            gui_sync_script_to_scrub(gui, cli);
            return true;
        }
        if (gui->filter_drag_fc && gui->mode == GUI_MODE_CREATE) {
            int fc = ((ev->motion.x - 28) * 2047) / 279;
            if (fc < 0) fc = 0; if (fc > 2047) fc = 2047;
            SDL_LockMutex(cli->lock);
            for (int c = 0; c < cli->rack->num_chips; c++) {
                if (cli->rack->chips[c].type == CHIP_SID) {
                    sid_poke(&cli->rack->chips[c].sid, 0x15, (uint8_t)(fc & 0x07));
                    sid_poke(&cli->rack->chips[c].sid, 0x16, (uint8_t)((fc >> 3) & 0xFF));
                }
            }
            SDL_UnlockMutex(cli->lock);
            return true;
        }
        if (gui->filter_drag_res && gui->mode == GUI_MODE_CREATE) {
            int res = ((ev->motion.x - 324) * 15) / 163;
            if (res < 0) res = 0; if (res > 15) res = 15;
            SDL_LockMutex(cli->lock);
            for (int c = 0; c < cli->rack->num_chips; c++) {
                if (cli->rack->chips[c].type == CHIP_SID) {
                    uint8_t r17 = cli->rack->chips[c].sid.regs[0x17] & 0x0F;
                    sid_poke(&cli->rack->chips[c].sid, 0x17, (uint8_t)((res << 4) | r17));
                }
            }
            SDL_UnlockMutex(cli->lock);
            return true;
        }
    }

    if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_RIGHT &&
        gui->mode == GUI_MODE_CREATE && ui_in(ev->button.x, ev->button.y, L.create_roll)) {
        SDL_LockMutex(cli->lock);
        double cur_t = cli->script->elapsed_sec;
        SDL_UnlockMutex(cli->lock);
        int idx = gui_find_score_note_at(gui, L.create_roll.x, L.create_roll.y, L.create_roll.w, L.create_roll.h,
                                         cur_t, ev->button.x, ev->button.y);
        if (idx >= 0) gui_delete_jam_note(gui, cli, idx);
        return true;
    }

    if (ev->type == SDL_MOUSEBUTTONDOWN && ev->button.button == SDL_BUTTON_LEFT) {
        int mx = ev->button.x, my = ev->button.y;

        gui->cmd_focused = (gui->mode == GUI_MODE_CONSOLE) && ui_in(mx, my, L.workspace);

        /* Scrubber bar */
        if (ui_in(mx, my, L.scrub_bar) && mx >= L.scrub_track.x - 4 && mx <= L.scrub_track.x + L.scrub_track.w + 4) {
            gui->scrubbing = true;
            scrub_to_x(&L, cli, mx);
            gui_sync_script_to_scrub(gui, cli);
            return true;
        }

        /* 1. Load... dialog button */
        if (ui_in(mx, my, L.btn_load)) {
            gui->load_dialog_open = true;
            gui->pick_dir_mode = false;
            browser_scan_dir(gui, gui->browser_dir[0] ? gui->browser_dir : ".");
            return true;
        }

        /* 2. Save... button */
        if (ui_in(mx, my, L.btn_save)) {
            gui->save_dialog_open = true;
            gui->save_is_export = false;
            gui->save_is_listing = false;
            gui_default_save_name(cli, ".rslab", gui->save_filename, sizeof(gui->save_filename));
            return true;
        }

        /* 3. Play / Pause button */
        if (ui_in(mx, my, L.btn_play)) {
            gui_toggle_play_pause(gui, cli);
            return true;
        }

        /* 4. Workspace Mode Switcher: PLAYER / RACK / ANALYSIS / CONSOLE / CREATE */
        if (ui_in(mx, my, L.mode_btns[0])) { gui->mode = GUI_MODE_VISUAL; gui->cmd_focused = false; return true; }
        if (ui_in(mx, my, L.mode_btns[1])) { gui->mode = GUI_MODE_RACK; gui->cmd_focused = false; return true; }
        if (ui_in(mx, my, L.mode_btns[2])) { gui->mode = GUI_MODE_ANALYSIS; gui->cmd_focused = false; return true; }
        if (ui_in(mx, my, L.mode_btns[3])) { gui->mode = GUI_MODE_CONSOLE; gui->cmd_focused = true; return true; }
        if (ui_in(mx, my, L.mode_btns[4])) { gui->mode = GUI_MODE_CREATE; gui->cmd_focused = false; return true; }
        if (ui_in(mx, my, L.mode_btns[5])) { gui->mode = GUI_MODE_INSTR; gui->cmd_focused = false; return true; }

        /* Vol - / + */
        if (ui_in(mx, my, L.btn_vol_minus)) {
            SDL_LockMutex(cli->lock);
            uint8_t v = cli->rack->master_vol;
            if (v > 0) v--;
            rack_set_vol(cli->rack, v);
            SDL_UnlockMutex(cli->lock);
            return true;
        }
        if (ui_in(mx, my, L.btn_vol_plus)) {
            SDL_LockMutex(cli->lock);
            uint8_t v = cli->rack->master_vol;
            if (v < 15) v++;
            rack_set_vol(cli->rack, v);
            SDL_UnlockMutex(cli->lock);
            return true;
        }

        /* Mode-specific controls */
        if (gui->mode == GUI_MODE_CONSOLE) return true;
        if (gui->mode == GUI_MODE_INSTR) {
            return gui_handle_instr_click(gui, cli, &L, mx, my);
        }
        if (gui->mode == GUI_MODE_VISUAL) {
            if (ui_in(mx, my, L.top_left)) {
                SDL_LockMutex(cli->lock);
                int tv = rack_total_voices(cli->rack);
                SDL_UnlockMutex(cli->lock);
                gui->scope_voice++;
                if (gui->scope_voice >= tv) gui->scope_voice = -1;
                return true;
            }
            if (ui_in(mx, my, L.top_right)) {
                SDL_LockMutex(cli->lock);
                int tv = rack_total_voices(cli->rack);
                int clicked_gv = -1;
                for (int gv = 0; gv < tv; gv++) {
                    int bx, by, cw, ch;
                    gui_visual_voice_rect(L.top_right.x, L.top_right.y, L.top_right.w, L.top_right.h, tv, gv, &bx, &by, &cw, &ch);
                    if (!pt_in(mx, my, bx, by, cw, ch)) continue;
                    if (pt_in(mx, my, bx + cw - 22, by, 22, ch)) {
                        bool m = !rack_is_voice_muted(cli->rack, gv);
                        rack_set_voice_muted(cli->rack, gv, m);
                        snprintf(gui->status_msg, sizeof(gui->status_msg), "Voice %d %s", gv + 1, m ? "MUTED" : "UNMUTED");
                    } else {
                        clicked_gv = gv;
                    }
                    break;
                }
                SDL_UnlockMutex(cli->lock);
                if (clicked_gv >= 0) {
                    gui->active_voice = clicked_gv;
                    gui_open_voice_editor(gui, cli, clicked_gv);
                }
                return true;
            }
            if (gui_handle_score_hdr_click(gui, L.vis_score.x, L.vis_score.y, L.vis_score.w, mx, my)) {
                return true;
            }
            UiRect roll = ui_rect(L.vis_score.x + 58, L.vis_score.y + 26, L.vis_score.w - 64, L.vis_score.h - 32);
            if (ui_in(mx, my, roll)) {
                SDL_LockMutex(cli->lock);
                double cur_t = cli->script->elapsed_sec;
                double dur = cli->script->total_sec > 0.0 ? cli->script->total_sec : script_total_duration_sec(cli->script);
                double win = gui->score_window_sec > 0.0 ? gui->score_window_sec : 8.0;
                double t0 = cur_t - win * 0.25;
                double clicked_t = t0 + ((double)(mx - roll.x) / (double)roll.w) * win;
                if (clicked_t < 0.0) clicked_t = 0.0;
                if (clicked_t > dur) clicked_t = dur;
                if (cli->script->loaded) script_seek(cli->script, cli->rack, clicked_t);
                SDL_UnlockMutex(cli->lock);
                return true;
            }
            return true;
        }
        if (gui->mode == GUI_MODE_RACK) {
            /* Top-Left: Rack presets, stereo, reset, chip slot selector */
            if (pt_in(mx, my, 28, 108, 186, 24)) {
                cycle_rack_preset(gui, cli);
                return true;
            }
            if (pt_in(mx, my, 222, 108, 134, 24)) {
                SDL_LockMutex(cli->lock);
                bool next = !cli->rack->stereo;
                rack_set_stereo(cli->rack, next);
                SDL_UnlockMutex(cli->lock);
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Stereo: %s", next ? "ON" : "OFF");
                return true;
            }
            if (pt_in(mx, my, 364, 108, 124, 24)) {
                SDL_LockMutex(cli->lock);
                cli->script->running = false;
                rack_reset(cli->rack);
                SDL_UnlockMutex(cli->lock);
                snprintf(gui->status_msg, sizeof(gui->status_msg), "Sound rack reset.");
                return true;
            }
            for (int c = 0; c < RACK_MAX_CHIPS; c++) {
                if (pt_in(mx, my, 28 + c * 58, 152, 52, 24)) {
                    SDL_LockMutex(cli->lock);
                    if (c < cli->rack->num_chips) gui->live_chip = c;
                    SDL_UnlockMutex(cli->lock);
                    return true;
                }
            }

            /* Top-Right: Selected chip filter LP/BP/HP, V1/V2/V3 route, Cutoff & Res */
            const uint8_t fbits[3] = {SID_FILT_LP, SID_FILT_BP, SID_FILT_HP};
            for (int i = 0; i < 3; i++) {
                if (pt_in(mx, my, 536 + i * 44, 112, 38, 20)) {
                    SDL_LockMutex(cli->lock);
                    int vc = gui->live_chip;
                    if (vc >= 0 && vc < cli->rack->num_chips && cli->rack->chips[vc].type == CHIP_SID) {
                        sid_poke(&cli->rack->chips[vc].sid, 0x18, cli->rack->chips[vc].sid.regs[0x18] ^ fbits[i]);
                    }
                    SDL_UnlockMutex(cli->lock);
                    return true;
                }
                if (pt_in(mx, my, 688 + i * 38, 112, 32, 20)) {
                    SDL_LockMutex(cli->lock);
                    int vc = gui->live_chip;
                    if (vc >= 0 && vc < cli->rack->num_chips && cli->rack->chips[vc].type == CHIP_SID) {
                        sid_poke(&cli->rack->chips[vc].sid, 0x17, cli->rack->chips[vc].sid.regs[0x17] ^ (1 << i));
                    }
                    SDL_UnlockMutex(cli->lock);
                    return true;
                }
            }
            if (pt_in(mx, my, 536, 152, 270, 18)) {
                int fc = ((mx - 536) * 2047) / 269;
                if (fc < 0) fc = 0; if (fc > 2047) fc = 2047;
                SDL_LockMutex(cli->lock);
                int vc = gui->live_chip;
                if (vc >= 0 && vc < cli->rack->num_chips && cli->rack->chips[vc].type == CHIP_SID) {
                    sid_poke(&cli->rack->chips[vc].sid, 0x15, (uint8_t)(fc & 0x07));
                    sid_poke(&cli->rack->chips[vc].sid, 0x16, (uint8_t)((fc >> 3) & 0xFF));
                }
                SDL_UnlockMutex(cli->lock);
                return true;
            }
            if (pt_in(mx, my, 822, 152, 182, 18)) {
                int res = ((mx - 822) * 15) / 181;
                if (res < 0) res = 0; if (res > 15) res = 15;
                SDL_LockMutex(cli->lock);
                int vc = gui->live_chip;
                if (vc >= 0 && vc < cli->rack->num_chips && cli->rack->chips[vc].type == CHIP_SID) {
                    uint8_t r17 = cli->rack->chips[vc].sid.regs[0x17] & 0x0F;
                    sid_poke(&cli->rack->chips[vc].sid, 0x17, (uint8_t)((res << 4) | r17));
                }
                SDL_UnlockMutex(cli->lock);
                return true;
            }

            /* 4-chip Live SID+ Register Map panels (k=0..3) */
            SDL_LockMutex(cli->lock);
            int nc = cli->rack->num_chips;
            int view_chip = gui->live_chip;
            if (view_chip < 0) view_chip = 0;
            if (view_chip >= nc) view_chip = nc - 1;
            int shown_count = (nc < 4) ? nc : 4;
            int slot3_chip = (nc > 4 && view_chip >= 3) ? view_chip : 3;
            SDL_UnlockMutex(cli->lock);

            if (nc > 4) {
                int py3 = 224 + 3 * 136;
                if (pt_in(mx, my, 896, py3 + 4, 22, 16)) {
                    gui->live_chip = (slot3_chip > 3) ? (slot3_chip - 1) : 3;
                    return true;
                }
                if (pt_in(mx, my, 996, py3 + 4, 22, 16)) {
                    gui->live_chip = (slot3_chip + 1 < nc) ? (slot3_chip + 1) : (nc - 1);
                    return true;
                }
            }

            for (int k = 0; k < shown_count; k++) {
                int py = 224 + k * 136;
                int c = (k < 3) ? k : slot3_chip;
                if (pt_in(mx, my, 16, py, 1008, 132)) {
                    SDL_LockMutex(cli->lock);
                    bool is_sid = (c >= 0 && c < cli->rack->num_chips &&
                                   cli->rack->chips[c].type == CHIP_SID);
                    SDL_UnlockMutex(cli->lock);
                    gui->live_chip = c;
                    if (is_sid && pt_in(mx, my, 24, py + 24, 990, 96)) {
                        for (int i = 0; i < SID_NUM_REGS; i++) {
                            int col = i % 11, row = i / 11;
                            int rx = 24 + col * 90, ry = py + 24 + row * 32;
                            if (pt_in(mx, my, rx, ry, 86, 28)) {
                                gui->reg_detail_chip = c;
                                gui->reg_detail_reg = i;
                                gui->reg_detail_open = true;
                                return true;
                            }
                        }
                    }
                    return true;
                }
            }
            return true;
        } else if (gui->mode == GUI_MODE_ANALYSIS) {
            if (pt_in(mx, my, 28, 124, 108, 22)) {
                gui->analysis_sample_frames = !gui->analysis_sample_frames;
                return true;
            }
            if (pt_in(mx, my, 144, 124, 86, 22)) {
                if (gui->analysis_window == 0) gui->analysis_window = 256;
                else if (gui->analysis_window == 256) gui->analysis_window = 1024;
                else gui->analysis_window = 0;
                return true;
            }
            if (pt_in(mx, my, 238, 124, 90, 22)) {
                gui_reimport_analysis(gui, cli);
                return true;
            }
            if (pt_in(mx, my, 336, 124, 68, 22)) {
                SDL_LockMutex(cli->lock);
                bool has_hdr = (cli->script->sid_header_report != NULL || cli->script->sid_warning[0] != '\0');
                SDL_UnlockMutex(cli->lock);
                if (has_hdr) {
                    gui->hdr_dialog_open = true;
                } else {
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "Load a .sid file first to view its header.");
                }
                return true;
            }
            if (pt_in(mx, my, 28, 156, 146, 22)) {
                gui->analysis_view = 0;
                SDL_LockMutex(cli->lock);
                double t = cli->script->elapsed_sec;
                SDL_UnlockMutex(cli->lock);
                gui_eval_rslab_at_time(gui, cli, t);
                return true;
            }
            if (pt_in(mx, my, 182, 156, 134, 22)) {
                gui->analysis_view = 1;
                return true;
            }
            if (pt_in(mx, my, 324, 156, 148, 22)) {
                gui->analysis_view = 2;
                SDL_LockMutex(cli->lock);
                double t = cli->script->elapsed_sec;
                SDL_UnlockMutex(cli->lock);
                gui_eval_rslab_at_time(gui, cli, t);
                return true;
            }
            if (gui->analysis_view != 1) {
                /* Chip < > selector */
                if (pt_in(mx, my, 896, 80, 22, 16)) {
                    if (gui->inspect_chip > 0) gui->inspect_chip--;
                    gui_eval_rslab_at_time(gui, cli, gui->inspect_time_sec);
                    return true;
                }
                if (pt_in(mx, my, 998, 80, 22, 16)) {
                    SDL_LockMutex(cli->lock);
                    int nc = cli->rack->num_chips;
                    SDL_UnlockMutex(cli->lock);
                    if (gui->inspect_chip + 1 < nc) gui->inspect_chip++;
                    gui_eval_rslab_at_time(gui, cli, gui->inspect_time_sec);
                    return true;
                }
                /* Click anywhere else inside Register Inspector box -> open SID+ map popup */
                if (pt_in(mx, my, 520, 76, 504, 142)) {
                    if (!gui->inspect_valid) {
                        SDL_LockMutex(cli->lock);
                        double t = cli->script->elapsed_sec;
                        SDL_UnlockMutex(cli->lock);
                        gui_eval_rslab_at_time(gui, cli, t);
                    }
                    gui->reg_dialog_open = true;
                    return true;
                }
            }
            if (gui->analysis_view == 0) {
                /* Small Edit button in RSLAB Script header bar */
                if (ui_in(mx, my, L.ana_edit)) {
                    gui_edit_rslab_script(gui, cli);
                    return true;
                }
                /* Click on a RSLAB Script line to move main scrubber & inspect registers */
                if (pt_in(mx, my, L.ana_body.x + 6, L.ana_body.y + 26, L.ana_body.w - 12, L.ana_body.h - 32)) {
                    int row = (my - (L.ana_body.y + 30)) / 14;
                    int idx = gui->scr_scroll + row;
                    if (row >= 0 && idx >= 0 && idx < gui->scr_listing.count) {
                        gui->scr_selected_line = idx;
                        SDL_LockMutex(cli->lock);
                        double bpm = cli->script->bpm;
                        double clk = cli->script->clock_hz;
                        double t = 0.0;
                        bool has_t = gui_parse_line_time_sec(gui->scr_listing.lines[idx], bpm, clk, &t);
                        if (has_t && cli->script->loaded) {
                            script_seek(cli->script, cli->rack, t);
                        }
                        SDL_UnlockMutex(cli->lock);
                        if (has_t) {
                            gui_eval_rslab_at_time(gui, cli, t);
                        }
                    }
                    return true;
                }
            } else if (gui->analysis_view == 2) {
                /* Score view header controls: ROLL/SHEET & Zoom -/+ */
                if (gui_handle_score_hdr_click(gui, L.ana_body.x, L.ana_body.y, L.ana_body.w, mx, my)) {
                    return true;
                }
                /* Click in Piano-Roll / Sheet area -> seek to time */
                UiRect roll = ui_rect(L.ana_body.x + 58, L.ana_body.y + 26, L.ana_body.w - 64, L.ana_body.h - 32);
                if (ui_in(mx, my, roll)) {
                    SDL_LockMutex(cli->lock);
                    double cur_t = cli->script->elapsed_sec;
                    double dur = cli->script->total_sec > 0.0 ? cli->script->total_sec : script_total_duration_sec(cli->script);
                    double win = gui->score_window_sec > 0.0 ? gui->score_window_sec : 8.0;
                    double t0 = cur_t - win * 0.25;
                    double clicked_t = t0 + ((double)(mx - roll.x) / (double)roll.w) * win;
                    if (clicked_t < 0.0) clicked_t = 0.0;
                    if (clicked_t > dur) clicked_t = dur;
                    if (cli->script->loaded) script_seek(cli->script, cli->rack, clicked_t);
                    SDL_UnlockMutex(cli->lock);
                    gui_sync_script_to_scrub(gui, cli);
                    return true;
                }
            }
            return true;
        } else if (gui->mode == GUI_MODE_CREATE) {
            /* Instrument Selector panel (L.top_left) */
            if (ui_in(mx, my, L.top_left)) {
                if (pt_in(mx, my, L.top_left.x + L.top_left.w - 64, L.top_left.y + 4, 56, 18)) {
                    gui->instr_sel = gui->jam_cur_instr;
                    gui->mode = GUI_MODE_INSTR;
                    gui->cmd_focused = false;
                    return true;
                }
                int cols = (L.top_left.w >= 640) ? 3 : 2;
                int rows = 4;
                int pad = 8;
                int gx = L.top_left.x + pad;
                int gy = L.top_left.y + 26;
                int cw = (L.top_left.w - pad * (cols + 1)) / cols;
                int ch = 26;
                for (int i = 0; i < gui->instr_bank.count && i < cols * rows; i++) {
                    int r_idx = i / cols;
                    int c_idx = i % cols;
                    int bx = gx + c_idx * (cw + pad);
                    int by = gy + r_idx * (ch + 4);
                    if (pt_in(mx, my, bx, by, cw, ch)) {
                        gui->jam_cur_instr = i;
                        gui_apply_live_patch(gui, cli);
                        if (gui->jam_arm_track >= 0 && gui->jam_arm_track < GUI_MAX_JAM_TRACKS &&
                            gui->jam_tracks[gui->jam_arm_track].used) {
                            gui->jam_tracks[gui->jam_arm_track].instr = i;
                            gui_bake_jam_tracks(gui, cli);
                        } else {
                            const InstrumentDef *def = gui_get_bank_instr(gui, i);
                            snprintf(gui->status_msg, sizeof(gui->status_msg),
                                     "Selected instrument: %s", def ? def->id : "(none)");
                        }
                        return true;
                    }
                }
                return true;
            }
            if (ui_in(mx, my, L.top_right)) {
                SDL_LockMutex(cli->lock);
                int tv = rack_total_voices(cli->rack);
                SDL_UnlockMutex(cli->lock);
                gui->scope_voice++;
                if (gui->scope_voice >= tv) gui->scope_voice = -1;
                return true;
            }
            /* MIDI Jam Recorder controls (L.create_jam) */
            if (ui_in(mx, my, L.create_jam)) {
                int jx = L.create_jam.x + 8;
                int jy = L.create_jam.y;
                int rx = L.create_jam.x + L.create_jam.w;
                if (pt_in(mx, my, rx - 486, jy + 6, 232, 22)) {
                    if (gui->instr_bank.count > 0) {
                        gui->jam_cur_instr = (gui->jam_cur_instr + 1) % gui->instr_bank.count;
                    }
                    gui_apply_live_patch(gui, cli);
                    const InstrumentDef *def = gui_get_bank_instr(gui, gui->jam_cur_instr);
                    snprintf(gui->status_msg, sizeof(gui->status_msg),
                             "Live instrument: %s", def ? def->id : "(none)");
                    return true;
                }
                if (pt_in(mx, my, rx - 248, jy + 6, 54, 22)) {
                    gui->instr_sel = gui->jam_cur_instr;
                    gui->mode = GUI_MODE_INSTR;
                    gui->cmd_focused = false;
                    return true;
                }
                if (pt_in(mx, my, rx - 188, jy + 6, 180, 22)) {
                    gui->jam_rec_pad_learn = !gui->jam_rec_pad_learn;
                    if (gui->jam_rec_pad_learn) {
                        snprintf(gui->status_msg, sizeof(gui->status_msg),
                                 "Tap any pad on your MIDI controller to bind REC start/stop...");
                    }
                    return true;
                }
                if (pt_in(mx, my, jx, jy + 34, 96, 26)) {
                    if (gui->jam_state == JAM_IDLE) gui_start_jam_record(gui, cli);
                    else gui_stop_jam_record(gui, cli);
                    return true;
                }
                if (pt_in(mx, my, jx + 104, jy + 34, 118, 26)) {
                    gui->jam_metronome = !gui->jam_metronome;
                    return true;
                }
                if (pt_in(mx, my, jx + 230, jy + 34, 126, 26)) {
                    gui->jam_leadin = !gui->jam_leadin;
                    return true;
                }
                if (pt_in(mx, my, jx + 368, jy + 37, 22, 20)) {
                    if (gui->seq_bpm > 40) gui->seq_bpm -= 5;
                    return true;
                }
                if (pt_in(mx, my, jx + 454, jy + 37, 22, 20)) {
                    if (gui->seq_bpm < 240) gui->seq_bpm += 5;
                    return true;
                }
                return true;
            }

            /* Multi-Track Studio list (L.create_tracks) */
            if (ui_in(mx, my, L.create_tracks)) {
                int tx = L.create_tracks.x + 8;
                int ty = L.create_tracks.y;
                int tw = L.create_tracks.w - 16;
                if (pt_in(mx, my, L.create_tracks.x + L.create_tracks.w - 210, ty + 4, 102, 20)) {
                    gui->jam_del_note_mode = !gui->jam_del_note_mode;
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "%s",
                             gui->jam_del_note_mode
                             ? "Delete Note mode ON: click any note in the Piano Roll or Sheet below to delete it."
                             : "Delete Note mode OFF (right-click any note still deletes).");
                    return true;
                }
                if (pt_in(mx, my, L.create_tracks.x + L.create_tracks.w - 100, ty + 4, 92, 20)) {
                    for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) {
                        memset(&gui->jam_tracks[t], 0, sizeof(JamTrack));
                    }
                    gui->jam_arm_track = -1;
                    gui_bake_jam_tracks(gui, cli);
                    return true;
                }
                for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) {
                    int ry = ty + 28 + t * 26;
                    if (ry + 24 > ty + L.create_tracks.h) break;
                    if (!gui->jam_tracks[t].used) continue;
                    /* ARM toggle */
                    if (pt_in(mx, my, tx + 44, ry + 1, 66, 22)) {
                        gui->jam_arm_track = (gui->jam_arm_track == t) ? -1 : t;
                        if (gui->jam_arm_track == t) {
                            gui->jam_cur_instr = gui->jam_tracks[t].instr;
                            gui_apply_live_patch(gui, cli);
                        }
                        return true;
                    }
                    /* Instrument cycle on this track */
                    if (pt_in(mx, my, tx + 118, ry + 1, 210, 22)) {
                        if (gui->instr_bank.count > 0) {
                            gui->jam_tracks[t].instr = (gui->jam_tracks[t].instr + 1) % gui->instr_bank.count;
                        }
                        gui_bake_jam_tracks(gui, cli);
                        return true;
                    }
                    int bx_r = tx + tw;
                    /* Mute */
                    if (pt_in(mx, my, bx_r - 94, ry + 1, 28, 22)) {
                        gui->jam_tracks[t].muted = !gui->jam_tracks[t].muted;
                        gui_bake_jam_tracks(gui, cli);
                        return true;
                    }
                    /* Solo */
                    if (pt_in(mx, my, bx_r - 62, ry + 1, 28, 22)) {
                        gui->jam_tracks[t].solo = !gui->jam_tracks[t].solo;
                        gui_bake_jam_tracks(gui, cli);
                        return true;
                    }
                    /* Delete */
                    if (pt_in(mx, my, bx_r - 30, ry + 1, 28, 22)) {
                        gui->jam_tracks[t].used = false;
                        gui->jam_tracks[t].event_count = 0;
                        gui->jam_tracks[t].solo = false;
                        gui->jam_tracks[t].muted = false;
                        if (gui->jam_arm_track == t) gui->jam_arm_track = -1;
                        gui_bake_jam_tracks(gui, cli);
                        return true;
                    }
                }
                return true;
            }

            /* Score / Sheet header controls */
            if (gui_handle_score_hdr_click(gui, L.create_roll.x, L.create_roll.y, L.create_roll.w, mx, my)) {
                return true;
            }
            if (ui_in(mx, my, L.create_roll)) {
                SDL_LockMutex(cli->lock);
                double cur_t = cli->script->elapsed_sec;
                double dur = cli->script->total_sec > 0.0 ? cli->script->total_sec : script_total_duration_sec(cli->script);
                SDL_UnlockMutex(cli->lock);
                if (gui->jam_del_note_mode) {
                    int idx = gui_find_score_note_at(gui, L.create_roll.x, L.create_roll.y,
                                                     L.create_roll.w, L.create_roll.h, cur_t, mx, my);
                    if (idx >= 0) gui_delete_jam_note(gui, cli, idx);
                    return true;
                }
                int gx = L.create_roll.x + 58, gw = L.create_roll.w - 64;
                if (gw > 0 && mx >= gx && mx < gx + gw) {
                    double win = gui->score_window_sec > 0.0 ? gui->score_window_sec : 8.0;
                    double t0 = cur_t - win * 0.25;
                    double clicked_t = t0 + ((double)(mx - gx) / (double)gw) * win;
                    if (clicked_t < 0.0) clicked_t = 0.0;
                    if (clicked_t > dur) clicked_t = dur;
                    SDL_LockMutex(cli->lock);
                    if (cli->script->loaded) script_seek(cli->script, cli->rack, clicked_t);
                    SDL_UnlockMutex(cli->lock);
                }
                return true;
            }
            return true;
        }

        /* Voice panels (y=228..388) */
        SDL_LockMutex(cli->lock);
        int tv_voices = rack_total_voices(cli->rack);
        SDL_UnlockMutex(cli->lock);
        if (tv_voices > 3 && pt_in(mx, my, 16, 228, 1008, 160)) {
            for (int gv = 0; gv < tv_voices; gv++) {
                int vx, vy, vw, vh;
                gui_dense_voice_rect(tv_voices, gv, &vx, &vy, &vw, &vh);
                if (!pt_in(mx, my, vx, vy, vw, vh)) continue;
                if (pt_in(mx, my, vx + vw - 22, vy + 4, 18, 14)) {
                    SDL_LockMutex(cli->lock);
                    bool m = !rack_is_voice_muted(cli->rack, gv);
                    rack_set_voice_muted(cli->rack, gv, m);
                    snprintf(gui->status_msg, sizeof(gui->status_msg), "Voice %d %s", gv + 1, m ? "MUTED" : "UNMUTED");
                    SDL_UnlockMutex(cli->lock);
                    return true;
                }
                gui->active_voice = gv;
                gui_open_voice_editor(gui, cli, gv);
                return true;
            }
        }
        for (int slot = 0; tv_voices <= 3 && slot < 3; slot++) {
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
        gui->filter_drag_fc = false;
        gui->filter_drag_res = false;
        if (gui->instr_held_note >= 0) {
            SDL_LockMutex(cli->lock);
            instr_audition_note_off(&gui->instr_audition, cli->rack, gui->instr_held_note);
            SDL_UnlockMutex(cli->lock);
            gui->instr_held_note = -1;
        }
    }

    return true;
}

static Color hsv_to_color(float h_deg, float s, float v) {
    while (h_deg >= 360.0f) h_deg -= 360.0f;
    while (h_deg < 0.0f) h_deg += 360.0f;
    float c = v * s;
    float x = c * (1.0f - fabsf(fmodf(h_deg / 60.0f, 2.0f) - 1.0f));
    float m = v - c;
    float rf = 0, gf = 0, bf = 0;
    if (h_deg < 60.0f)       { rf = c; gf = x; bf = 0; }
    else if (h_deg < 120.0f) { rf = x; gf = c; bf = 0; }
    else if (h_deg < 180.0f) { rf = 0; gf = c; bf = x; }
    else if (h_deg < 240.0f) { rf = 0; gf = x; bf = c; }
    else if (h_deg < 300.0f) { rf = x; gf = 0; bf = c; }
    else                     { rf = c; gf = 0; bf = x; }
    return (Color){
        (uint8_t)((rf + m) * 255.0f),
        (uint8_t)((gf + m) * 255.0f),
        (uint8_t)((bf + m) * 255.0f),
        255
    };
}

static Color voice_color(int voice, int total_v, float sat, float val) {
    if (total_v < 1) total_v = 1;
    float hue = 190.0f + (360.0f * (float)(voice % total_v)) / (float)total_v;
    return hsv_to_color(hue, sat, val);
}

static Color score_note_color(const ScoreNote *sn, int total_v, bool active) {
    return voice_color(sn->voice, total_v > 0 ? total_v : 3,
                       active ? 0.40f : 0.82f,
                       active ? 1.00f : 0.90f);
}

static int gui_scope_find_trigger(const float *buf, int pos, int len, int search_len) {
    if (search_len < 2) return pos;
    if (search_len >= len) search_len = len - 1;
    float peak = 0.0f;
    for (int i = 0; i < search_len; i++) {
        float a = fabsf(buf[(pos + i) % len]);
        if (a > peak) peak = a;
    }
    if (peak < 0.005f) return pos;

    float arm_lvl = -0.15f * peak;
    float trig_lvl = 0.05f * peak;
    bool armed = false;
    for (int i = 1; i < search_len; i++) {
        int i0 = (pos + i - 1) % len;
        int i1 = (pos + i) % len;
        if (!armed) {
            if (buf[i0] <= arm_lvl) armed = true;
            else continue;
        }
        if (buf[i0] <= trig_lvl && buf[i1] > trig_lvl) {
            return i1;
        }
    }
    return pos;
}

static void gui_scope_draw_trace(SDL_Renderer *r, const float *buf, int len, int trig_idx,
                                 double win_samples, int sx, int sw, int mid_y, float amp, Color col) {
    set_col(r, col);
    int prev_y = mid_y;
    for (int x = 0; x < sw; x++) {
        double f = (double)trig_idx + ((double)x / (double)(sw > 1 ? sw - 1 : 1)) * win_samples;
        int i0 = ((int)f) % len;
        if (i0 < 0) i0 += len;
        int i1 = (i0 + 1) % len;
        float frac = (float)(f - floor(f));
        float v = buf[i0] * (1.0f - frac) + buf[i1] * frac;
        int y = mid_y - (int)(v * amp);
        if (x > 0) SDL_RenderDrawLine(r, sx + x - 1, prev_y, sx + x, y);
        prev_y = y;
    }
}

static void gui_draw_oscilloscope(SDL_Renderer *r, int px, int py, int pw, int ph,
                                  const SoundRack *snap, bool stereo, int scope_voice) {
    fill_rect(r, px, py, pw, ph, C_PANEL);
    draw_rect(r, px, py, pw, ph, C_BORDER);

    int sx = px + 8, sw = pw - 16;
    if (sw < 4) return;

    int tv = rack_total_voices(snap);
    if (scope_voice >= 0 && scope_voice < tv) {
        int c_idx = 0, lv = 0;
        if (rack_map_voice(snap, scope_voice, &c_idx, &lv)) {
            const ChipSlot *cs = &snap->chips[c_idx];
            const float *vbuf = (cs->type == CHIP_SID) ? cs->sid.scope_v[lv] : cs->ym.scope_v[lv];
            int vpos = (cs->type == CHIP_SID) ? cs->sid.scope_pos : cs->ym.scope_pos;
            double hz = rack_get_voice_freq_hz(snap, scope_voice);
            double sr = snap->sample_rate > 0.0 ? snap->sample_rate : 44100.0;
            double win_samples = (hz > 15.0) ? (2.5 * sr / hz) : 256.0;
            if (win_samples < 24.0) win_samples = 24.0;
            if (win_samples > (double)(RACK_SCOPE_LEN / 2)) win_samples = (double)(RACK_SCOPE_LEN / 2);
            int search_len = RACK_SCOPE_LEN - (int)ceil(win_samples) - 2;
            int trig = gui_scope_find_trigger(vbuf, vpos, RACK_SCOPE_LEN, search_len);

            char nbuf[16];
            sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));
            char hdr[96];
            snprintf(hdr, sizeof(hdr), "VOICE %d SCOPE (%s %.0fHz) [CLICK: NEXT]", scope_voice + 1, nbuf, hz);
            draw_text(r, px + 8, py + 6, hdr, C_CYAN, 1);

            int mid_m = py + (ph * 54) / 100;
            float amp = (float)(ph * 34) / 100.0f;
            set_col(r, (Color){45, 50, 85, 255});
            SDL_RenderDrawLine(r, sx, mid_m, sx + sw, mid_m);
            gui_scope_draw_trace(r, vbuf, RACK_SCOPE_LEN, trig, win_samples, sx, sw, mid_m, amp, C_GREEN);
            return;
        }
    }

    draw_text(r, px + 8, py + 6,
              stereo ? "STEREO SCOPE (L=CYAN R=MAG) [CLICK: VOICE]" : "MONO SCOPE [CLICK: VOICE]",
              C_DIM, 1);
    int trig_l = gui_scope_find_trigger(snap->scope_l, snap->scope_pos, RACK_SCOPE_LEN, RACK_SCOPE_LEN / 2);
    double mix_win = (double)(RACK_SCOPE_LEN / 2);

    if (stereo) {
        int mid_l = py + (ph * 34) / 100;
        int mid_r = py + (ph * 74) / 100;
        float amp = (float)(ph * 17) / 100.0f;
        set_col(r, (Color){45, 50, 85, 255});
        SDL_RenderDrawLine(r, sx, mid_l, sx + sw, mid_l);
        SDL_RenderDrawLine(r, sx, mid_r, sx + sw, mid_r);

        gui_scope_draw_trace(r, snap->scope_l, RACK_SCOPE_LEN, trig_l, mix_win, sx, sw, mid_l, amp, C_CYAN);
        gui_scope_draw_trace(r, snap->scope_r, RACK_SCOPE_LEN, trig_l, mix_win, sx, sw, mid_r, amp, C_MAGENTA);
    } else {
        int mid_m = py + (ph * 54) / 100;
        float amp = (float)(ph * 34) / 100.0f;
        set_col(r, (Color){45, 50, 85, 255});
        SDL_RenderDrawLine(r, sx, mid_m, sx + sw, mid_m);
        gui_scope_draw_trace(r, snap->scope_l, RACK_SCOPE_LEN, trig_l, mix_win, sx, sw, mid_m, amp, C_GREEN);
    }
}

static void gui_draw_spectrum(SDL_Renderer *r, GuiState *gui, int sxp, int sy, int swp, int sh, const SoundRack *snap) {
    fill_rect(r, sxp, sy, swp, sh, C_PANEL);
    draw_rect(r, sxp, sy, swp, sh, C_BORDER);
    draw_text(r, sxp + 8, sy + 6, "REAL-TIME FREQUENCY SPECTRUM (50 Hz - 12 kHz)", C_DIM, 1);

    float re[RACK_SCOPE_LEN], im[RACK_SCOPE_LEN];
    for (int i = 0; i < RACK_SCOPE_LEN; i++) {
        int idx = (snap->scope_pos + i) % RACK_SCOPE_LEN;
        float s = 0.5f * (snap->scope_l[idx] + snap->scope_r[idx]);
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

    double sr = snap->sample_rate > 0.0 ? snap->sample_rate : 44100.0;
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

typedef enum {
    RHYTHM_WHOLE = 0,
    RHYTHM_HALF,
    RHYTHM_QUARTER,
    RHYTHM_EIGHTH,
    RHYTHM_SIXTEENTH
} RhythmKind;

static void score_midi_to_diatonic(int midi, int *out_step, int *out_acc) {
    /* Pitch class -> diatonic step (0=C..6=B) and accidental (-1=flat, 0=nat, +1=sharp) */
    static const int pc_step[12] = {0, 0, 1, 2, 2, 3, 3, 4, 4, 5, 6, 6};
    static const int pc_acc[12]  = {0, 1, 0,-1, 0, 0, 1, 0, 1, 0,-1, 0};
    if (midi < 0) midi = 0;
    if (midi > 127) midi = 127;
    int oct = (midi / 12) - 1; /* C4 = MIDI 60 -> oct 4 -> step 28 */
    int pc  = midi % 12;
    *out_step = (oct * 7) + pc_step[pc];
    *out_acc  = pc_acc[pc];
}

static void score_quantize_rhythm(double dur_beats, RhythmKind *out_kind, bool *out_dotted) {
    /* Allow slight staccato/breath gap (~12%) typical of gated .rslab notes */
    double b = dur_beats * 1.12;
    *out_dotted = false;
    if (b >= 3.5)       { *out_kind = RHYTHM_WHOLE; }
    else if (b >= 2.5)  { *out_kind = RHYTHM_HALF; *out_dotted = true; }
    else if (b >= 1.75) { *out_kind = RHYTHM_HALF; }
    else if (b >= 1.25) { *out_kind = RHYTHM_QUARTER; *out_dotted = true; }
    else if (b >= 0.85) { *out_kind = RHYTHM_QUARTER; }
    else if (b >= 0.62) { *out_kind = RHYTHM_EIGHTH; *out_dotted = true; }
    else if (b >= 0.37) { *out_kind = RHYTHM_EIGHTH; }
    else                { *out_kind = RHYTHM_SIXTEENTH; }
}

static void gui_draw_oval(SDL_Renderer *r, int cx, int cy, int rx, int ry, bool filled, Color col) {
    set_col(r, col);
    if (filled) {
        for (int dy = -ry; dy <= ry; dy++) {
            float yf = (float)dy / (float)(ry > 0 ? ry : 1);
            int dx = (int)(rx * sqrtf(fmaxf(0.0f, 1.0f - yf * yf)));
            SDL_RenderDrawLine(r, cx - dx, cy + dy, cx + dx, cy + dy);
        }
    } else {
        int px0 = cx + rx, py0 = cy;
        for (int a = 1; a <= 16; a++) {
            double ang = (double)a * (2.0 * M_PI / 16.0);
            int px1 = cx + (int)round(cos(ang) * rx);
            int py1 = cy + (int)round(sin(ang) * ry);
            SDL_RenderDrawLine(r, px0, py0, px1, py1);
            SDL_RenderDrawLine(r, px0, py0 + 1, px1, py1 + 1);
            px0 = px1; py0 = py1;
        }
    }
}

static void gui_draw_accidental(SDL_Renderer *r, int x, int cy, int acc, int step_px, Color col) {
    set_col(r, col);
    int h = step_px + 2;
    if (h < 4) h = 4;
    if (acc > 0) {
        /* Sharp '#' */
        SDL_RenderDrawLine(r, x - 2, cy - h, x - 2, cy + h);
        SDL_RenderDrawLine(r, x + 2, cy - h - 1, x + 2, cy + h - 1);
        SDL_RenderDrawLine(r, x - 5, cy - 2, x + 5, cy - 3);
        SDL_RenderDrawLine(r, x - 5, cy + 2, x + 5, cy + 1);
    } else if (acc < 0) {
        /* Flat 'b' */
        SDL_RenderDrawLine(r, x - 2, cy - h - 3, x - 2, cy + 3);
        SDL_RenderDrawLine(r, x - 2, cy - 1, x + 2, cy - 1);
        SDL_RenderDrawLine(r, x + 2, cy - 1, x + 3, cy + 1);
        SDL_RenderDrawLine(r, x + 3, cy + 1, x - 2, cy + 3);
    }
}

static void gui_draw_clefs_and_sig(SDL_Renderer *r, int ax, int y_f5, int y_g2, int step_px, Color ink) {
    int cx = ax + 20;
    set_col(r, ink);
    /* Left grand staff brace / double barline */
    SDL_RenderDrawLine(r, ax + 6, y_f5, ax + 6, y_g2);
    SDL_RenderDrawLine(r, ax + 8, y_f5, ax + 8, y_g2);

    /* Treble Clef (centered on G4 = y_f5 + 6 * step_px) */
    int yg4 = y_f5 + 6 * step_px;
    int ls = step_px * 2;
    SDL_RenderDrawLine(r, cx, y_f5 - step_px, cx, y_f5 + 9 * step_px);
    SDL_RenderDrawLine(r, cx, y_f5 - step_px, cx + 5, y_f5 + step_px);
    SDL_RenderDrawLine(r, cx + 5, y_f5 + step_px, cx - 5, yg4 - 2);
    SDL_RenderDrawLine(r, cx - 5, yg4 - 2, cx - 5, yg4 + ls);
    SDL_RenderDrawLine(r, cx - 5, yg4 + ls, cx + 5, yg4 + ls);
    SDL_RenderDrawLine(r, cx + 5, yg4 + ls, cx + 5, yg4 - 1);
    SDL_RenderDrawLine(r, cx + 5, yg4 - 1, cx, yg4 - 1);

    /* Bass Clef (centered on F3 = y_g2 - 6 * step_px) */
    int yf3 = y_g2 - 6 * step_px;
    SDL_RenderDrawLine(r, cx - 4, yf3 - step_px, cx + 3, yf3 - ls);
    SDL_RenderDrawLine(r, cx + 3, yf3 - ls, cx + 5, yf3);
    SDL_RenderDrawLine(r, cx + 5, yf3, cx - 4, yf3 + 3 * step_px);
    fill_rect(r, cx - 5, yf3 - 2, 4, 4, ink);
    fill_rect(r, cx + 8, yf3 - step_px - 1, 3, 3, ink);
    fill_rect(r, cx + 8, yf3 + step_px - 1, 3, 3, ink);

    /* 4/4 Time Signature on both staves */
    int tx = ax + 38;
    draw_text(r, tx, y_f5 + step_px, "4", ink, 1);
    draw_text(r, tx, y_f5 + 5 * step_px, "4", ink, 1);
    draw_text(r, tx, yf3 - 2 * step_px, "4", ink, 1);
    draw_text(r, tx, yf3 + 2 * step_px, "4", ink, 1);
}

static int sheet_step_to_y(int step, bool treble, int mid_c_y, int step_px) {
    /* Treble shifts up by 1.5*step_px and Bass shifts down by 1.5*step_px for clean C4 gap */
    int c4_gap = (step_px * 3) / 2;
    if (treble) return mid_c_y - c4_gap - (step - 28) * step_px;
    return mid_c_y + c4_gap + (28 - step) * step_px;
}

static void gui_draw_sheet_view(SDL_Renderer *r, const GuiState *gui, int ax, int ay, int aw, int ah,
                                double cur_t, double total_t, double win) {
    const Color C_PAPER  = {242, 238, 224, 255};
    const Color C_INK    = { 24,  28,  42, 255};
    const Color C_STAFF  = {120, 122, 132, 255};
    const Color C_SUBBAR = {205, 200, 184, 255};

    fill_rect(r, ax, ay, aw, ah, C_PAPER);

    int step_px = ah / 30;
    if (step_px < 3) step_px = 3;
    if (step_px > 7) step_px = 7;

    int mid_c_y = ay + ah / 2;
    int y_f5 = sheet_step_to_y(38, true,  mid_c_y, step_px);
    int y_g2 = sheet_step_to_y(18, false, mid_c_y, step_px);

    const int clef_w = 56;
    const int gx = ax + clef_w;
    const int gw = aw - clef_w - 8;
    if (gw < 24) return;

    /* Draw Treble (30,32,34,36,38) & Bass (18,20,22,24,26) 5-line staves */
    set_col(r, C_STAFF);
    for (int st = 30; st <= 38; st += 2) {
        int y = sheet_step_to_y(st, true, mid_c_y, step_px);
        SDL_RenderDrawLine(r, ax + 6, y, ax + aw - 8, y);
    }
    for (int st = 18; st <= 26; st += 2) {
        int y = sheet_step_to_y(st, false, mid_c_y, step_px);
        SDL_RenderDrawLine(r, ax + 6, y, ax + aw - 8, y);
    }
    gui_draw_clefs_and_sig(r, ax, y_f5, y_g2, step_px, C_INK);

    double bpm = gui->score_bpm > 20.0 ? gui->score_bpm : 120.0;
    double beat_sec = 60.0 / bpm;
    double t0 = cur_t - win * 0.25;
    double t1 = t0 + win;

    /* Measure barlines & beat grid */
    int b0 = (int)floor(t0 / beat_sec);
    int b1 = (int)ceil(t1 / beat_sec);
    for (int b = b0; b <= b1; b++) {
        if (b < 0) continue;
        double bt_sec = (double)b * beat_sec;
        if (total_t > 0.0 && bt_sec > total_t + 0.01) continue;
        int x = gx + (int)((bt_sec - t0) / win * gw);
        if (x < gx || x >= gx + gw) continue;

        if ((b % 4) == 0) {
            set_col(r, C_INK);
            SDL_RenderDrawLine(r, x, y_f5, x, y_g2);
            char mlbl[12];
            snprintf(mlbl, sizeof(mlbl), "m%d", (b / 4) + 1);
            draw_text(r, x + 3, y_f5 - 12, mlbl, C_INK, 1);

            /* Empty measure rest symbol if no notes overlap this measure */
            double m_end = bt_sec + 4.0 * beat_sec;
            bool has_note = false;
            for (int i = 0; i < gui->score_count; i++) {
                if (gui->score_notes[i].end_sec > bt_sec && gui->score_notes[i].start_sec < m_end) {
                    has_note = true;
                    break;
                }
            }
            if (!has_note) {
                int rx = gx + (int)(((bt_sec + 2.0 * beat_sec) - t0) / win * gw);
                if (rx > gx + 4 && rx < gx + gw - 8) {
                    fill_rect(r, rx - 5, sheet_step_to_y(36, true, mid_c_y, step_px), 10, 4, C_INK);
                }
            }
        } else {
            set_col(r, C_SUBBAR);
            SDL_RenderDrawLine(r, x, y_f5, x, sheet_step_to_y(30, true, mid_c_y, step_px));
            SDL_RenderDrawLine(r, x, sheet_step_to_y(26, false, mid_c_y, step_px), x, y_g2);
        }
    }

    /* Double barline at song end */
    if (total_t > 0.0 && total_t >= t0 && total_t <= t1) {
        int ex = gx + (int)((total_t - t0) / win * gw);
        if (ex >= gx && ex < gx + gw) {
            set_col(r, C_INK);
            SDL_RenderDrawLine(r, ex - 3, y_f5, ex - 3, y_g2);
            SDL_RenderDrawLine(r, ex,     y_f5, ex,     y_g2);
            SDL_RenderDrawLine(r, ex + 1, y_f5, ex + 1, y_g2);
        }
    }

    /* Render notes with stems, flags, dots, sharps/flats, and ledger lines */
    int rx_head = step_px + 1;
    if (rx_head < 4) rx_head = 4;
    if (rx_head > 6) rx_head = 6;
    int ry_head = step_px - 1;
    if (ry_head < 3) ry_head = 3;
    int stem_h = step_px * 6;
    if (stem_h < 18) stem_h = 18;

    for (int i = 0; i < gui->score_count; i++) {
        const ScoreNote *sn = &gui->score_notes[i];
        if (sn->start_sec < t0 || sn->start_sec > t1) continue;

        int nx = gx + (int)((sn->start_sec - t0) / win * gw);
        if (nx < gx + 4 || nx >= gx + gw - 4) continue;

        int dstep = 28, acc = 0;
        score_midi_to_diatonic(sn->midi, &dstep, &acc);
        bool treble = (sn->midi >= 60);
        int ny = sheet_step_to_y(dstep, treble, mid_c_y, step_px);

        RhythmKind rk;
        bool dotted = false;
        double dur_b = (sn->end_sec - sn->start_sec) / beat_sec;
        score_quantize_rhythm(dur_b, &rk, &dotted);

        Color ncol = C_INK;

        /* Ledger lines */
        set_col(r, C_INK);
        if (treble) {
            for (int st = 28; st >= dstep; st -= 2) {
                int ly = sheet_step_to_y(st, true, mid_c_y, step_px);
                SDL_RenderDrawLine(r, nx - rx_head - 3, ly, nx + rx_head + 3, ly);
            }
            for (int st = 40; st <= dstep; st += 2) {
                int ly = sheet_step_to_y(st, true, mid_c_y, step_px);
                SDL_RenderDrawLine(r, nx - rx_head - 3, ly, nx + rx_head + 3, ly);
            }
        } else {
            for (int st = 28; st <= dstep; st += 2) {
                int ly = sheet_step_to_y(st, false, mid_c_y, step_px);
                SDL_RenderDrawLine(r, nx - rx_head - 3, ly, nx + rx_head + 3, ly);
            }
            for (int st = 16; st >= dstep; st -= 2) {
                int ly = sheet_step_to_y(st, false, mid_c_y, step_px);
                SDL_RenderDrawLine(r, nx - rx_head - 3, ly, nx + rx_head + 3, ly);
            }
        }

        /* Sharp or Flat accidental */
        if (acc != 0) {
            gui_draw_accidental(r, nx - rx_head - 7, ny, acc, step_px, ncol);
        }

        /* Notehead: open (unfilled) for Whole/Half, solid black for Quarter/Eighth/Sixteenth */
        bool open_head = (rk == RHYTHM_WHOLE || rk == RHYTHM_HALF);
        gui_draw_oval(r, nx, ny, rx_head, ry_head, !open_head, ncol);

        /* Stem & Flags */
        if (rk != RHYTHM_WHOLE) {
            bool stem_up = treble ? (dstep < 34) : (dstep < 22);
            int sx = stem_up ? (nx + rx_head) : (nx - rx_head);
            int sy0 = ny;
            int sy1 = stem_up ? (ny - stem_h) : (ny + stem_h);
            set_col(r, ncol);
            SDL_RenderDrawLine(r, sx, sy0, sx, sy1);
            if (rk == RHYTHM_EIGHTH || rk == RHYTHM_SIXTEENTH) {
                int dir = stem_up ? 1 : -1;
                SDL_RenderDrawLine(r, sx, sy1, sx + 6, sy1 + 5 * dir);
                SDL_RenderDrawLine(r, sx, sy1 + dir, sx + 6, sy1 + 6 * dir);
                if (rk == RHYTHM_SIXTEENTH) {
                    SDL_RenderDrawLine(r, sx, sy1 + 5 * dir, sx + 6, sy1 + 10 * dir);
                    SDL_RenderDrawLine(r, sx, sy1 + 6 * dir, sx + 6, sy1 + 11 * dir);
                }
            }
        }

        /* Augmentation dot */
        if (dotted) {
            fill_rect(r, nx + rx_head + 3, ny - 1, 3, 3, ncol);
        }
    }

    /* Playhead cursor */
    int px_play = gx + (int)((cur_t - t0) / win * gw);
    if (px_play >= gx && px_play <= gx + gw) {
        set_col(r, (Color){200, 35, 65, 255});
        SDL_RenderDrawLine(r, px_play, ay + 2, px_play, ay + ah - 2);
        SDL_RenderDrawLine(r, px_play + 1, ay + 2, px_play + 1, ay + ah - 2);
    }
}

static void gui_draw_score_view(SDL_Renderer *r, const GuiState *gui, int px, int py, int pw, int ph, double cur_t, double total_t) {
    fill_rect(r, px, py, pw, ph, C_PANEL);
    draw_rect(r, px, py, pw, ph, C_GREEN);

    double win = gui->score_window_sec > 0.0 ? gui->score_window_sec : 8.0;
    char hdr[128];
    snprintf(hdr, sizeof(hdr), "%s  [Notes: %d | Voices: %d | %.0f BPM]",
             gui->score_sheet_mode ? "SHEET MUSIC (GRAND STAFF 4/4)" : "SCORE TIMELINE (PIANO ROLL)",
             gui->score_count, gui->score_voices,
             gui->score_bpm > 20.0 ? gui->score_bpm : 120.0);
    draw_text(r, px + 8, py + 8, hdr, C_GREEN, 1);

    /* Mode toggle [ROLL] [SHEET] + Zoom controls in header */
    int hy = py + 4;
    int rx_roll = px + pw - 278;
    int rx_sheet = px + pw - 228;
    fill_rect(r, rx_roll, hy, 46, 18, !gui->score_sheet_mode ? (Color){36, 62, 102, 255} : C_BG);
    draw_rect(r, rx_roll, hy, 46, 18, !gui->score_sheet_mode ? C_CYAN : C_BORDER);
    draw_text(r, rx_roll + 7, hy + 5, "ROLL", !gui->score_sheet_mode ? C_CYAN : C_DIM, 1);

    fill_rect(r, rx_sheet, hy, 52, 18, gui->score_sheet_mode ? (Color){24, 88, 52, 255} : C_BG);
    draw_rect(r, rx_sheet, hy, 52, 18, gui->score_sheet_mode ? C_GREEN : C_BORDER);
    draw_text(r, rx_sheet + 6, hy + 5, "SHEET", gui->score_sheet_mode ? C_GREEN : C_DIM, 1);

    int zx_m = px + pw - 168;
    int zx_lbl = px + pw - 132;
    int zx_p = px + pw - 36;
    fill_rect(r, zx_m, hy, 26, 18, C_ACCENT); draw_rect(r, zx_m, hy, 26, 18, C_BORDER);
    draw_text(r, zx_m + 9, hy + 5, "-", C_TEXT, 1);
    char zbuf[20];
    snprintf(zbuf, sizeof(zbuf), "ZOOM %2.0fs", win);
    draw_text(r, zx_lbl, hy + 5, zbuf, C_AMBER, 1);
    fill_rect(r, zx_p, hy, 26, 18, C_ACCENT); draw_rect(r, zx_p, hy, 26, 18, C_BORDER);
    draw_text(r, zx_p + 9, hy + 5, "+", C_TEXT, 1);

    const int ax = px + 6, ay = py + 26, aw = pw - 12, ah = ph - 32;
    fill_rect(r, ax, ay, aw, ah, C_BG);

    if (gui->score_count <= 0) {
        draw_text(r, ax + 24, ay + 24, "No gated note events captured in current script.", C_DIM, 1);
        return;
    }

    if (gui->score_sheet_mode) {
        gui_draw_sheet_view(r, gui, ax, ay, aw, ah, cur_t, total_t, win);
        return;
    }

    static const char *const nnames[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};

    /* Piano-Roll / Staff Score View */
    const int gx = px + 58, gw = pw - 64;
        const int midi_min = 30, midi_max = 96; /* F#1 .. C7 */
        const int span = midi_max - midi_min + 1;

        /* Horizontal octave & staff lines */
        for (int m = midi_min; m <= midi_max; m++) {
            int y = ay + ah - 1 - ((m - midi_min) * (ah - 8)) / span - 4;
            int pc = m % 12;
            if (pc == 0) { /* C lines */
                set_col(r, (Color){44, 54, 90, 255});
                SDL_RenderDrawLine(r, gx, y, gx + gw, y);
                char olbl[8];
                snprintf(olbl, sizeof(olbl), "C%d", (m / 12) - 1);
                draw_text(r, ax + 8, y - 4, olbl, C_CYAN, 1);
            } else if (m == 64 || m == 67 || m == 71 || m == 74 || m == 77) {
                /* Faint treble staff lines (E4 G4 B4 D5 F5) */
                set_col(r, (Color){32, 38, 66, 255});
                SDL_RenderDrawLine(r, gx, y, gx + gw, y);
            }
        }

        double t0 = cur_t - win * 0.25;
        double t1 = t0 + win;

        /* Beat/second vertical grid lines */
        int s0 = (int)floor(t0);
        int s1 = (int)ceil(t1);
        for (int sec = s0; sec <= s1; sec++) {
            if (sec < 0 || (total_t > 0.0 && sec > total_t)) continue;
            int x = gx + (int)(((double)sec - t0) / win * gw);
            if (x >= gx && x < gx + gw) {
                set_col(r, (Color){34, 42, 72, 255});
                SDL_RenderDrawLine(r, x, ay, x, ay + ah);
                char tlbl[16];
                snprintf(tlbl, sizeof(tlbl), "%ds", sec);
                draw_text(r, x + 2, ay + 4, tlbl, C_DIM, 1);
            }
        }

        int note_h = (ah - 8) / span;
        if (note_h < 4) note_h = 4;

        for (int i = 0; i < gui->score_count; i++) {
            const ScoreNote *sn = &gui->score_notes[i];
            if (sn->end_sec < t0 || sn->start_sec > t1) continue;
            int m = sn->midi;
            if (m < midi_min) m = midi_min;
            if (m > midi_max) m = midi_max;

            double cs = sn->start_sec < t0 ? t0 : sn->start_sec;
            double ce = sn->end_sec > t1 ? t1 : sn->end_sec;
            int x0 = gx + (int)((cs - t0) / win * gw);
            int x1 = gx + (int)((ce - t0) / win * gw);
            int nw = x1 - x0;
            if (nw < 3) nw = 3;
            int y = ay + ah - 1 - ((m - midi_min) * (ah - 8)) / span - note_h / 2 - 4;
            bool active = (cur_t >= sn->start_sec && cur_t <= sn->end_sec);
            Color col = score_note_color(sn, gui->score_voices, active);
            fill_rect(r, x0, y, nw, note_h, col);
            if (nw >= 28 && note_h >= 8) {
                char nstr[8];
                snprintf(nstr, sizeof(nstr), "%s%d", nnames[sn->midi % 12], (sn->midi / 12) - 1);
                draw_text(r, x0 + 2, y, nstr, C_BG, 1);
            }
        }

        /* Playhead line */
        int px_play = gx + (int)((cur_t - t0) / win * gw);
        if (px_play >= gx && px_play <= gx + gw) {
            set_col(r, (Color){255, 255, 255, 255});
            SDL_RenderDrawLine(r, px_play, ay, px_play, ay + ah);
            SDL_RenderDrawLine(r, px_play + 1, ay, px_play + 1, ay + ah);
        }
}

static void gui_draw_wave_icon(SDL_Renderer *r, int x, int y, uint8_t ctrl, Color col) {
    set_col(r, col);
    if (ctrl & SID_CTRL_NOISE) {
        SDL_RenderDrawLine(r, x,      y + 6, x + 3,  y + 1);
        SDL_RenderDrawLine(r, x + 3,  y + 1, x + 6,  y + 9);
        SDL_RenderDrawLine(r, x + 6,  y + 9, x + 9,  y + 2);
        SDL_RenderDrawLine(r, x + 9,  y + 2, x + 12, y + 7);
    } else if (ctrl & SID_CTRL_PULSE) {
        SDL_RenderDrawLine(r, x,      y + 8, x + 3,  y + 8);
        SDL_RenderDrawLine(r, x + 3,  y + 8, x + 3,  y + 1);
        SDL_RenderDrawLine(r, x + 3,  y + 1, x + 9,  y + 1);
        SDL_RenderDrawLine(r, x + 9,  y + 1, x + 9,  y + 8);
        SDL_RenderDrawLine(r, x + 9,  y + 8, x + 12, y + 8);
    } else if (ctrl & SID_CTRL_SAW) {
        SDL_RenderDrawLine(r, x,      y + 8, x + 10, y + 1);
        SDL_RenderDrawLine(r, x + 10, y + 1, x + 10, y + 8);
        SDL_RenderDrawLine(r, x + 10, y + 8, x + 12, y + 7);
    } else if (ctrl & SID_CTRL_TRI) {
        SDL_RenderDrawLine(r, x,      y + 8, x + 6,  y + 1);
        SDL_RenderDrawLine(r, x + 6,  y + 1, x + 12, y + 8);
    } else {
        SDL_RenderDrawLine(r, x + 2,  y + 5, x + 10, y + 5);
    }
}

static int gui_find_score_note_at(const GuiState *gui, int px, int py, int pw, int ph, double cur_t, int mx, int my) {
    if (gui->score_count <= 0) return -1;
    const int ax = px + 6, ay = py + 26, aw = pw - 12, ah = ph - 32;
    const int gx = px + 58, gw = pw - 64;
    if (!pt_in(mx, my, gx, ay, gw, ah)) return -1;

    double win = gui->score_window_sec > 0.0 ? gui->score_window_sec : 8.0;
    double t0 = cur_t - win * 0.25;
    double t1 = t0 + win;

    if (gui->score_sheet_mode) {
        int step_px = ah / 30;
        if (step_px < 3) step_px = 3;
        if (step_px > 7) step_px = 7;
        int mid_c_y = ay + ah / 2;
        int sgx = ax + 56, sgw = aw - 64;
        if (sgw < 24) return -1;
        int rx_head = step_px + 1;
        if (rx_head < 4) rx_head = 4;
        if (rx_head > 6) rx_head = 6;
        int ry_head = step_px - 1;
        if (ry_head < 3) ry_head = 3;
        for (int i = gui->score_count - 1; i >= 0; i--) {
            const ScoreNote *sn = &gui->score_notes[i];
            if (sn->start_sec < t0 || sn->start_sec > t1) continue;
            int nx = sgx + (int)((sn->start_sec - t0) / win * sgw);
            int dstep = 28, acc = 0;
            score_midi_to_diatonic(sn->midi, &dstep, &acc);
            int ny = sheet_step_to_y(dstep, sn->midi >= 60, mid_c_y, step_px);
            if (pt_in(mx, my, nx - rx_head - 4, ny - ry_head - 4, (rx_head + 4) * 2, (ry_head + 4) * 2)) {
                return i;
            }
        }
        return -1;
    }

    const int midi_min = 30, midi_max = 96;
    const int span = midi_max - midi_min + 1;
    int note_h = (ah - 8) / span;
    if (note_h < 4) note_h = 4;

    for (int i = gui->score_count - 1; i >= 0; i--) {
        const ScoreNote *sn = &gui->score_notes[i];
        if (sn->end_sec < t0 || sn->start_sec > t1) continue;
        int m = sn->midi;
        if (m < midi_min) m = midi_min;
        if (m > midi_max) m = midi_max;
        double cs = sn->start_sec < t0 ? t0 : sn->start_sec;
        double ce = sn->end_sec > t1 ? t1 : sn->end_sec;
        int x0 = gx + (int)((cs - t0) / win * gw);
        int x1 = gx + (int)((ce - t0) / win * gw);
        int nw = x1 - x0;
        if (nw < 3) nw = 3;
        int y = ay + ah - 1 - ((m - midi_min) * (ah - 8)) / span - note_h / 2 - 4;
        if (pt_in(mx, my, x0, y - 3, nw + 2, note_h + 6)) {
            return i;
        }
    }
    return -1;
}

static bool gui_delete_jam_note(GuiState *gui, CliContext *cli, int score_idx) {
    if (score_idx < 0 || score_idx >= gui->score_count) return false;
    const ScoreNote *sn = &gui->score_notes[score_idx];
    double bpm = gui->score_bpm > 20.0 ? gui->score_bpm : (gui->seq_bpm > 20 ? (double)gui->seq_bpm : 120.0);
    double target_beat = sn->start_sec * (bpm / 60.0);

    int best_t = -1, best_on = -1;
    double best_diff = 0.25;
    for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) {
        const JamTrack *tr = &gui->jam_tracks[t];
        if (!tr->used || tr->muted) continue;
        for (int e = 0; e < tr->event_count; e++) {
            const JamEvent *je = &tr->events[e];
            if (!je->gate_on) continue;
            if (!je->is_drum && je->midi_note != sn->midi) continue;
            double diff = fabs(je->beat - target_beat);
            bool prefer = (t == gui->jam_arm_track && fabs(diff - best_diff) < 0.01);
            if (diff < best_diff || prefer) {
                best_diff = diff;
                best_t = t;
                best_on = e;
            }
        }
    }
    if (best_t < 0 || best_on < 0) return false;

    JamTrack *tr = &gui->jam_tracks[best_t];
    uint8_t note = tr->events[best_on].midi_note;
    bool is_drum = tr->events[best_on].is_drum;
    int voice = tr->events[best_on].voice;
    int best_off = -1;
    for (int e = best_on + 1; e < tr->event_count; e++) {
        if (!tr->events[e].gate_on &&
            ((is_drum && tr->events[e].is_drum && tr->events[e].voice == voice) ||
             (!is_drum && !tr->events[e].is_drum && tr->events[e].midi_note == note))) {
            best_off = e;
            break;
        }
    }

    if (best_off > best_on) {
        for (int e = best_off; e + 1 < tr->event_count; e++) tr->events[e] = tr->events[e + 1];
        tr->event_count--;
    }
    for (int e = best_on; e + 1 < tr->event_count; e++) tr->events[e] = tr->events[e + 1];
    tr->event_count--;

    static const char *const nnames[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
    gui_bake_jam_tracks(gui, cli);
    snprintf(gui->status_msg, sizeof(gui->status_msg),
             "Deleted %s%d at beat %.2f from Track %d.",
             nnames[note % 12], (note / 12) - 1, target_beat, best_t + 1);
    return true;
}

static int gui_find_hovered_score_voice(const GuiState *gui, int px, int py, int pw, int ph, double cur_t) {
    int mx = 0, my = 0;
    SDL_GetMouseState(&mx, &my);
    int idx = gui_find_score_note_at(gui, px, py, pw, ph, cur_t, mx, my);
    return (idx >= 0) ? (int)gui->score_notes[idx].voice : -1;
}

static void gui_draw_visual_voices(SDL_Renderer *r, int px, int py, int pw, int ph, const SoundRack *snap, int total_v, int hover_voice) {
    fill_rect(r, px, py, pw, ph, C_PANEL);
    draw_rect(r, px, py, pw, ph, C_BORDER);
    if (total_v < 1) return;
    for (int gv = 0; gv < total_v; gv++) {
        int bx, by, cw, ch;
        gui_visual_voice_rect(px, py, pw, ph, total_v, gv, &bx, &by, &cw, &ch);
        bool on = rack_get_voice_gate(snap, gv);
        bool muted = rack_is_voice_muted(snap, gv);
        bool hovered = (gv == hover_voice);
        double hz = rack_get_voice_freq_hz(snap, gv);
        char nbuf[16];
        sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));

        Color vc_bright = voice_color(gv, total_v, 0.82f, 0.95f);
        Color vc_dim_bg = voice_color(gv, total_v, 0.70f, 0.16f);
        Color vc_lit_bg = voice_color(gv, total_v, 0.75f, 0.34f);
        Color vc_dim_bd = voice_color(gv, total_v, 0.65f, 0.42f);

        fill_rect(r, bx, by, cw, ch, muted ? (Color){38, 24, 30, 255} : (on ? vc_lit_bg : vc_dim_bg));
        draw_rect(r, bx, by, cw, ch, hovered ? (Color){255, 255, 255, 255} : (muted ? C_AMBER : (on ? vc_bright : vc_dim_bd)));

        uint8_t ctrl = 0;
        int c_idx = 0, lv = 0;
        if (rack_map_voice(snap, gv, &c_idx, &lv) && snap->chips[c_idx].type == CHIP_SID) {
            ctrl = snap->chips[c_idx].sid.regs[lv * 7 + 4];
        } else {
            ctrl = SID_CTRL_SAW;
        }
        Color icol = muted ? C_DIM : (on ? vc_bright : vc_dim_bd);
        gui_draw_wave_icon(r, bx + 5, by + (ch - 10) / 2, ctrl, icol);

        int tw = (int)strlen(nbuf) * 8;
        int tx = bx + 20 + ((cw - 40) - tw) / 2;
        if (tx < bx + 19) tx = bx + 19;
        draw_text(r, tx, by + (ch - 8) / 2, nbuf, muted ? C_DIM : (on ? vc_bright : vc_dim_bd), 1);

        int mx_b = bx + cw - 19, my_b = by + (ch - 14) / 2;
        fill_rect(r, mx_b, my_b, 15, 14, muted ? (Color){145, 40, 50, 255} : C_PANEL);
        draw_rect(r, mx_b, my_b, 15, 14, muted ? C_AMBER : C_BORDER);
        draw_text(r, mx_b + 4, my_b + 3, "M", muted ? C_TEXT : C_DIM, 1);
    }
}

/* Unused for now: preserved prettier 3-voice card display for future use */
static void __attribute__((unused))
gui_draw_three_voice_cards(SDL_Renderer *r, const GuiState *gui,
                           const SoundRack *snap, int total_v, bool stereo) {
    /* 4. Three Voice Cards (for active voice_bank) */
    for (int slot = 0; slot < 3; slot++) {
        int gv = gui->voice_bank * 3 + slot;
        int vx = 16 + slot * 340;
        int vy = 228;
        fill_rect(r, vx, vy, 328, 160, C_PANEL);

        int c_idx = 0, lv = 0;
        if (gv >= total_v || !rack_map_voice(snap, gv, &c_idx, &lv)) {
            draw_rect(r, vx, vy, 328, 160, C_BORDER);
            draw_text(r, vx + 12, vy + 10, "(UNUSED SLOT)", C_DIM, 1);
            continue;
        }

        const ChipSlot *cs = &snap->chips[c_idx];
        bool selected = (gui->active_voice == gv);
        draw_rect(r, vx, vy, 328, 160, selected ? C_CYAN : C_BORDER);

        char hdr[48], nbuf[16];
        double hz = rack_get_voice_freq_hz(snap, gv);
        sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));
        snprintf(hdr, sizeof(hdr), "V%d [%s:%s] %s",
                 gv + 1, chip_type_name(cs->type), chip_route_name(cs->route),
                 selected ? "[KBD]" : "");
        draw_text(r, vx + 12, vy + 10, hdr, selected ? C_CYAN : C_TEXT, 1);

        bool muted = rack_is_voice_muted(snap, gv);
        fill_rect(r, vx + 256, vy + 6, 62, 20, muted ? (Color){145, 40, 50, 255} : C_BG);
        draw_rect(r, vx + 256, vy + 6, 62, 20, muted ? C_AMBER : C_BORDER);
        draw_text(r, vx + 266, vy + 12, muted ? "MUTED" : "MUTE", muted ? C_TEXT : C_DIM, 1);

        char freq_str[32];
        snprintf(freq_str, sizeof(freq_str), "%-3s %6.1f Hz", nbuf, hz);
        draw_text(r, vx + 12, vy + 30, freq_str, C_AMBER, 1);

        bool gate_on = rack_get_voice_gate(snap, gv);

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
}

void gui_render(GuiState *gui, CliContext *cli) {
    gui_poll_editor(gui);
    gui_poll_midi_and_jam(gui, cli);
    gui_sync_analysis_listings(gui, cli);

    SoundRack snap;
    bool doc_loaded = false, doc_running = false, has_sid = false;
    double doc_elapsed = 0.0, doc_total = 0.0;
    int doc_blocks = 0;
    char doc_name[128] = {0}, sid_author[33] = {0}, sid_rel[33] = {0};

    SDL_LockMutex(cli->lock);
    instr_audition_tick(&gui->instr_audition, cli->rack, SDL_GetTicks());
    snap = *cli->rack;
    doc_loaded = cli->script->loaded;
    doc_running = cli->script->running;
    has_sid = (cli->script->sid_raw != NULL && cli->script->sid_raw_len > 0);
    doc_elapsed = cli->script->elapsed_sec;
    doc_total = cli->script->total_sec > 0.0 ? cli->script->total_sec : script_total_duration_sec(cli->script);
    doc_blocks = cli->script->num_blocks;
    snprintf(sid_author, sizeof(sid_author), "%s", cli->script->sid_author);
    snprintf(sid_rel, sizeof(sid_rel), "%s", cli->script->sid_released);
    snprintf(doc_name, sizeof(doc_name), "%s",
             cli->script->title[0] ? cli->script->title :
             (cli->script->filename[0] ? cli->script->filename : "(Live / No Document)"));
    SDL_UnlockMutex(cli->lock);

    SDL_GetWindowSize(gui->window, &gui->win_w, &gui->win_h);
    GuiLayout L = gui_compute_layout(gui->win_w, gui->win_h);

    SDL_Renderer *r = gui->renderer;
    set_col(r, C_BG);
    SDL_RenderClear(r);

    bool stereo = snap.stereo;
    uint8_t vol = snap.master_vol;
    int total_v = rack_total_voices(&snap);

    /* 1. Top Header Bar */
    fill_rect(r, L.top_bar.x, L.top_bar.y, L.top_bar.w, L.top_bar.h, C_PANEL);
    draw_rect(r, 0, L.top_bar.h, L.w, 1, C_BORDER);
    draw_text(r, 16, 12, "RETRO SOUND LAB", C_CYAN, 1);

    /* 1. Load... button */
    fill_rect(r, L.btn_load.x, L.btn_load.y, L.btn_load.w, L.btn_load.h, C_ACCENT);
    draw_rect(r, L.btn_load.x, L.btn_load.y, L.btn_load.w, L.btn_load.h, C_BORDER);
    draw_text(r, L.btn_load.x + 10, L.btn_load.y + 8, "LOAD...", C_TEXT, 1);

    /* 2. Save... button */
    fill_rect(r, L.btn_save.x, L.btn_save.y, L.btn_save.w, L.btn_save.h, C_ACCENT);
    draw_rect(r, L.btn_save.x, L.btn_save.y, L.btn_save.w, L.btn_save.h, C_BORDER);
    draw_text(r, L.btn_save.x + 10, L.btn_save.y + 8, "SAVE...", C_TEXT, 1);

    /* 3. Play / Pause button */
    fill_rect(r, L.btn_play.x, L.btn_play.y, L.btn_play.w, L.btn_play.h, doc_running ? (Color){120, 35, 95, 255} : (Color){24, 95, 55, 255});
    draw_rect(r, L.btn_play.x, L.btn_play.y, L.btn_play.w, L.btn_play.h, doc_running ? C_MAGENTA : C_GREEN);
    draw_text(r, L.btn_play.x + 14, L.btn_play.y + 8, doc_running ? "PAUSE" : "PLAY", C_TEXT, 1);

    /* 4. Mode Switcher: PLAYER / RACK / ANALYSIS / CONSOLE / CREATE / INSTR */
    const char *mnames[6] = {"PLAYER", "RACK", "ANALYSIS", "CONSOLE", "CREATE", "INSTR"};
    const GuiMode mvals[6] = {GUI_MODE_VISUAL, GUI_MODE_RACK, GUI_MODE_ANALYSIS, GUI_MODE_CONSOLE, GUI_MODE_CREATE, GUI_MODE_INSTR};
    for (int m = 0; m < 6; m++) {
        bool act = (gui->mode == mvals[m]);
        Color mc = (m == 0) ? C_MAGENTA : ((m == 1) ? C_GREEN : ((m == 2) ? C_AMBER : ((m == 3) ? C_CYAN : ((m == 4) ? C_GREEN : C_CYAN))));
        UiRect mb = L.mode_btns[m];
        fill_rect(r, mb.x, mb.y, mb.w, mb.h, act ? (Color){36, 62, 102, 255} : C_BG);
        draw_rect(r, mb.x, mb.y, mb.w, mb.h, act ? mc : C_BORDER);
        int tx = mb.x + (mb.w - (int)strlen(mnames[m]) * 8) / 2;
        draw_text(r, tx, 15, mnames[m], act ? mc : C_DIM, 1);
        if (act) {
            fill_rect(r, tx, 25, (int)strlen(mnames[m]) * 8, 2, mc);
        }
    }

    /* Volume */
    char vbuf[24];
    snprintf(vbuf, sizeof(vbuf), "VOL:%2d", vol);
    draw_text(r, L.vol_lbl.x, L.vol_lbl.y, vbuf, C_TEXT, 1);
    fill_rect(r, L.btn_vol_minus.x, L.btn_vol_minus.y, L.btn_vol_minus.w, L.btn_vol_minus.h, C_ACCENT);
    draw_rect(r, L.btn_vol_minus.x, L.btn_vol_minus.y, L.btn_vol_minus.w, L.btn_vol_minus.h, C_BORDER);
    draw_text(r, L.btn_vol_minus.x + 8, L.btn_vol_minus.y + 8, "-", C_TEXT, 1);
    fill_rect(r, L.btn_vol_plus.x, L.btn_vol_plus.y, L.btn_vol_plus.w, L.btn_vol_plus.h, C_ACCENT);
    draw_rect(r, L.btn_vol_plus.x, L.btn_vol_plus.y, L.btn_vol_plus.w, L.btn_vol_plus.h, C_BORDER);
    draw_text(r, L.btn_vol_plus.x + 8, L.btn_vol_plus.y + 8, "+", C_TEXT, 1);

    /* 1b. Document & Time Scrubber Bar */
    fill_rect(r, L.scrub_bar.x, L.scrub_bar.y, L.scrub_bar.w, L.scrub_bar.h, C_PANEL);
    draw_rect(r, L.scrub_bar.x, L.scrub_bar.y, L.scrub_bar.w, L.scrub_bar.h, C_BORDER);
    char dbuf[48];
    if (doc_loaded) {
        snprintf(dbuf, sizeof(dbuf), "DOC: %.26s (%d)", doc_name, doc_blocks);
    } else {
        snprintf(dbuf, sizeof(dbuf), "DOC: (Live / No Document)");
    }
    draw_text(r, L.scrub_bar.x + 8, L.scrub_bar.y + 9, dbuf, doc_loaded ? C_TEXT : C_DIM, 1);

    /* Scrubber track */
    const int scx = L.scrub_track.x, scy = L.scrub_track.y, scw = L.scrub_track.w, sch = L.scrub_track.h;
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
    draw_text(r, L.time_lbl.x, L.time_lbl.y, tbuf, doc_loaded ? C_AMBER : C_DIM, 1);

    if (gui->mode == GUI_MODE_VISUAL) {
        /* Visual Player: Half-width Oscilloscope + Mini Note Boxes + Full-width Spectrum + Score Timeline */
        gui->hover_voice = gui_find_hovered_score_voice(gui, L.vis_score.x, L.vis_score.y, L.vis_score.w, L.vis_score.h, doc_elapsed);
        gui_draw_oscilloscope(r, L.top_left.x, L.top_left.y, L.top_left.w, L.top_left.h, &snap, stereo,
                              gui->hover_voice >= 0 ? gui->hover_voice : gui->scope_voice);
        gui_draw_visual_voices(r, L.top_right.x, L.top_right.y, L.top_right.w, L.top_right.h, &snap, total_v, gui->hover_voice);
        gui_draw_spectrum(r, gui, L.vis_spec.x, L.vis_spec.y, L.vis_spec.w, L.vis_spec.h, &snap);
        gui_draw_score_view(r, gui, L.vis_score.x, L.vis_score.y, L.vis_score.w, L.vis_score.h, doc_elapsed, doc_total);
    } else if (gui->mode == GUI_MODE_CONSOLE) {
        /* Dedicated Full-Screen CMD Console */
        fill_rect(r, L.workspace.x, L.workspace.y, L.workspace.w, L.workspace.h, C_PANEL);
        draw_rect(r, L.workspace.x, L.workspace.y, L.workspace.w, L.workspace.h, gui->cmd_focused ? C_CYAN : C_BORDER);
        draw_text(r, L.workspace.x + 8, L.workspace.y + 10, "CMD CONSOLE  [Type commands or inline RSLAB Script statements, press Enter]", C_CYAN, 1);

        fill_rect(r, L.console_log.x, L.console_log.y, L.console_log.w, L.console_log.h, C_BG);
        draw_rect(r, L.console_log.x, L.console_log.y, L.console_log.w, L.console_log.h, C_BORDER);
        int max_rows = L.console_log.h / 18;
        if (max_rows < 1) max_rows = 1;
        if (max_rows > 32) max_rows = 32;
        int start_i = gui->cmd_log_count > max_rows ? gui->cmd_log_count - max_rows : 0;
        for (int i = start_i; i < gui->cmd_log_count; i++) {
            Color lc = (gui->cmd_log[i][0] == '>') ? C_CYAN : C_TEXT;
            draw_text(r, L.console_log.x + 8, L.console_log.y + 8 + (i - start_i) * 18, gui->cmd_log[i], lc, 1);
        }

        fill_rect(r, L.console_input.x, L.console_input.y, L.console_input.w, L.console_input.h, C_BG);
        draw_rect(r, L.console_input.x, L.console_input.y, L.console_input.w, L.console_input.h, gui->cmd_focused ? C_CYAN : C_BORDER);
        char cmd_disp[220];
        snprintf(cmd_disp, sizeof(cmd_disp), "CMD> %s%s", gui->cmd_input, gui->cmd_focused ? "_" : "");
        draw_text(r, L.console_input.x + 8, L.console_input.y + 9, cmd_disp, gui->cmd_focused ? C_TEXT : C_DIM, 1);
    } else if (gui->mode == GUI_MODE_INSTR) {
        gui_render_instr_tab(r, gui, &L);
    } else if (gui->mode == GUI_MODE_RACK) {
        int view_chip = gui->live_chip;
        if (view_chip < 0) view_chip = 0;
        if (view_chip >= snap.num_chips) view_chip = snap.num_chips - 1;

        /* Top-Left: Sound Rack & Hardware Controls (16, 76, 488, 142) */
        fill_rect(r, 16, 76, 488, 142, C_PANEL);
        draw_rect(r, 16, 76, 488, 142, C_BORDER);
        draw_text(r, 28, 84, "SOUND RACK & HARDWARE PRESETS", C_GREEN, 1);

        char cfg_lbl[40];
        snprintf(cfg_lbl, sizeof(cfg_lbl), "CHIP: %dx %s (%dCH)",
                 snap.num_chips, chip_type_name(snap.chips[0].type), total_v);
        fill_rect(r, 28, 108, 186, 24, C_ACCENT);
        draw_rect(r, 28, 108, 186, 24, C_CYAN);
        draw_text(r, 38, 116, cfg_lbl, C_TEXT, 1);

        fill_rect(r, 222, 108, 134, 24, stereo ? (Color){24, 95, 55, 255} : (Color){105, 75, 20, 255});
        draw_rect(r, 222, 108, 134, 24, stereo ? C_GREEN : C_AMBER);
        draw_text(r, 240, 116, stereo ? "STEREO: ON" : "STEREO: OFF", C_TEXT, 1);

        fill_rect(r, 364, 108, 124, 24, C_ACCENT);
        draw_rect(r, 364, 108, 124, 24, C_BORDER);
        draw_text(r, 382, 116, "RESET RACK", C_TEXT, 1);

        for (int c = 0; c < RACK_MAX_CHIPS; c++) {
            bool present = (c < snap.num_chips);
            bool sel = (c == view_chip);
            int sx_c = 28 + c * 58;
            fill_rect(r, sx_c, 152, 52, 24, sel ? (Color){36, 62, 102, 255} : (present ? C_BG : (Color){18, 20, 34, 255}));
            draw_rect(r, sx_c, 152, 52, 24, sel ? C_CYAN : (present ? C_BORDER : (Color){36, 40, 62, 255}));
            char cl[8];
            snprintf(cl, sizeof(cl), "C%d", c);
            draw_text(r, sx_c + 18, 160, cl, sel ? C_CYAN : (present ? C_TEXT : C_DIM), 1);
        }
        char rsum[64];
        snprintf(rsum, sizeof(rsum), "Sample Rate: %.0f Hz   |   Click C0..C%d to inspect chip",
                 snap.sample_rate > 0 ? snap.sample_rate : 44100.0, snap.num_chips - 1);
        draw_text(r, 28, 192, rsum, C_DIM, 1);

        /* Top-Right: Selected Chip Filter & Routing (520, 76, 504, 142) */
        fill_rect(r, 520, 76, 504, 142, C_PANEL);
        draw_rect(r, 520, 76, 504, 142, C_BORDER);
        char fhdr[64];
        snprintf(fhdr, sizeof(fhdr), "CHIP %d FILTER & ROUTING (%s:%s)",
                 view_chip, chip_type_name(snap.chips[view_chip].type), chip_route_name(snap.chips[view_chip].route));
        draw_text(r, 536, 84, fhdr, C_AMBER, 1);

        if (snap.chips[view_chip].type == CHIP_SID) {
            const SidChip *csid = &snap.chips[view_chip].sid;
            uint16_t fc = ((uint16_t)csid->regs[0x16] << 3) | (csid->regs[0x15] & 0x07);
            uint8_t res = (csid->regs[0x17] >> 4) & 0x0F;
            uint8_t route = csid->regs[0x17] & 0x07;
            uint8_t fmode = csid->regs[0x18];

            const char *fnames[3] = {"LP", "BP", "HP"};
            const uint8_t fbits[3] = {SID_FILT_LP, SID_FILT_BP, SID_FILT_HP};
            for (int i = 0; i < 3; i++) {
                bool on = (fmode & fbits[i]) != 0;
                fill_rect(r, 536 + i * 44, 112, 38, 20, on ? (Color){40, 110, 80, 255} : C_BG);
                draw_rect(r, 536 + i * 44, 112, 38, 20, on ? C_GREEN : C_BORDER);
                draw_text(r, 546 + i * 44, 118, fnames[i], on ? C_TEXT : C_DIM, 1);
            }
            draw_text(r, 668, 118, "->", C_DIM, 1);
            for (int i = 0; i < 3; i++) {
                bool on = (route & (1 << i)) != 0;
                char lbl[4];
                snprintf(lbl, sizeof(lbl), "V%d", i + 1);
                fill_rect(r, 688 + i * 38, 112, 32, 20, on ? (Color){40, 90, 130, 255} : C_BG);
                draw_rect(r, 688 + i * 38, 112, 32, 20, on ? C_CYAN : C_BORDER);
                draw_text(r, 696 + i * 38, 118, lbl, on ? C_TEXT : C_DIM, 1);
            }

            fill_rect(r, 536, 152, 270, 18, C_BG);
            fill_rect(r, 536, 152, (fc * 270) / 2047, 18, C_AMBER);
            draw_rect(r, 536, 152, 270, 18, C_BORDER);
            char cbuf[32];
            snprintf(cbuf, sizeof(cbuf), "CUTOFF $%03X (%u)", fc, fc);
            draw_text(r, 536, 178, cbuf, C_TEXT, 1);

            fill_rect(r, 822, 152, 182, 18, C_BG);
            fill_rect(r, 822, 152, (res * 182) / 15, 18, C_CYAN);
            draw_rect(r, 822, 152, 182, 18, C_BORDER);
            char rbuf[24];
            snprintf(rbuf, sizeof(rbuf), "RES %u/15", res);
            draw_text(r, 822, 178, rbuf, C_TEXT, 1);
        } else {
            draw_text(r, 536, 126, "YM2612 / YM2608 FM+SSG chip active (no SID filter).", C_DIM, 1);
        }

        /* Up to 4 Live Per-Chip Register Map panels (4th slot cycles undisplayed chips) */
        int shown_count = (snap.num_chips < 4) ? snap.num_chips : 4;
        int slot3_chip = (snap.num_chips > 4 && view_chip >= 3) ? view_chip : 3;

        for (int k = 0; k < shown_count; k++) {
            int c = (k < 3) ? k : slot3_chip;
            int py = 224 + k * 136;
            bool is_sel = (c == view_chip);
            fill_rect(r, 16, py, 1008, 132, C_PANEL);
            draw_rect(r, 16, py, 1008, 132, is_sel ? C_CYAN : C_BORDER);

            if (snap.chips[c].type == CHIP_SID) {
                uint16_t base = (uint16_t)(0xD400 + c * 0x20);
                char rtitle[112];
                snprintf(rtitle, sizeof(rtitle),
                         "LIVE SID+ REGISTER MAP (Chip %d: %s)  [$%04X-$%04X]%s",
                         c, chip_route_name(snap.chips[c].route), base, base + 0x20,
                         (k == 0) ? "  [Click any cell for details]" : "");
                draw_text(r, 24, py + 6, rtitle, is_sel ? C_CYAN : C_DIM, 1);
                uint8_t live_regs[SID_NUM_REGS];
                for (int i = 0; i < SID_NUM_REGS; i++) {
                    live_regs[i] = sid_peek(&snap.chips[c].sid, (uint16_t)(SID_BASE_ADDR + i));
                }
                gui_draw_sid_reg_map(r, 24, py + 24, live_regs);
            } else {
                const YmChip *ym = &snap.chips[c].ym;
                char rtitle[96];
                snprintf(rtitle, sizeof(rtitle), "LIVE %s FM/SSG CHANNEL MAP (Chip %d: %s)",
                         chip_type_name(snap.chips[c].type), c,
                         chip_route_name(snap.chips[c].route));
                draw_text(r, 24, py + 6, rtitle, is_sel ? C_CYAN : C_DIM, 1);
                int nv = ym_voice_count(ym);
                for (int ch = 0; ch < nv; ch++) {
                    int col = ch % 3, row = ch / 3;
                    int rx = 24 + col * 332, ry = py + 24 + row * 32;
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

            if (k == 3 && snap.num_chips > 4) {
                char clbl[24];
                snprintf(clbl, sizeof(clbl), "CHIP %d/%d", slot3_chip + 1, snap.num_chips);
                fill_rect(r, 896, py + 4, 22, 16, C_ACCENT); draw_rect(r, 896, py + 4, 22, 16, C_BORDER);
                draw_text(r, 903, py + 8, "<", C_TEXT, 1);
                draw_text(r, 924, py + 8, clbl, C_AMBER, 1);
                fill_rect(r, 996, py + 4, 22, 16, C_ACCENT); draw_rect(r, 996, py + 4, 22, 16, C_BORDER);
                draw_text(r, 1003, py + 8, ">", C_TEXT, 1);
            }
        }
    } else {
    /* 2. Top-Left Panel (Mode-Specific: Analysis / Instrument Selector) */
    fill_rect(r, L.top_left.x, L.top_left.y, L.top_left.w, L.top_left.h, C_PANEL);
    draw_rect(r, L.top_left.x, L.top_left.y, L.top_left.w, L.top_left.h, C_BORDER);

    if (gui->mode == GUI_MODE_ANALYSIS) {
        draw_text(r, 28, 84, "ANALYSIS IO", C_AMBER, 1);
        char psum[96] = "6502: (No .sid loaded)";
        if (gui->dis_listing.count > 2) {
            for (int k = 0; k < gui->dis_listing.count && k < 6; k++) {
                if (strncmp(gui->dis_listing.lines[k], "; Profile:", 10) == 0) {
                    snprintf(psum, sizeof(psum), "%.58s", gui->dis_listing.lines[k] + 2);
                    break;
                }
            }
        }
        draw_text(r, 28, 100, psum, C_TEXT, 1);

        /* Mode / Window / Re-import controls */
        fill_rect(r, 28, 124, 108, 22, C_ACCENT); draw_rect(r, 28, 124, 108, 22, C_CYAN);
        draw_text(r, 36, 131, gui->analysis_sample_frames ? "MODE: FRAME" : "MODE: CYCLE", C_TEXT, 1);

        char wlbl[24];
        snprintf(wlbl, sizeof(wlbl), "WIN: %d", gui->analysis_window);
        fill_rect(r, 144, 124, 86, 22, C_ACCENT); draw_rect(r, 144, 124, 86, 22, C_BORDER);
        draw_text(r, 154, 131, wlbl, C_TEXT, 1);

        fill_rect(r, 238, 124, 90, 22, (Color){24, 95, 55, 255}); draw_rect(r, 238, 124, 90, 22, C_GREEN);
        draw_text(r, 246, 131, "RE-IMPORT", C_TEXT, 1);

        bool has_hdr = false, has_warn = false;
        SDL_LockMutex(cli->lock);
        has_hdr = (cli->script->sid_header_report != NULL);
        has_warn = (cli->script->sid_warning[0] != '\0');
        SDL_UnlockMutex(cli->lock);
        if (has_warn) {
            fill_rect(r, 336, 124, 68, 22, (Color){155, 50, 28, 255});
            draw_rect(r, 336, 124, 68, 22, C_AMBER);
            draw_text(r, 350, 131, "WARN!", C_AMBER, 1);
        } else {
            fill_rect(r, 336, 124, 68, 22, has_hdr ? C_ACCENT : C_BG);
            draw_rect(r, 336, 124, 68, 22, has_hdr ? C_CYAN : C_BORDER);
            draw_text(r, 357, 131, "HDR", has_hdr ? C_CYAN : C_DIM, 1);
        }

        /* View switcher: RSLAB Script (.rslab) vs. 6502 Assembly vs. Score */
        int av = gui->analysis_view;
        fill_rect(r, 28, 156, 146, 22, av == 0 ? (Color){36, 62, 102, 255} : C_BG);
        draw_rect(r, 28, 156, 146, 22, av == 0 ? C_CYAN : C_BORDER);
        draw_text(r, 41, 163, "RSLAB SCRIPT", av == 0 ? C_CYAN : C_DIM, 1);
        if (av == 0) fill_rect(r, 41, 173, 12 * 8, 2, C_CYAN);

        fill_rect(r, 182, 156, 134, 22, av == 1 ? (Color){36, 62, 102, 255} : C_BG);
        draw_rect(r, 182, 156, 134, 22, av == 1 ? C_AMBER : C_BORDER);
        draw_text(r, 196, 163, "6502 ASSEMBLY", av == 1 ? C_AMBER : C_DIM, 1);
        if (av == 1) fill_rect(r, 196, 173, 13 * 8, 2, C_AMBER);

        fill_rect(r, 324, 156, 148, 22, av == 2 ? (Color){36, 62, 102, 255} : C_BG);
        draw_rect(r, 324, 156, 148, 22, av == 2 ? C_GREEN : C_BORDER);
        draw_text(r, 338, 163, "SCORE TIMELINE", av == 2 ? C_GREEN : C_DIM, 1);
        if (av == 2) fill_rect(r, 338, 173, 14 * 8, 2, C_GREEN);

        /* Bytecode footer summary if present */
        if (gui->scr_listing.count > 0) {
            const char *last = gui->scr_listing.lines[gui->scr_listing.count - 1];
            if (last && strstr(last, "Bytecode stats:")) {
                draw_text(r, 28, 192, last + 3, C_GREEN, 1);
            }
        }
    } else {
        /* GUI_MODE_CREATE: Instrument Selector */
        char ihdr[48];
        snprintf(ihdr, sizeof(ihdr), "SELECT INSTRUMENT (%d)", gui->instr_bank.count);
        draw_text(r, L.top_left.x + 8, L.top_left.y + 8, ihdr, C_GREEN, 1);

        int ex = L.top_left.x + L.top_left.w - 64;
        fill_rect(r, ex, L.top_left.y + 4, 56, 18, C_ACCENT);
        draw_rect(r, ex, L.top_left.y + 4, 56, 18, C_CYAN);
        draw_text(r, ex + 12, L.top_left.y + 9, "EDIT", C_CYAN, 1);

        int cols = (L.top_left.w >= 640) ? 3 : 2;
        int rows = 4;
        int pad = 8;
        int gx = L.top_left.x + pad;
        int gy = L.top_left.y + 26;
        int cw = (L.top_left.w - pad * (cols + 1)) / cols;
        int ch = 26;
        for (int i = 0; i < gui->instr_bank.count && i < cols * rows; i++) {
            const InstrumentDef *d = &gui->instr_bank.items[i];
            bool sel = (i == gui->jam_cur_instr);
            int r_idx = i / cols;
            int c_idx = i % cols;
            int bx = gx + c_idx * (cw + pad);
            int by = gy + r_idx * (ch + 4);
            fill_rect(r, bx, by, cw, ch, sel ? (Color){24, 78, 58, 255} : C_BG);
            draw_rect(r, bx, by, cw, ch, sel ? C_GREEN : C_BORDER);

            char lbl[32];
            int max_c = (cw - 44) / 8;
            if (max_c < 6) max_c = 6;
            if (max_c > 24) max_c = 24;
            snprintf(lbl, sizeof(lbl), "%.*s", max_c, d->id);
            draw_text(r, bx + 8, by + 9, lbl, sel ? C_GREEN : C_TEXT, 1);

            bool has_fm = false, has_sub = false;
            for (int u = 0; u < d->unit_count; u++) {
                if (!d->units[u].enabled) continue;
                if (d->units[u].kind == INSTR_UNIT_FM) has_fm = true;
                else has_sub = true;
            }
            const char *tag = (has_fm && has_sub) ? "MIX" : (has_fm ? "FM" : "SUB");
            Color tc = (has_fm && has_sub) ? C_CYAN : (has_fm ? C_AMBER : C_GREEN);
            draw_text(r, bx + cw - 30, by + 9, tag, tc, 1);
        }
    }

    /* 3. Top-Right Panel: Oscilloscope, 6502 Memory Map, or RSLAB Register Inspector */
    fill_rect(r, L.top_right.x, L.top_right.y, L.top_right.w, L.top_right.h, C_PANEL);
    draw_rect(r, L.top_right.x, L.top_right.y, L.top_right.w, L.top_right.h, C_BORDER);
    if (gui->mode == GUI_MODE_ANALYSIS && gui->analysis_view != 1) {
        if (!gui->inspect_valid) gui_eval_rslab_at_time(gui, cli, doc_elapsed);
        int rx0 = L.top_right.x + 8;
        int rx_end = L.top_right.x + L.top_right.w;
        draw_text(r, rx0, 84, "REGISTER INSPECTOR", C_CYAN, 1);

        char clbl[24];
        snprintf(clbl, sizeof(clbl), "CHIP %d/%d", gui->inspect_chip + 1, snap.num_chips);
        fill_rect(r, rx_end - 128, 80, 22, 16, C_ACCENT); draw_rect(r, rx_end - 128, 80, 22, 16, C_BORDER);
        draw_text(r, rx_end - 121, 84, "<", C_TEXT, 1);
        draw_text(r, rx_end - 100, 84, clbl, C_AMBER, 1);
        fill_rect(r, rx_end - 26, 80, 22, 16, C_ACCENT); draw_rect(r, rx_end - 26, 80, 22, 16, C_BORDER);
        draw_text(r, rx_end - 19, 84, ">", C_TEXT, 1);

        if (gui->inspect_valid && gui->inspect_chip_type == CHIP_SID) {
            const uint8_t *rg = gui->inspect_regs;
            for (int v = 0; v < 3; v++) {
                int b = v * 7;
                uint16_t freq = (uint16_t)(rg[b + 0] | ((uint16_t)rg[b + 1] << 8));
                uint16_t pw   = (uint16_t)(rg[b + 2] | ((uint16_t)(rg[b + 3] & 0x0F) << 8));
                char vline[80];
                snprintf(vline, sizeof(vline), "V%d: F=$%04X  PW=$%03X  CR=$%02X  AD=$%02X  SR=$%02X",
                         v + 1, freq, pw, rg[b + 4], rg[b + 5], rg[b + 6]);
                draw_text(r, rx0, 110 + v * 18, vline, (rg[b + 4] & 1) ? C_GREEN : C_TEXT, 1);
            }
            uint16_t fc = (uint16_t)(((uint16_t)rg[0x16] << 3) | (rg[0x15] & 0x07));
            uint8_t res = (rg[0x17] >> 4) & 0x0F;
            uint8_t rt  = rg[0x17] & 0x07;
            uint8_t md  = (rg[0x18] >> 4) & 0x07;
            uint8_t vol2 = rg[0x18] & 0x0F;
            char fline[80];
            snprintf(fline, sizeof(fline), "FLT: CUT=$%03X (%4u)  RES=%2u  MD=%X  RT=%X  VOL=%2u",
                     fc, fc, res, md, rt, vol2);
            draw_text(r, rx0, 168, fline, C_AMBER, 1);
        } else {
            draw_text(r, rx0, 124, "Non-SID chip or no script loaded.", C_DIM, 1);
        }
        char tline[80];
        snprintf(tline, sizeof(tline), "t = %.3fs / %.3fs   [Click scrubber or script line]",
                 gui->inspect_time_sec, doc_total);
        draw_text(r, rx0, 194, tline, C_DIM, 1);
    } else if (gui->mode == GUI_MODE_ANALYSIS && has_sid) {
        draw_text(r, L.top_right.x + 8, 82, "6502 MEMORY MAP (AMBER=EXEC  MAGENTA=DATA  DIM=UNUSED)", C_DIM, 1);
        SDL_LockMutex(cli->lock);
        const uint8_t *sr = cli->script->sid_raw;
        size_t slen = cli->script->sid_raw_len;
        const Cpu6502Stats *st = cli->script->sid_stats;
        uint16_t doff = (sr && slen >= 0x76) ? (uint16_t)((sr[0x06] << 8) | sr[0x07]) : 0;
        uint16_t laddr = (sr && slen >= 0x76) ? (uint16_t)((sr[0x08] << 8) | sr[0x09]) : 0;
        size_t plen = (slen > doff) ? (slen - doff) : 0;
        if (laddr == 0 && sr && plen >= 2) {
            laddr = (uint16_t)sr[doff] | ((uint16_t)sr[doff + 1] << 8);
            plen -= 2;
        }
        if ((size_t)laddr + plen > 65536) plen = 65536 - laddr;
        const int gx = L.top_right.x + 8, gy = 98, gw = L.top_right.w - 16, gh = 110;
        fill_rect(r, gx, gy, gw, gh, C_BG);
        if (st && plen > 0) {
            const int cols = 64, rows = 16, cells = cols * rows;
            int cw = gw / cols, ch = gh / rows;
            for (int c = 0; c < cells; c++) {
                size_t a0 = laddr + (c * plen) / cells;
                size_t a1 = laddr + ((c + 1) * plen) / cells;
                if (a1 <= a0) a1 = a0 + 1;
                bool has_ex = false, has_da = false;
                for (size_t a = a0; a < a1 && a < 65536; a++) {
                    if (st->exec_count[a] > 0) has_ex = true;
                    else if (st->read_count[a] > 0 || st->write_count[a] > 0) has_da = true;
                }
                Color cc = has_ex ? C_AMBER : (has_da ? C_MAGENTA : (Color){34, 38, 66, 255});
                fill_rect(r, gx + (c % cols) * cw, gy + (c / cols) * ch, cw - 1, ch - 1, cc);
            }
        }
        SDL_UnlockMutex(cli->lock);
    } else {
        gui_draw_oscilloscope(r, L.top_right.x, L.top_right.y, L.top_right.w, L.top_right.h, &snap, stereo, gui->scope_voice);
    }

    if (gui->mode == GUI_MODE_ANALYSIS) {
        if (gui->analysis_view == 2) {
            gui_draw_score_view(r, gui, L.ana_body.x, L.ana_body.y, L.ana_body.w, L.ana_body.h, doc_elapsed, doc_total);
        } else {
        /* Full-width Tabbed Code Viewer */
        const int ph = L.ana_body.h, row_h = 14, vis_rows = (ph - 32) / row_h;
        bool show_scr = (gui->analysis_view == 0);
        const DisasmListing *lst = show_scr ? &gui->scr_listing : &gui->dis_listing;
        int cur_scr = show_scr ? gui->scr_scroll : gui->dis_scroll;
        Color ac = show_scr ? C_CYAN : C_AMBER;

        fill_rect(r, L.ana_body.x, L.ana_body.y, L.ana_body.w, ph, C_PANEL);
        draw_rect(r, L.ana_body.x, L.ana_body.y, L.ana_body.w, ph, ac);
        char hdr[96];
        snprintf(hdr, sizeof(hdr), "%s  [%d/%d]  (Scroll: Mouse Wheel)",
                 show_scr ? "RSLAB SCRIPT (.rslab)" : "6502 DISASSEMBLY (2-PASS PROFILED)",
                 lst->count > 0 ? cur_scr + 1 : 0, lst->count);
        draw_text(r, L.ana_body.x + 8, L.ana_body.y + 8, hdr, ac, 1);
        if (show_scr) {
            fill_rect(r, L.ana_edit.x, L.ana_edit.y, L.ana_edit.w, L.ana_edit.h, C_ACCENT);
            draw_rect(r, L.ana_edit.x, L.ana_edit.y, L.ana_edit.w, L.ana_edit.h, C_CYAN);
            draw_text(r, L.ana_edit.x + 14, L.ana_edit.y + 5, "EDIT", C_TEXT, 1);
        }
        fill_rect(r, L.ana_body.x + 6, L.ana_body.y + 26, L.ana_body.w - 12, ph - 32, C_BG);
        for (int row = 0; row < vis_rows; row++) {
            int idx = cur_scr + row;
            if (idx >= lst->count) break;
            if (show_scr && idx == gui->scr_selected_line) {
                fill_rect(r, L.ana_body.x + 8, L.ana_body.y + 28 + row * row_h, L.ana_body.w - 16, row_h, (Color){38, 56, 92, 255});
            }
            const char *ln = lst->lines[idx];
            if (ln && ln[0]) gui_draw_code_line(r, L.ana_body.x + 12, L.ana_body.y + 30 + row * row_h, ln, show_scr);
        }
        }
    } else {
    if (gui->mode != GUI_MODE_CREATE) {
    if (total_v > 3) {
    /* 4. Dense Multi-Voice Grid (all voices visible at once) */
    for (int gv = 0; gv < total_v; gv++) {
        int vx, vy, vw, vh;
        gui_dense_voice_rect(total_v, gv, &vx, &vy, &vw, &vh);
        int c_idx = 0, lv = 0;
        if (!rack_map_voice(&snap, gv, &c_idx, &lv)) continue;
        const ChipSlot *cs = &snap.chips[c_idx];
        bool selected = (gui->active_voice == gv);
        bool gate_on = rack_get_voice_gate(&snap, gv);
        bool muted = rack_is_voice_muted(&snap, gv);

        fill_rect(r, vx, vy, vw, vh, gate_on ? (Color){26, 46, 52, 255} : C_PANEL);
        draw_rect(r, vx, vy, vw, vh, gate_on ? C_GREEN : (selected ? C_CYAN : C_BORDER));

        char nbuf[16];
        double hz = rack_get_voice_freq_hz(&snap, gv);
        sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));

        char top[32];
        snprintf(top, sizeof(top), "V%-2d %s", gv + 1, nbuf);
        draw_text(r, vx + 6, vy + 5, top, gate_on ? C_GREEN : (selected ? C_CYAN : C_TEXT), 1);

        fill_rect(r, vx + vw - 22, vy + 4, 18, 14, muted ? (Color){145, 40, 50, 255} : C_BG);
        draw_rect(r, vx + vw - 22, vy + 4, 18, 14, muted ? C_AMBER : C_BORDER);
        draw_text(r, vx + vw - 17, vy + 7, "M", muted ? C_TEXT : C_DIM, 1);

        char sub[32];
        if (cs->type == CHIP_SID) {
            uint8_t ctrl = cs->sid.regs[lv * 7 + 4];
            uint8_t pan = cs->sid.regs[30 + lv];
            const char *w = (ctrl & SID_CTRL_NOISE) ? "NOI" :
                            (ctrl & SID_CTRL_PULSE) ? "PLS" :
                            (ctrl & SID_CTRL_SAW)   ? "SAW" :
                            (ctrl & SID_CTRL_TRI)   ? "TRI" : "---";
            snprintf(sub, sizeof(sub), "%s P:%3u", w, pan);
        } else {
            snprintf(sub, sizeof(sub), "%s", chip_type_name(cs->type));
        }
        draw_text(r, vx + 6, vy + 21, sub, gate_on ? C_AMBER : C_DIM, 1);

        if (vh >= 52 && cs->type == CHIP_SID) {
            uint8_t ad = cs->sid.regs[lv * 7 + 5];
            uint8_t sr = cs->sid.regs[lv * 7 + 6];
            char env[24];
            snprintf(env, sizeof(env), "ADSR %X%X%X%X", (ad >> 4) & 0xF, ad & 0xF, (sr >> 4) & 0xF, sr & 0xF);
            draw_text(r, vx + 6, vy + 36, env, C_DIM, 1);
        }
    }
    } else {
        gui_draw_three_voice_cards(r, gui, &snap, total_v, stereo);
    }
    } /* end if != CREATE */

    /* 5 & 6: Multi-Track MIDI Jam Recorder + Tracks + Piano Roll (CREATE) */
    if (gui->mode == GUI_MODE_CREATE) {
        /* 5a. MIDI Jam Recorder Transport Bar */
        fill_rect(r, L.create_jam.x, L.create_jam.y, L.create_jam.w, L.create_jam.h, C_PANEL);
        draw_rect(r, L.create_jam.x, L.create_jam.y, L.create_jam.w, L.create_jam.h, gui->jam_state != JAM_IDLE ? C_MAGENTA : C_BORDER);
        int jx = L.create_jam.x + 8;
        int jy = L.create_jam.y;
        int rx = L.create_jam.x + L.create_jam.w;
        draw_text(r, jx, jy + 10, "MIDI JAM RECORDER", C_GREEN, 1);

        char mid_lbl[80];
        if (gui->midi.connected) {
            snprintf(mid_lbl, sizeof(mid_lbl), "MIDI: %.28s (%d)",
                     gui->midi.device_name, gui->midi.port_count);
        } else {
            snprintf(mid_lbl, sizeof(mid_lbl), "MIDI: (No USB controller)");
        }
        draw_text(r, jx + 160, jy + 10, mid_lbl, gui->midi.connected ? C_CYAN : C_DIM, 1);

        const InstrumentDef *cur_def = gui_get_bank_instr(gui, gui->jam_cur_instr);
        fill_rect(r, rx - 486, jy + 6, 232, 22, C_ACCENT);
        draw_rect(r, rx - 486, jy + 6, 232, 22, C_GREEN);
        char ilbl[48];
        snprintf(ilbl, sizeof(ilbl), "INSTR: %.14s [NEXT]", cur_def ? cur_def->id : "none");
        draw_text(r, rx - 478, jy + 13, ilbl, C_GREEN, 1);

        fill_rect(r, rx - 248, jy + 6, 54, 22, C_ACCENT);
        draw_rect(r, rx - 248, jy + 6, 54, 22, C_CYAN);
        draw_text(r, rx - 236, jy + 13, "EDIT", C_CYAN, 1);

        fill_rect(r, rx - 188, jy + 6, 180, 22, gui->jam_rec_pad_learn ? (Color){120, 75, 20, 255} : C_ACCENT);
        draw_rect(r, rx - 188, jy + 6, 180, 22, gui->jam_rec_pad_learn ? C_AMBER : C_CYAN);
        char pad_lbl[40];
        if (gui->jam_rec_pad_learn) {
            snprintf(pad_lbl, sizeof(pad_lbl), "TAP PAD TO BIND...");
        } else {
            snprintf(pad_lbl, sizeof(pad_lbl), "PAD CH%u #%u [LRN]",
                     (unsigned)(gui->jam_rec_pad_ch + 1), (unsigned)gui->jam_rec_pad_note);
        }
        draw_text(r, rx - 180, jy + 13, pad_lbl, gui->jam_rec_pad_learn ? C_AMBER : C_TEXT, 1);

        bool rec_active = (gui->jam_state != JAM_IDLE);
        fill_rect(r, jx, jy + 34, 96, 26, rec_active ? (Color){145, 32, 45, 255} : (Color){24, 95, 55, 255});
        draw_rect(r, jx, jy + 34, 96, 26, rec_active ? C_AMBER : C_GREEN);
        draw_text(r, jx + (rec_active ? 16 : 30), jy + 43, rec_active ? "STOP REC" : "REC", C_TEXT, 1);

        fill_rect(r, jx + 104, jy + 34, 118, 26, gui->jam_metronome ? (Color){36, 62, 102, 255} : C_BG);
        draw_rect(r, jx + 104, jy + 34, 118, 26, gui->jam_metronome ? C_CYAN : C_BORDER);
        draw_text(r, jx + 116, jy + 43, gui->jam_metronome ? "METRO: ON" : "METRO: OFF", gui->jam_metronome ? C_CYAN : C_DIM, 1);

        fill_rect(r, jx + 230, jy + 34, 126, 26, gui->jam_leadin ? (Color){36, 62, 102, 255} : C_BG);
        draw_rect(r, jx + 230, jy + 34, 126, 26, gui->jam_leadin ? C_AMBER : C_BORDER);
        draw_text(r, jx + 240, jy + 43, gui->jam_leadin ? "LEAD-IN: ON" : "LEAD-IN: OFF", gui->jam_leadin ? C_AMBER : C_DIM, 1);

        fill_rect(r, jx + 368, jy + 37, 22, 20, C_ACCENT); draw_rect(r, jx + 368, jy + 37, 22, 20, C_BORDER);
        draw_text(r, jx + 376, jy + 43, "-", C_TEXT, 1);
        char jbstr[16];
        snprintf(jbstr, sizeof(jbstr), "BPM:%3d", gui->seq_bpm);
        draw_text(r, jx + 396, jy + 43, jbstr, C_AMBER, 1);
        fill_rect(r, jx + 454, jy + 37, 22, 20, C_ACCENT); draw_rect(r, jx + 454, jy + 37, 22, 20, C_BORDER);
        draw_text(r, jx + 462, jy + 43, "+", C_TEXT, 1);

        char jstat[96];
        if (gui->jam_state == JAM_LEADIN) {
            int st = gui->jam_leadin_step;
            if (st <= 2) snprintf(jstat, sizeof(jstat), "COUNT-IN: HALF %d/2", st > 0 ? st : 1);
            else snprintf(jstat, sizeof(jstat), "COUNT-IN: QTR %d/4", st - 2);
            draw_text(r, jx + 492, jy + 43, jstat, C_AMBER, 1);
        } else if (gui->jam_state == JAM_RECORDING) {
            double bt = (double)(SDL_GetTicks() - gui->jam_start_ms) / (60000.0 / (gui->seq_bpm > 20 ? gui->seq_bpm : 120));
            snprintf(jstat, sizeof(jstat), "REC Beat %.1f | %d ev | %s -> T%d",
                     bt, gui->jam_event_count, gui->midi_last_note[0] ? gui->midi_last_note : "---",
                     gui->jam_arm_track >= 0 ? (gui->jam_arm_track + 1) : 1);
            draw_text(r, jx + 492, jy + 43, jstat, C_MAGENTA, 1);
        } else {
            snprintf(jstat, sizeof(jstat), "Last: %s | Next REC -> %s",
                     gui->midi_last_note[0] ? gui->midi_last_note : "---",
                     gui->jam_arm_track >= 0 ? "Armed Track" : "New Track");
            draw_text(r, jx + 492, jy + 43, jstat, C_TEXT, 1);
        }

        /* 5b. Multi-Track Studio Lanes */
        fill_rect(r, L.create_tracks.x, L.create_tracks.y, L.create_tracks.w, L.create_tracks.h, C_PANEL);
        draw_rect(r, L.create_tracks.x, L.create_tracks.y, L.create_tracks.w, L.create_tracks.h, C_CYAN);
        int tx = L.create_tracks.x + 8;
        int ty = L.create_tracks.y;
        int tw = L.create_tracks.w - 16;
        int used_n = 0;
        for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) if (gui->jam_tracks[t].used) used_n++;
        char tr_hdr[64];
        snprintf(tr_hdr, sizeof(tr_hdr), "MULTI-TRACK STUDIO (%d/%d TRACKS)", used_n, GUI_MAX_JAM_TRACKS);
        draw_text(r, tx, ty + 8, tr_hdr, C_CYAN, 1);

        int btn_del_x = L.create_tracks.x + L.create_tracks.w - 210;
        fill_rect(r, btn_del_x, ty + 4, 102, 20, gui->jam_del_note_mode ? (Color){145, 32, 45, 255} : C_ACCENT);
        draw_rect(r, btn_del_x, ty + 4, 102, 20, gui->jam_del_note_mode ? C_AMBER : C_BORDER);
        draw_text(r, btn_del_x + (gui->jam_del_note_mode ? 8 : 18), ty + 10,
                  gui->jam_del_note_mode ? "DEL NOTE:ON" : "DEL NOTE",
                  gui->jam_del_note_mode ? C_AMBER : C_TEXT, 1);

        int btn_clr_x = L.create_tracks.x + L.create_tracks.w - 100;
        fill_rect(r, btn_clr_x, ty + 4, 92, 20, C_ACCENT);
        draw_rect(r, btn_clr_x, ty + 4, 92, 20, C_AMBER);
        draw_text(r, btn_clr_x + 10, ty + 10, "CLEAR ALL", C_AMBER, 1);

        if (used_n == 0) {
            draw_text(r, tx + 8, ty + 76, "No tracks recorded yet. Pick INSTR above and press REC to record Track 1, then press REC again to overdub Track 2+!", C_DIM, 1);
        } else {
            for (int t = 0; t < GUI_MAX_JAM_TRACKS; t++) {
                int ry = ty + 28 + t * 26;
                if (ry + 24 > ty + L.create_tracks.h) break;
                const JamTrack *tr = &gui->jam_tracks[t];
                if (!tr->used) continue;
                bool armed = (gui->jam_arm_track == t);
                fill_rect(r, tx, ry, tw, 24, armed ? (Color){44, 24, 52, 255} : C_BG);
                draw_rect(r, tx, ry, tw, 24, armed ? C_MAGENTA : (tr->muted ? C_BORDER : C_CYAN));

                char tnum[8];
                snprintf(tnum, sizeof(tnum), "T%d", t + 1);
                draw_text(r, tx + 8, ry + 8, tnum, armed ? C_MAGENTA : C_CYAN, 1);

                fill_rect(r, tx + 44, ry + 1, 66, 22, armed ? (Color){120, 32, 62, 255} : C_ACCENT);
                draw_rect(r, tx + 44, ry + 1, 66, 22, armed ? C_MAGENTA : C_BORDER);
                draw_text(r, tx + 55, ry + 8, armed ? "ARMED" : "ARM", armed ? C_TEXT : C_DIM, 1);

                const InstrumentDef *tdef = gui_get_bank_instr(gui, tr->instr);
                fill_rect(r, tx + 118, ry + 1, 210, 22, C_PANEL);
                draw_rect(r, tx + 118, ry + 1, 210, 22, C_GREEN);
                char tinstr[40];
                snprintf(tinstr, sizeof(tinstr), "%.18s [>]", tdef ? tdef->id : "default");
                draw_text(r, tx + 126, ry + 8, tinstr, C_GREEN, 1);

                char evinfo[48];
                double last_b = tr->event_count > 0 ? tr->events[tr->event_count - 1].beat : 0.0;
                snprintf(evinfo, sizeof(evinfo), "%d ev | %.1f beats", tr->event_count, last_b);
                draw_text(r, tx + 340, ry + 8, evinfo, tr->muted ? C_DIM : C_TEXT, 1);

                int bx_r = tx + tw;
                fill_rect(r, bx_r - 94, ry + 1, 28, 22, tr->muted ? (Color){145, 40, 50, 255} : C_ACCENT);
                draw_rect(r, bx_r - 94, ry + 1, 28, 22, tr->muted ? C_AMBER : C_BORDER);
                draw_text(r, bx_r - 84, ry + 8, "M", tr->muted ? C_TEXT : C_DIM, 1);

                fill_rect(r, bx_r - 62, ry + 1, 28, 22, tr->solo ? (Color){36, 95, 62, 255} : C_ACCENT);
                draw_rect(r, bx_r - 62, ry + 1, 28, 22, tr->solo ? C_GREEN : C_BORDER);
                draw_text(r, bx_r - 52, ry + 8, "S", tr->solo ? C_GREEN : C_DIM, 1);

                fill_rect(r, bx_r - 30, ry + 1, 28, 22, (Color){115, 32, 42, 255});
                draw_rect(r, bx_r - 30, ry + 1, 28, 22, C_AMBER);
                draw_text(r, bx_r - 20, ry + 8, "X", C_TEXT, 1);
            }
        }

        /* 5b. Piano Roll Display */
        gui_draw_score_view(r, gui, L.create_roll.x, L.create_roll.y, L.create_roll.w, L.create_roll.h, doc_elapsed, doc_total);
    }
    } /* end !ANALYSIS */

    } /* end !VISUAL/!CONSOLE */

    draw_text(r, 16, L.status_y, gui->status_msg, C_AMBER, 1);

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
                 gui->pick_dir_mode ? "CHOOSE OUTPUT DIR" : "LOAD (*.rslab / *.sid / *.vgz)",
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

        draw_text(r, dx + 14, dy + 14, "SAVE FILE (FORMAT BY EXTENSION)", C_CYAN, 1);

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

        draw_text(r, dx + 18, dy + 138, "Extensions: .rslab (script), .sid (PSID v2), .wav (audio), .asm (6502)", C_DIM, 1);

        fill_rect(r, dx + dw - 196, dy + dh - 38, 88, 26, (Color){24, 95, 55, 255});
        draw_rect(r, dx + dw - 196, dy + dh - 38, 88, 26, C_GREEN);
        draw_text(r, dx + dw - 172, dy + dh - 29, "SAVE", C_TEXT, 1);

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

    /* 12. Modal SID+ Register Detail Popup */
    if (gui->reg_detail_open) {
        const int dx = 200, dy = 200, dw = 640, dh = 260;
        fill_rect(r, dx, dy, dw, dh, (Color){22, 24, 46, 255});
        draw_rect(r, dx, dy, dw, dh, C_CYAN);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);

        int c = gui->reg_detail_chip;
        if (c < 0) c = 0;
        if (c >= snap.num_chips) c = snap.num_chips - 1;
        int reg = gui->reg_detail_reg;
        if (reg < 0) reg = 0;
        if (reg >= SID_NUM_REGS) reg = SID_NUM_REGS - 1;

        static const char *reg_full[SID_NUM_REGS] = {
            "V1 FREQ_LO", "V1 FREQ_HI", "V1 PW_LO", "V1 PW_HI", "V1 CTRL", "V1 AD", "V1 SR",
            "V2 FREQ_LO", "V2 FREQ_HI", "V2 PW_LO", "V2 PW_HI", "V2 CTRL", "V2 AD", "V2 SR",
            "V3 FREQ_LO", "V3 FREQ_HI", "V3 PW_LO", "V3 PW_HI", "V3 CTRL", "V3 AD", "V3 SR",
            "FILTER FC_LO (bits 2-0)", "FILTER FC_HI (bits 10-3)",
            "FILTER RES (7-4) / ROUTE (2-0)", "FILTER MODE (6-4) / VOL (3-0)",
            "POT X (readback)", "POT Y (readback)",
            "OSC3 (readback)", "ENV3 (readback)",
            "V1 PAN (SID+)", "V2 PAN (SID+)", "V3 PAN (SID+)", "STEREO MODE (SID+)"
        };

        uint8_t val = (snap.chips[c].type == CHIP_SID)
            ? sid_peek(&snap.chips[c].sid, (uint16_t)(SID_BASE_ADDR + reg))
            : 0;
        uint16_t addr = (uint16_t)(((c == 0) ? 0xD400 : 0xD420) + reg);

        char title[96];
        snprintf(title, sizeof(title), "CHIP %d REGISTER $%04X (REG %02d) - %s",
                 c, addr, reg, reg_full[reg]);
        draw_text(r, dx + 14, dy + 14, title, C_CYAN, 1);

        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        fill_rect(r, dx + 16, dy + 48, dw - 32, dh - 96, C_BG);
        draw_rect(r, dx + 16, dy + 48, dw - 32, dh - 96, C_BORDER);

        char bin[12];
        for (int b = 0; b < 8; b++) bin[b] = (val & (1 << (7 - b))) ? '1' : '0';
        bin[8] = '\0';

        char val_line[80];
        snprintf(val_line, sizeof(val_line), "RAW VALUE: $%02X   DEC: %3u   BIN: %%%s", val, val, bin);
        draw_text(r, dx + 28, dy + 64, val_line, C_AMBER, 1);

        char det1[96] = "", det2[96] = "";
        if (snap.chips[c].type == CHIP_SID) {
            const SidChip *sid = &snap.chips[c].sid;
            if (reg < 21) {
                int v = reg / 7;
                int sub = reg % 7;
                int b = v * 7;
                if (sub == 0 || sub == 1) {
                    uint16_t fn = (uint16_t)(sid->regs[b] | ((uint16_t)sid->regs[b + 1] << 8));
                    double hz = rack_get_voice_freq_hz(&snap, c * 3 + v);
                    char nbuf[16];
                    sid_hz_to_note_name(hz, nbuf, sizeof(nbuf));
                    snprintf(det1, sizeof(det1), "Voice %d Frequency Word: $%04X (%u)", v + 1, fn, fn);
                    snprintf(det2, sizeof(det2), "Pitch: %.2f Hz (%s)", hz, nbuf);
                } else if (sub == 2 || sub == 3) {
                    uint16_t pw = (uint16_t)(sid->regs[b + 2] | (((uint16_t)(sid->regs[b + 3] & 0x0F)) << 8));
                    snprintf(det1, sizeof(det1), "Voice %d Pulse Width (12-bit): $%03X (%u / 4095)", v + 1, pw, pw);
                    snprintf(det2, sizeof(det2), "Duty Cycle: %.1f%%", (pw * 100.0) / 4095.0);
                } else if (sub == 4) {
                    snprintf(det1, sizeof(det1), "NOI:%d PLS:%d SAW:%d TRI:%d  TEST:%d",
                             (val >> 7) & 1, (val >> 6) & 1, (val >> 5) & 1, (val >> 4) & 1, (val >> 3) & 1);
                    snprintf(det2, sizeof(det2), "RING:%d SYNC:%d GATE:%d",
                             (val >> 2) & 1, (val >> 1) & 1, val & 1);
                } else if (sub == 5) {
                    snprintf(det1, sizeof(det1), "Voice %d Attack: %d   Decay: %d", v + 1, (val >> 4) & 0xF, val & 0xF);
                    snprintf(det2, sizeof(det2), "Current Envelope Level: %.2f", sid->voices[v].env_level);
                } else {
                    snprintf(det1, sizeof(det1), "Voice %d Sustain: %d   Release: %d", v + 1, (val >> 4) & 0xF, val & 0xF);
                    snprintf(det2, sizeof(det2), "Current Envelope Level: %.2f", sid->voices[v].env_level);
                }
            } else if (reg == 0x15 || reg == 0x16) {
                uint16_t fc = (uint16_t)(((uint16_t)sid->regs[0x16] << 3) | (sid->regs[0x15] & 0x07));
                snprintf(det1, sizeof(det1), "11-bit Filter Cutoff: $%03X (%u / 2047)", fc, fc);
                snprintf(det2, sizeof(det2), "FC_HI=$%02X (bits 10..3), FC_LO=$%02X (bits 2..0)", sid->regs[0x16], sid->regs[0x15] & 7);
            } else if (reg == 0x17) {
                snprintf(det1, sizeof(det1), "Resonance: %u/15   ExtIn:%d", (val >> 4) & 0xF, (val >> 3) & 1);
                snprintf(det2, sizeof(det2), "Filter Routing: V1:%d  V2:%d  V3:%d", val & 1, (val >> 1) & 1, (val >> 2) & 1);
            } else if (reg == 0x18) {
                snprintf(det1, sizeof(det1), "3OFF:%d  HP:%d  BP:%d  LP:%d",
                         (val >> 7) & 1, (val >> 6) & 1, (val >> 5) & 1, (val >> 4) & 1);
                snprintf(det2, sizeof(det2), "Master Volume: %u / 15", val & 0x0F);
            } else if (reg >= 0x1D && reg <= 0x1F) {
                int v = reg - 0x1D;
                snprintf(det1, sizeof(det1), "SID+ Voice %d Panning: %u (0=Left, 128=Center, 255=Right)", v + 1, val);
                snprintf(det2, sizeof(det2), "Position: %s", val < 96 ? "LEFT" : (val > 160 ? "RIGHT" : "CENTER"));
            } else if (reg == 0x20) {
                snprintf(det1, sizeof(det1), "SID+ Stereo Extension Mode: %s", val ? "STEREO ENABLED" : "MONO");
            } else {
                snprintf(det1, sizeof(det1), "Readback Register ($%02X = %u)", val, val);
            }
        }
        if (det1[0]) draw_text(r, dx + 28, dy + 98, det1, C_TEXT, 1);
        if (det2[0]) draw_text(r, dx + 28, dy + 122, det2, C_GREEN, 1);

        fill_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_BORDER);
        draw_text(r, dx + dw - 78, dy + dh - 28, "CLOSE", C_TEXT, 1);
    }

    /* 13. Modal Overwrite Confirmation Dialog */
    if (gui->confirm_overwrite_open) {
        const int dx = 220, dy = 240, dw = 600, dh = 160;
        fill_rect(r, dx, dy, dw, dh, (Color){28, 22, 42, 255});
        draw_rect(r, dx, dy, dw, dh, C_AMBER);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);
        draw_text(r, dx + 14, dy + 14, "CONFIRM OVERWRITE", C_AMBER, 1);

        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        char msg[128];
        const char *bn = strrchr(gui->confirm_overwrite_path, '/');
        snprintf(msg, sizeof(msg), "File already exists: %.44s", bn ? (bn + 1) : gui->confirm_overwrite_path);
        draw_text(r, dx + 20, dy + 56, msg, C_TEXT, 1);
        draw_text(r, dx + 20, dy + 78, "Overwrite existing file?", C_DIM, 1);

        fill_rect(r, dx + dw - 216, dy + dh - 38, 108, 26, (Color){140, 45, 45, 255});
        draw_rect(r, dx + dw - 216, dy + dh - 38, 108, 26, C_AMBER);
        draw_text(r, dx + dw - 198, dy + dh - 29, "OVERWRITE", C_TEXT, 1);

        fill_rect(r, dx + dw - 100, dy + dh - 38, 84, 26, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 38, 84, 26, C_BORDER);
        draw_text(r, dx + dw - 82, dy + dh - 29, "CANCEL", C_TEXT, 1);
    }

    /* 13b. Modal Reload-After-Edit Confirmation Dialog */
    if (gui->confirm_reload_open) {
        const int dx = 200, dy = 230, dw = 640, dh = 180;
        fill_rect(r, dx, dy, dw, dh, (Color){28, 22, 42, 255});
        draw_rect(r, dx, dy, dw, dh, C_AMBER);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);
        draw_text(r, dx + 14, dy + 14, "RELOAD EDITED RSLAB SCRIPT?", C_CYAN, 1);

        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        char msg[128];
        const char *bn = strrchr(gui->confirm_reload_path, '/');
        snprintf(msg, sizeof(msg), "Editor finished: %.48s", bn ? (bn + 1) : gui->confirm_reload_path);
        draw_text(r, dx + 20, dy + 52, msg, C_TEXT, 1);
        draw_text(r, dx + 20, dy + 76, "Reload edited .rslab and regenerate 6502 SID view?", C_TEXT, 1);
        draw_text(r, dx + 20, dy + 100, "NOTE: Replaces 6502 view with newly generated SID program.", C_AMBER, 1);

        fill_rect(r, dx + dw - 216, dy + dh - 38, 108, 26, (Color){24, 95, 55, 255});
        draw_rect(r, dx + dw - 216, dy + dh - 38, 108, 26, C_GREEN);
        draw_text(r, dx + dw - 186, dy + dh - 29, "RELOAD", C_TEXT, 1);

        fill_rect(r, dx + dw - 100, dy + dh - 38, 84, 26, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 38, 84, 26, C_BORDER);
        draw_text(r, dx + dw - 82, dy + dh - 29, "CANCEL", C_TEXT, 1);
    }

    /* 14. Modal SID Header & Malformed-Warning Dialog */
    if (gui->hdr_dialog_open) {
        const int dx = 140, dy = 80, dw = 760, dh = 580;
        char warn_copy[256] = {0};
        char *rep_copy = NULL;
        SDL_LockMutex(cli->lock);
        snprintf(warn_copy, sizeof(warn_copy), "%s", cli->script->sid_warning);
        if (cli->script->sid_header_report) {
            rep_copy = strdup(cli->script->sid_header_report);
        }
        SDL_UnlockMutex(cli->lock);

        fill_rect(r, dx, dy, dw, dh, (Color){22, 24, 46, 255});
        draw_rect(r, dx, dy, dw, dh, warn_copy[0] ? C_AMBER : C_CYAN);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);
        draw_text(r, dx + 14, dy + 14,
                  warn_copy[0] ? "SID HEADER & WARNINGS" : "SID HEADER INSPECTOR",
                  warn_copy[0] ? C_AMBER : C_CYAN, 1);

        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        /* Warning / Status banner */
        fill_rect(r, dx + 16, dy + 44, dw - 32, 46,
                  warn_copy[0] ? (Color){65, 25, 25, 255} : (Color){20, 55, 38, 255});
        draw_rect(r, dx + 16, dy + 44, dw - 32, 46, warn_copy[0] ? C_AMBER : C_GREEN);
        if (warn_copy[0]) {
            char w1[96], w2[96];
            snprintf(w1, sizeof(w1), "WARNING: %.78s", warn_copy);
            draw_text(r, dx + 26, dy + 52, w1, C_AMBER, 1);
            if (strlen(warn_copy) > 78) {
                snprintf(w2, sizeof(w2), "         %.78s", warn_copy + 78);
                draw_text(r, dx + 26, dy + 70, w2, C_AMBER, 1);
            }
        } else {
            draw_text(r, dx + 26, dy + 62, "OK: Valid PSID/RSID header (no warnings detected).", C_GREEN, 1);
        }

        /* Human-readable header lines */
        fill_rect(r, dx + 16, dy + 98, dw - 32, dh - 144, C_BG);
        draw_rect(r, dx + 16, dy + 98, dw - 32, dh - 144, C_BORDER);
        if (rep_copy) {
            const char *p = rep_copy;
            int ry = dy + 108;
            while (*p && ry < dy + dh - 56) {
                const char *nl = strchr(p, '\n');
                size_t len = nl ? (size_t)(nl - p) : strlen(p);
                char lbuf[128];
                if (len >= sizeof(lbuf)) len = sizeof(lbuf) - 1;
                memcpy(lbuf, p, len);
                lbuf[len] = '\0';
                if (lbuf[0]) {
                    Color lc = (lbuf[0] == ' ') ? C_TEXT : ((strncmp(lbuf, "Flags", 5) == 0) ? C_CYAN : C_AMBER);
                    draw_text(r, dx + 28, ry, lbuf, lc, 1);
                }
                ry += 16;
                if (!nl) break;
                p = nl + 1;
            }
            free(rep_copy);
        }

        fill_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_BORDER);
        draw_text(r, dx + dw - 78, dy + dh - 28, "CLOSE", C_TEXT, 1);
    }

    /* 15. Modal Register Inspector (SID+ Map) Dialog */
    if (gui->reg_dialog_open) {
        const int dx = 16, dy = 230, dw = 1008, dh = 200;
        fill_rect(r, dx, dy, dw, dh, (Color){22, 24, 46, 255});
        draw_rect(r, dx, dy, dw, dh, C_CYAN);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);

        char rhdr[96];
        snprintf(rhdr, sizeof(rhdr), "SID+ REGISTER MAP (Chip %d)  at t = %.3fs  [$D400-$D420]",
                 gui->inspect_chip, gui->inspect_time_sec);
        draw_text(r, dx + 14, dy + 14, rhdr, C_CYAN, 1);

        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        if (gui->inspect_valid && gui->inspect_chip_type == CHIP_SID) {
            gui_draw_sid_reg_map(r, dx + 8, dy + 50, gui->inspect_regs);
        } else {
            draw_text(r, dx + 24, dy + 72, "Non-SID chip or no script loaded.", C_DIM, 1);
        }

        fill_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 36, 84, 24, C_BORDER);
        draw_text(r, dx + dw - 78, dy + dh - 28, "CLOSE", C_TEXT, 1);
    }

    /* 16. Modal Voice Editor & Presets Dialog */
    if (gui->voice_dialog_open) {
        const int dx = 110, dy = 60, dw = 820, dh = 580;
        fill_rect(r, dx, dy, dw, dh, (Color){22, 24, 46, 255});
        draw_rect(r, dx, dy, dw, dh, C_GREEN);
        fill_rect(r, dx, dy, dw, 36, C_PANEL);
        draw_rect(r, dx, dy, dw, 36, C_BORDER);
        draw_text(r, dx + 14, dy + 14, "VOICE EDITOR & PRESETS", C_GREEN, 1);

        fill_rect(r, dx + dw - 34, dy + 8, 24, 22, C_ACCENT);
        draw_rect(r, dx + dw - 34, dy + 8, 24, 22, C_BORDER);
        draw_text(r, dx + dw - 26, dy + 15, "X", C_TEXT, 1);

        /* Voice selector & FROM SCRUBBER */
        fill_rect(r, dx + 16, dy + 48, 28, 22, C_ACCENT); draw_rect(r, dx + 16, dy + 48, 28, 22, C_BORDER);
        draw_text(r, dx + 26, dy + 55, "<", C_TEXT, 1);
        int tv = rack_total_voices(&snap);
        char vhdr[48];
        snprintf(vhdr, sizeof(vhdr), "VOICE v%d / %d", gui->ve_voice + 1, tv);
        draw_text(r, dx + 68, dy + 55, vhdr, C_CYAN, 1);
        fill_rect(r, dx + 250, dy + 48, 28, 22, C_ACCENT); draw_rect(r, dx + 250, dy + 48, 28, 22, C_BORDER);
        draw_text(r, dx + 260, dy + 55, ">", C_TEXT, 1);

        fill_rect(r, dx + 292, dy + 48, 128, 22, C_ACCENT); draw_rect(r, dx + 292, dy + 48, 128, 22, C_CYAN);
        draw_text(r, dx + 304, dy + 55, "FROM SCRUBBER", C_TEXT, 1);

        char tinfo[48];
        snprintf(tinfo, sizeof(tinfo), "Scrubber t = %.2fs", doc_elapsed);
        draw_text(r, dx + 436, dy + 55, tinfo, C_DIM, 1);

        /* Presets bar */
        const char *pnames[6] = {"LEAD", "BASS", "PAD", "PLUCK", "ORGAN", "PERC"};
        for (int p = 0; p < 6; p++) {
            fill_rect(r, dx + 16 + p * 130, dy + 88, 122, 24, C_ACCENT);
            draw_rect(r, dx + 16 + p * 130, dy + 88, 122, 24, C_BORDER);
            draw_text(r, dx + 48 + p * 130, dy + 96, pnames[p], C_TEXT, 1);
        }

        /* Note & Play controls */
        static const char *const nnames[12] = {"C","C#","D","D#","E","F","F#","G","G#","A","A#","B"};
        double nhz = 440.0 * pow(2.0, (double)(gui->ve_note_midi - 69) / 12.0);
        char nlbl[40];
        snprintf(nlbl, sizeof(nlbl), "%s%d (%.1fHz)", nnames[gui->ve_note_midi % 12], (gui->ve_note_midi / 12) - 1, nhz);

        fill_rect(r, dx + 16, dy + 132, 28, 24, C_ACCENT); draw_rect(r, dx + 16, dy + 132, 28, 24, C_BORDER);
        draw_text(r, dx + 26, dy + 140, "<", C_TEXT, 1);
        draw_text(r, dx + 52, dy + 140, nlbl, C_AMBER, 1);
        fill_rect(r, dx + 180, dy + 132, 28, 24, C_ACCENT); draw_rect(r, dx + 180, dy + 132, 28, 24, C_BORDER);
        draw_text(r, dx + 190, dy + 140, ">", C_TEXT, 1);

        fill_rect(r, dx + 216, dy + 132, 48, 24, C_ACCENT); draw_rect(r, dx + 216, dy + 132, 48, 24, C_BORDER);
        draw_text(r, dx + 224, dy + 140, "OCT-", C_TEXT, 1);
        fill_rect(r, dx + 270, dy + 132, 48, 24, C_ACCENT); draw_rect(r, dx + 270, dy + 132, 48, 24, C_BORDER);
        draw_text(r, dx + 278, dy + 140, "OCT+", C_TEXT, 1);

        fill_rect(r, dx + 334, dy + 132, 130, 24, gui->ve_playing ? (Color){140, 40, 60, 255} : (Color){24, 95, 55, 255});
        draw_rect(r, dx + 334, dy + 132, 130, 24, gui->ve_playing ? C_MAGENTA : C_GREEN);
        draw_text(r, dx + 360, dy + 140, gui->ve_playing ? "STOP NOTE" : "PLAY NOTE", C_TEXT, 1);

        /* Waveforms & Modulation */
        draw_text(r, dx + 16, dy + 164, "WAVEFORM", C_DIM, 1);
        const char *wn[4] = {"TRI", "SAW", "PULSE", "NOISE"};
        const uint8_t wb[4] = {SID_CTRL_TRI, SID_CTRL_SAW, SID_CTRL_PULSE, SID_CTRL_NOISE};
        for (int w = 0; w < 4; w++) {
            bool on = (gui->ve_wave & wb[w]) != 0;
            fill_rect(r, dx + 16 + w * 96, dy + 180, 88, 26, on ? (Color){36, 90, 110, 255} : C_BG);
            draw_rect(r, dx + 16 + w * 96, dy + 180, 88, 26, on ? C_CYAN : C_BORDER);
            draw_text(r, dx + 36 + w * 96, dy + 189, wn[w], on ? C_CYAN : C_DIM, 1);
        }

        draw_text(r, dx + 430, dy + 164, "MODULATION & FILTER", C_DIM, 1);
        const char *mn[3] = {"SYNC", "RING", "FILTER"};
        const bool mv[3] = {gui->ve_sync, gui->ve_ring, gui->ve_filter};
        const int mw[3] = {88, 88, 96};
        for (int m = 0; m < 3; m++) {
            int mx_m = dx + 430 + m * 96;
            fill_rect(r, mx_m, dy + 180, mw[m], 26, mv[m] ? (Color){85, 65, 30, 255} : C_BG);
            draw_rect(r, mx_m, dy + 180, mw[m], 26, mv[m] ? C_AMBER : C_BORDER);
            draw_text(r, mx_m + 20, dy + 189, mn[m], mv[m] ? C_AMBER : C_DIM, 1);
        }

        /* PW & PAN bars */
        char pw_lbl[32], pan_lbl[32];
        snprintf(pw_lbl, sizeof(pw_lbl), "PULSE WIDTH: %.1f%%", (double)gui->ve_pw * 100.0 / 4096.0);
        draw_text(r, dx + 16, dy + 220, pw_lbl, C_TEXT, 1);
        fill_rect(r, dx + 16, dy + 236, 380, 22, C_BG);
        fill_rect(r, dx + 16, dy + 236, (gui->ve_pw * 380) / 4095, 22, C_CYAN);
        draw_rect(r, dx + 16, dy + 236, 380, 22, C_BORDER);

        snprintf(pan_lbl, sizeof(pan_lbl), "STAGE PAN: %u (0=L..255=R)", gui->ve_pan);
        draw_text(r, dx + 430, dy + 220, pan_lbl, C_TEXT, 1);
        fill_rect(r, dx + 430, dy + 236, 370, 22, C_BG);
        fill_rect(r, dx + 430, dy + 236, (gui->ve_pan * 370) / 255, 22, C_GREEN);
        draw_rect(r, dx + 430, dy + 236, 370, 22, C_BORDER);

        /* ADSR Envelope */
        const char *anames[4] = {"ATTACK", "DECAY", "SUSTAIN", "RELEASE"};
        uint8_t avals[4] = {gui->ve_attack, gui->ve_decay, gui->ve_sustain, gui->ve_release};
        for (int i = 0; i < 4; i++) {
            int ay = dy + 292 + i * 44;
            char albl[32];
            snprintf(albl, sizeof(albl), "%-8s %2u", anames[i], avals[i]);
            draw_text(r, dx + 16, ay + 6, albl, C_TEXT, 1);

            fill_rect(r, dx + 120, ay, 24, 22, C_ACCENT); draw_rect(r, dx + 120, ay, 24, 22, C_BORDER);
            draw_text(r, dx + 128, ay + 7, "-", C_TEXT, 1);

            fill_rect(r, dx + 150, ay, 480, 22, C_BG);
            fill_rect(r, dx + 150, ay, (avals[i] * 480) / 15, 22, C_AMBER);
            draw_rect(r, dx + 150, ay, 480, 22, C_BORDER);

            fill_rect(r, dx + 636, ay, 24, 22, C_ACCENT); draw_rect(r, dx + 636, ay, 24, 22, C_BORDER);
            draw_text(r, dx + 644, ay + 7, "+", C_TEXT, 1);
        }

        /* Bottom actions: WRITE TO INIT (cycle 0) & CLOSE */
        fill_rect(r, dx + 16, dy + dh - 42, 230, 28, (Color){24, 95, 55, 255});
        draw_rect(r, dx + 16, dy + dh - 42, 230, 28, C_GREEN);
        draw_text(r, dx + 34, dy + dh - 32, "WRITE TO INIT (cycle 0)", C_TEXT, 1);

        fill_rect(r, dx + dw - 100, dy + dh - 42, 84, 28, C_ACCENT);
        draw_rect(r, dx + dw - 100, dy + dh - 42, 84, 28, C_BORDER);
        draw_text(r, dx + dw - 78, dy + dh - 32, "CLOSE", C_TEXT, 1);
    }

    SDL_RenderPresent(r);
}
