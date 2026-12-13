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
    m->daw_port = -1;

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
            const char *pname = snd_seq_port_info_get_name(pinfo);
            if (snd_seq_connect_from(seq, m->in_port, cid, pid) >= 0) {
                if (!m->connected && cname && cname[0]) {
                    snprintf(m->device_name, sizeof(m->device_name), "%s", cname);
                }
                if (m->daw_port < 0 && pname && strstr(pname, "DAW") != NULL) {
                    m->daw_port = pid;
                }
                fprintf(stderr, "MIDI connected: %d:%d (%s - %s)\n",
                        cid, pid, cname ? cname : "?", pname ? pname : "?");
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
                if (m->debug_log) {
                    fprintf(stderr, "MIDI port=%d NoteOn ch=%u note=%u vel=%u\n",
                            ev->source.port, ev->data.note.channel, ev->data.note.note, ev->data.note.velocity);
                }
                if (m->daw_port >= 0 && ev->source.port == m->daw_port) {
                    if (ev->data.note.velocity > 0) {
                        if (ev->data.note.note == 93) { me.type = MIDI_EV_STOP; out_events[count++] = me; }
                        else if (ev->data.note.note == 94) { me.type = MIDI_EV_START; out_events[count++] = me; }
                        else if (ev->data.note.note == 95) { me.type = MIDI_EV_RECORD; out_events[count++] = me; }
                    }
                    break;
                }
                me.channel = ev->data.note.channel;
                me.note = ev->data.note.note;
                me.velocity = ev->data.note.velocity;
                me.type = (me.velocity > 0) ? MIDI_EV_NOTE_ON : MIDI_EV_NOTE_OFF;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_NOTEOFF:
                if (m->debug_log) {
                    fprintf(stderr, "MIDI port=%d NoteOff ch=%u note=%u vel=%u\n",
                            ev->source.port, ev->data.note.channel, ev->data.note.note, ev->data.note.velocity);
                }
                if (m->daw_port >= 0 && ev->source.port == m->daw_port) break;
                me.channel = ev->data.note.channel;
                me.note = ev->data.note.note;
                me.velocity = ev->data.note.velocity;
                me.type = MIDI_EV_NOTE_OFF;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_PITCHBEND:
                if (m->debug_log) {
                    fprintf(stderr, "MIDI port=%d PitchBend ch=%u val=%d\n",
                            ev->source.port, ev->data.control.channel, ev->data.control.value);
                }
                me.type = MIDI_EV_PITCHBEND;
                me.channel = ev->data.control.channel;
                me.value = ev->data.control.value;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_CONTROLLER:
                if (m->debug_log) {
                    fprintf(stderr, "MIDI port=%d CC ch=%u cc=%u val=%d\n",
                            ev->source.port, ev->data.control.channel, ev->data.control.param, ev->data.control.value);
                }
                if (ev->data.control.value > 0 &&
                    (ev->source.port == m->daw_port || ev->data.control.param >= 115)) {
                    if (ev->data.control.param == 76) { me.type = MIDI_EV_START; out_events[count++] = me; break; }
                    if (ev->data.control.param == 77) { me.type = MIDI_EV_RECORD; out_events[count++] = me; break; }
                    if (ev->data.control.param == 117) { me.type = MIDI_EV_STOP; out_events[count++] = me; break; }
                    if (ev->data.control.param == 118) { me.type = MIDI_EV_START; out_events[count++] = me; break; }
                    if (ev->data.control.param == 119) { me.type = MIDI_EV_RECORD; out_events[count++] = me; break; }
                }
                me.type = MIDI_EV_CC;
                me.channel = ev->data.control.channel;
                me.note = (uint8_t)ev->data.control.param;
                me.value = ev->data.control.value;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_SYSEX: {
                const uint8_t *sx = (const uint8_t *)ev->data.ext.ptr;
                unsigned int slen = ev->data.ext.len;
                if (m->debug_log) {
                    fprintf(stderr, "MIDI port=%d SysEx (%u bytes):", ev->source.port, slen);
                    for (unsigned int k = 0; k < slen && k < 16; k++) fprintf(stderr, " %02X", sx[k]);
                    fprintf(stderr, "\n");
                }
                /* MMC: F0 7F <id> 06 <cmd> F7 */
                if (slen >= 6 && sx[0] == 0xF0 && sx[1] == 0x7F && sx[3] == 0x06) {
                    if (sx[4] == 0x01) { me.type = MIDI_EV_STOP; out_events[count++] = me; }
                    else if (sx[4] == 0x02 || sx[4] == 0x03) { me.type = MIDI_EV_START; out_events[count++] = me; }
                    else if (sx[4] == 0x06) { me.type = MIDI_EV_RECORD; out_events[count++] = me; }
                }
                break;
            }
            case SND_SEQ_EVENT_START:
            case SND_SEQ_EVENT_CONTINUE:
                if (m->debug_log) fprintf(stderr, "MIDI port=%d Start/Continue\n", ev->source.port);
                me.type = MIDI_EV_START;
                out_events[count++] = me;
                break;
            case SND_SEQ_EVENT_STOP:
                if (m->debug_log) fprintf(stderr, "MIDI port=%d Stop\n", ev->source.port);
                me.type = MIDI_EV_STOP;
                out_events[count++] = me;
                break;
            default:
                if (m->debug_log) fprintf(stderr, "MIDI port=%d Event type=%d\n", ev->source.port, ev->type);
                break;
        }
    }

    return count;
}
