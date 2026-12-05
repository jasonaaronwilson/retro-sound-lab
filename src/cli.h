#ifndef CLI_H
#define CLI_H

#include "rack.h"
#include "script.h"
#include <SDL2/SDL.h>
#include <stdbool.h>

typedef struct {
    SoundRack *rack;
    SoundScript *script;
    SDL_mutex *lock;
    bool      *quit_flag;
} CliContext;

/*
 * Execute a single text command (e.g. "poke $D404 $21", "stereo on", "note 1 C4").
 * Thread-safe: acquires ctx->lock while mutating SidChip.
 * Returns false if the command was "quit" or "exit".
 */
bool cli_execute(CliContext *ctx, const char *line, char *out_buf, int out_len);

/* Print startup banner and command summary to stdout */
void cli_print_help(void);

/* Run interactive terminal REPL (intended for a background thread) */
int cli_thread_func(void *userdata);

#endif /* CLI_H */
