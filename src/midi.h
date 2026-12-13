#ifndef MIDI_H
#define MIDI_H

#include <stdbool.h>
#include <stdint.h>

typedef enum {
    MIDI_EV_NONE = 0,
    MIDI_EV_NOTE_ON,
    MIDI_EV_NOTE_OFF,
    MIDI_EV_PITCHBEND,
    MIDI_EV_CC,
    MIDI_EV_START,
    MIDI_EV_STOP,
    MIDI_EV_RECORD
} MidiEventType;

typedef struct {
    MidiEventType type;
    uint8_t       channel;  /* 0..15 (9 = GM drums) */
    uint8_t       note;     /* 0..127 */
    uint8_t       velocity; /* 0..127 */
    int           value;    /* pitchbend or CC value */
} MidiEvent;

typedef struct {
    void *seq;              /* snd_seq_t* (opaque to avoid leaking ALSA headers) */
    int   client_id;
    int   in_port;
    bool  connected;
    int   port_count;
    int   daw_port;         /* source port id of DAW Port if found, else -1 */
    bool  debug_log;        /* log incoming MIDI events to stderr */
    char  device_name[64];
} MidiState;

bool midi_init(MidiState *m);
void midi_close(MidiState *m);
int  midi_poll(MidiState *m, MidiEvent *out_events, int max_events);

#endif /* MIDI_H */
