#include "midi.h"
#include <alsa/asoundlib.h>
#include <stdio.h>
#include <string.h>

bool midi_init(MidiState *m) {
    memset(m, 0, sizeof(*m));
    snd_seq_t *seq = NULL;
    if (snd_seq_open(&seq, "default", SND_SEQ_OPEN_INPUT, SND_SEQ_NONBLOCK) < 0 || !seq) {
        return false;
    }

    snd_seq_set_client_name(seq, "Retro Sound Lab");
    int port = snd_seq_create_simple_port(
        seq, "MIDI In",
        SND_SEQ_PORT_CAP_WRITE | SND_SEQ_PORT_CAP_SUBS_WRITE,
        SND_SEQ_PORT_TYPE_APPLICATION | SND_SEQ_PORT_TYPE_MIDI_GENERIC);
    if (port < 0) {
        snd_seq_close(seq);
        return false;
    }

    m->seq = seq;
    m->client_id = snd_seq_client_id(seq);
    m->in_port = port;

    snd_seq_client_info_t *cinfo = NULL;
    snd_seq_port_info_t *pinfo = NULL;
    if (snd_seq_client_info_malloc(&cinfo) < 0 || snd_seq_port_info_malloc(&pinfo) < 0) {
        if (cinfo) snd_seq_client_info_free(cinfo);
        if (pinfo) snd_seq_port_info_free(pinfo);
        snd_seq_close(seq);
        m->seq = NULL;
        return false;
    }

    snd_seq_client_info_set_client(cinfo, -1);
    while (snd_seq_query_next_client(seq, cinfo) >= 0) {
        int cid = snd_seq_client_info_get_client(cinfo);
        if (cid == 0 || cid == 14 || cid == m->client_id) continue;
        const char *cname = snd_seq_client_info_get_name(cinfo);

        snd_seq_port_info_set_client(pinfo, cid);
        snd_seq_port_info_set_port(pinfo, -1);
        while (snd_seq_query_next_port(seq, pinfo) >= 0) {
            unsigned int caps = snd_seq_port_info_get_capability(pinfo);
            unsigned int need = SND_SEQ_PORT_CAP_READ | SND_SEQ_PORT_CAP_SUBS_READ;
            if ((caps & need) != need) continue;

            int pid = snd_seq_port_info_get_port(pinfo);
            if (snd_seq_connect_from(seq, m->in_port, cid, pid) >= 0) {
                if (!m->connected && cname && cname[0]) {
                    snprintf(m->device_name, sizeof(m->device_name), "%s", cname);
                }
                m->connected = true;
                m->port_count++;
            }
        }
    }

    snd_seq_client_info_free(cinfo);
    snd_seq_port_info_free(pinfo);
    return m->connected;
}

void midi_close(MidiState *m) {
    if (m->seq) {
        snd_seq_close((snd_seq_t *)m->seq);
        m->seq = NULL;
    }
    m->connected = false;
    m->port_count = 0;
}

int midi_poll(MidiState *m, MidiEvent *out_events, int max_events) {
    if (!m->seq || max_events <= 0) return 0;
    snd_seq_t *seq = (snd_seq_t *)m->seq;
    int count = 0;

    while (count < max_events && snd_seq_event_input_pending(seq, 1) > 0) {
        snd_seq_event_t *ev = NULL;
        if (snd_seq_event_input(seq, &ev) < 0 || !ev) break;

        MidiEvent me;
        memset(&me, 0, sizeof(me));

        switch (ev->type) {
            case SND_SEQ_EVENT_NOTEON:
                me.channel = ev->data.note.channel;
                me.note = ev->data.note.note;
                me.velocity = ev->data.note.velocity;
                me.type = (me.velocity > 0) ? MIDI_EV_NOTE_ON : MIDI_EV_NOTE_OFF;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_NOTEOFF:
                me.channel = ev->data.note.channel;
                me.note = ev->data.note.note;
                me.velocity = ev->data.note.velocity;
                me.type = MIDI_EV_NOTE_OFF;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_PITCHBEND:
                me.type = MIDI_EV_PITCHBEND;
                me.channel = ev->data.control.channel;
                me.value = ev->data.control.value;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_CONTROLLER:
                me.type = MIDI_EV_CC;
                me.channel = ev->data.control.channel;
                me.note = (uint8_t)ev->data.control.param;
                me.value = ev->data.control.value;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_START:
            case SND_SEQ_EVENT_CONTINUE:
                me.type = MIDI_EV_START;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_STOP:
                me.type = MIDI_EV_STOP;
                out_events[count++] = me;
                break;
            default:
                break;
        }
    }

    return count;
}
