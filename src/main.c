#include "rack.h"
#include "cli.h"
#include "gui.h"
#include "fileio.h"
#include <SDL2/SDL.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <strings.h>
#include <stdbool.h>

#define RETRO_SOUND_LAB_VERSION 89

typedef struct {
    SoundRack *rack;
    RslabScript *script;
    SDL_mutex *lock;
} AudioCtx;

static void audio_callback(void *userdata, Uint8 *stream, int len) {
    AudioCtx *actx = (AudioCtx *)userdata;
    int num_frames = len / (int)(sizeof(float) * 2);
    float *out = (float *)stream;

    SDL_LockMutex(actx->lock);
    script_tick(actx->script, actx->rack, (double)num_frames / actx->rack->sample_rate);
    rack_render_stereo(actx->rack, out, num_frames);
    SDL_UnlockMutex(actx->lock);
}

int main(int argc, char *argv[]) {
    fprintf(stderr, "retro-sound-lab version %d\n", RETRO_SOUND_LAB_VERSION);

    if (SDL_Init(SDL_INIT_VIDEO | SDL_INIT_AUDIO) != 0) {
        fprintf(stderr, "SDL_Init failed: %s\n", SDL_GetError());
        return 1;
    }

    SoundRack rack;
    rack_init(&rack, 44100.0);

    RslabScript *script = (RslabScript *)calloc(1, sizeof(RslabScript));
    if (!script) {
        fprintf(stderr, "Out of memory\n");
        SDL_Quit();
        return 1;
    }
    script_init(script);

    bool midi_debug = false;
    const char *startup_file = NULL;
    for (int i = 1; i < argc; i++) {
        if (strcmp(argv[i], "--midi-debug") == 0 || strcmp(argv[i], "--midi-log") == 0) {
            midi_debug = true;
        } else if (!startup_file) {
            startup_file = argv[i];
        }
    }

    if (startup_file) {
        char err[160] = {0};
        size_t alen = strlen(startup_file);
        if (alen > 4 && strcasecmp(startup_file + alen - 4, ".sid") == 0) {
            fileio_read_bytes(startup_file, &script->sid_raw, &script->sid_raw_len);
            if (script->sid_raw) {
                SidFileInfo hinfo = {0};
                sidfile_inspect_header(script->sid_raw, script->sid_raw_len, &hinfo,
                                       &script->sid_header_report,
                                       script->sid_warning, sizeof(script->sid_warning));
            }
            char *rslab_txt = NULL;
            SidFileInfo info;
            Cpu6502Stats *stats = (Cpu6502Stats *)calloc(1, sizeof(Cpu6502Stats));
            if (sidfile_import_auto_to_rslab(startup_file, 0, 60, &rslab_txt, &info, stats, err, sizeof(err))) {
                script->sid_stats = stats;
                if (script_parse_text(script, &rack, rslab_txt, err, sizeof(err))) {
                    script->script_text = rslab_txt;
                    script->doc_gen++;
                    script->loaded = true;
                    script->running = (script->num_blocks > 0);
                    snprintf(script->filename, sizeof(script->filename), "%s", startup_file);
                    snprintf(script->title, sizeof(script->title), "%s", info.name[0] ? info.name : startup_file);
                    snprintf(script->sid_author, sizeof(script->sid_author), "%s", info.author);
                    snprintf(script->sid_released, sizeof(script->sid_released), "%s", info.released);
                    script->sid_songs = info.songs > 0 ? info.songs : 1;
                    script->sid_current_song = info.start_song > 0 ? info.start_song : 1;
                    script->sid_is_ntsc = info.is_ntsc;
                    script_reset_playback(script);
                } else {
                    free(rslab_txt);
                }
            } else {
                free(stats);
                fprintf(stderr, "Failed to import SID '%s': %s\n", startup_file, err);
            }
        } else if (alen > 4 && (strcasecmp(startup_file + alen - 4, ".vgz") == 0 ||
                                strcasecmp(startup_file + alen - 4, ".vgm") == 0)) {
            char *rslab_txt = NULL;
            char title[128] = {0};
            if (vgmfile_import_to_rslab(startup_file, 0, &rslab_txt, title, sizeof(title), err, sizeof(err))) {
                if (script_parse_text(script, &rack, rslab_txt, err, sizeof(err))) {
                    script->script_text = rslab_txt;
                    script->doc_gen++;
                    script->loaded = true;
                    script->running = (script->num_blocks > 0);
                    snprintf(script->filename, sizeof(script->filename), "%s", startup_file);
                    snprintf(script->title, sizeof(script->title), "%s", title[0] ? title : startup_file);
                    script_reset_playback(script);
                } else {
                    free(rslab_txt);
                    fprintf(stderr, "Failed to parse imported VGM '%s': %s\n", startup_file, err);
                }
            } else {
                fprintf(stderr, "Failed to import VGM '%s': %s\n", startup_file, err);
            }
        } else if (!script_load_file(script, &rack, startup_file, err, sizeof(err))) {
            fprintf(stderr, "Failed to load script '%s': %s\n", startup_file, err);
        } else {
            char warn[256] = {0};
            sidfile_attach_generated_sid(script, warn, sizeof(warn));
            if (warn[0]) fprintf(stderr, "WARNING: %s\n", warn);
        }
    }

    SDL_mutex *lock = SDL_CreateMutex();
    if (!lock) {
        fprintf(stderr, "SDL_CreateMutex failed: %s\n", SDL_GetError());
        SDL_Quit();
        return 1;
    }

    AudioCtx actx = { &rack, script, lock };
    SDL_AudioSpec want, have;
    SDL_zero(want);
    want.freq = 44100;
    want.format = AUDIO_F32SYS;
    want.channels = 2;
    want.samples = 512;
    want.callback = audio_callback;
    want.userdata = &actx;

    SDL_AudioDeviceID dev = SDL_OpenAudioDevice(NULL, 0, &want, &have, 0);
    if (dev == 0) {
        fprintf(stderr, "SDL_OpenAudioDevice failed: %s\n", SDL_GetError());
        SDL_DestroyMutex(lock);
        SDL_Quit();
        return 1;
    }
    if (have.freq > 0) {
        SDL_LockMutex(lock);
        rack.sample_rate = (double)have.freq;
        SDL_UnlockMutex(lock);
    }

    GuiState gui;
    if (!gui_init(&gui)) {
        fprintf(stderr, "gui_init failed: %s\n", SDL_GetError());
        SDL_CloseAudioDevice(dev);
        SDL_DestroyMutex(lock);
        SDL_Quit();
        return 1;
    }
    if (midi_debug) {
        gui.midi.debug_log = true;
        fprintf(stderr, "MIDI event logging enabled (--midi-debug)\n");
    }
    if (gui.midi.connected && !script->loaded) {
        rack_set_multi(&rack, 2, CHIP_YM2612);
        rack_set_stereo(&rack, true);
        int tv = rack_total_voices(&rack);
        for (int v = 0; v < tv - 1; v++) {
            int c_idx = 0, lv = 0;
            if (rack_map_voice(&rack, v, &c_idx, &lv)) {
                ym_set_algo(&rack.chips[c_idx].ym, lv, 4);
                ym_set_feedback(&rack.chips[c_idx].ym, lv, 1);
            }
            rack_set_voice_adsr(&rack, v, 15, 6, 6, 7);
            uint8_t pan = (v % 3 == 0) ? 96 : ((v % 3 == 1) ? 128 : 160);
            rack_set_voice_pan(&rack, v, pan);
        }
        if (tv > 0) {
            int dv = tv - 1, c_idx = 0, lv = 0;
            if (rack_map_voice(&rack, dv, &c_idx, &lv)) {
                ym_set_algo(&rack.chips[c_idx].ym, lv, 4);
                ym_set_feedback(&rack.chips[c_idx].ym, lv, 7);
            }
            rack_set_voice_adsr(&rack, dv, 15, 2, 0, 2);
            rack_set_voice_pan(&rack, dv, 128);
        }
        gui.mode = GUI_MODE_CREATE;
        snprintf(gui.status_msg, sizeof(gui.status_msg),
                 "MIDI Jam Ready (%s): 2x YM2612 (11x FM Piano + Ch10 FM Drums)!",
                 gui.midi.device_name);
    }

    bool quit_flag = false;
    CliContext cli = { &rack, script, lock, &quit_flag };

    /* Start audio playback */
    SDL_PauseAudioDevice(dev, 0);

    bool running = true;
    while (running) {
        SDL_Event ev;
        while (SDL_PollEvent(&ev)) {
            if (!gui_handle_event(&gui, &ev, &cli)) {
                running = false;
                break;
            }
        }

        SDL_LockMutex(lock);
        if (quit_flag) running = false;
        SDL_UnlockMutex(lock);

        if (!running) break;

        gui_render(&gui, &cli);
        SDL_Delay(16);
    }

    SDL_LockMutex(lock);
    quit_flag = true;
    SDL_UnlockMutex(lock);

    SDL_PauseAudioDevice(dev, 1);
    SDL_CloseAudioDevice(dev);
    gui_destroy(&gui);
    SDL_DestroyMutex(lock);
    SDL_Quit();
    script_init(script);
    free(script);
    return 0;
}
