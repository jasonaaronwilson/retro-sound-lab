# Retro Sound Lab — `RSLAB Script` (`.rslab`) Reference

(This is an AI generated document.)

`RSLAB Script` (`.rslab`) is the plain-text, chip-neutral synthesis and
timing language used by **Retro Sound Lab**. It expresses rack
configuration, bitfield register writes, and exact musical or
CPU-cycle timing in a C/Verilog-inspired syntax.

---

## 1. Comments & Literals

- **Comments**: `// line comment` and `/* block comment */` (or `#` in
    some CLI contexts).
- **Numbers**:
  - Decimal: `440`, `15`
  - C64 hex: `$045A`, `$21`
  - C hex: `0x045A`
  - Binary: `0b00100001`
  - Bitwise OR expressions: `SAW | PULSE | GATE`
- **Note Names** (for `vN.freq` / `vN.note` / `vN.freq_hz`):
  - Standard pitch names such as `C4`, `A#3`, `Eb2`, `Bb1`, `G5`.
- **Frequency in Hz** (for `vN.freq_hz` / `vN.hz`):
  - `440` or `440Hz`.

---

## 2. Rack Configuration (Top-Level)

Configure one or more sound chips (`SID` / `6581` / `8580`, `YM2612` /
`OPN2`, `YM2608` / `OPNA`) and their stereo routing (`LEFT`/`L`,
`RIGHT`/`R`, `MONO`/`CENTER`/`C`):

```text
chip = SID;                 // 1x SID (3 voices: v1..v3)
chips = 2 * SID;            // 2x SID (6 voices: v1..v3 Left, v4..v6 Right)
chip[0] = SID, LEFT;        // Explicit slot 0
chip[1] = SID, RIGHT;       // Explicit slot 1
chip = YM2612;              // 6 FM channels (v1..v6)
chip = YM2608;              // 6 FM + 3 SSG channels (v1..v9)
```

Voices are numbered `v1` through `v24` sequentially across all
configured chip slots.

---

## 3. Global & Timing Settings

| Field | Alias(es) | Description |
|---|---|---|
| `bpm` | — | Tempo in beats per minute (`1..400`, default `120`) |
| `clock_hz` | — | CPU clock for `cycle(...)` triggers (default `985248` PAL; NTSC is `1022727`) |
| `loop_beats` | — | Loop duration in beats (`> 0`) |
| `loop_milli` | — | Loop duration in milliseconds (`> 0`) |
| `loop_cycles` | — | Loop duration in CPU cycles (`> 0`) |
| `vol` | `volume` | Master volume (`0..15`, `ZERO_VOLUME`, `HALF_VOLUME`, `MAX_VOLUME`) |
| `stereo` | — | Stereo enable (`STEREO_ON` / `ON` / `1`, `MONO` / `OFF` / `0`) |

When multiple `loop_*` fields are set, their durations are summed. If
none are set, duration is `max_block_time + 0.5s`.

---

## 4. Filter Fields (SID)

| Field | Alias(es) | Values / Symbols |
|---|---|---|
| `filter.mode` | — | Bitmask: `FILTER_OFF` (`0`), `LP` (`1`), `BP` (`2`), `HP` (`4`), e.g. `LP \| BP` |
| `filter.lp` | — | `ON`/`OFF` (`1`/`0`) |
| `filter.bp` | — | `ON`/`OFF` (`1`/`0`) |
| `filter.hp` | — | `ON`/`OFF` (`1`/`0`) |
| `filter.cutoff` | `cutoff` | 11-bit cutoff (`0..2047`, `CUTOFF_MIN`, `CUTOFF_MID`, `CUTOFF_MAX`) |
| `filter.res` | `res` | 4-bit resonance (`0..15`, `RES_NONE`, `RES_MID`, `RES_MAX`) |
| `filter.route` | `route` | Bitmask: `ROUTE_NONE`, `ROUTE_V1`, `ROUTE_V2`, `ROUTE_V3`, `ROUTE_ALL` |
| `v3_off` | `voice3_off` | Disconnect Voice 3 from audio output (`ON`/`OFF`) |

---

## 5. Per-Voice Fields (`v1`..`v24`)

| Field | Alias(es) | Description |
|---|---|---|
| `vN.freq` | `vN.note` | Note literal (`A4`, `Eb2`) or 16-bit SID frequency word (`$045A`) |
| `vN.freq_hz` | `vN.hz` | Explicit frequency in Hz (`440Hz`) |
| `vN.freq_lo` | — | Low 8 bits of SID frequency register |
| `vN.freq_hi` | — | High 8 bits of SID frequency register |
| `vN.pw` | — | 12-bit pulse width (`0..4095`, `PW_THIN`, `PW_NARROW`, `PW_SQUARE`, `PW_WIDE`) |
| `vN.pw_lo` | — | Low 8 bits of SID pulse width |
| `vN.pw_hi` | — | High 4 bits of SID pulse width |
| `vN.ctrl` | — | Raw 8-bit SID control register (`$21` = SAW + GATE) |
| `vN.wave` | — | `WAVE_OFF`, `TRI`, `SAW`, `PULSE`, `NOISE` (combinable with `\|`) |
| `vN.tri`, `vN.saw`, `vN.pulse`, `vN.noise` | — | Individual waveform bit toggles (`ON`/`OFF`) |
| `vN.gate`, `vN.sync`, `vN.ring`, `vN.test` | — | Control bit toggles (`ON`/`OFF`) |
| `vN.attack` | — | 4-bit attack (`0..15`, `ATK_INSTANT`, `ATK_FAST`, `ATK_MED`, `ATK_SLOW`, `ATK_MAX`) |
| `vN.decay` | — | 4-bit decay (`0..15`, `DEC_FAST`, `DEC_MED`, `DEC_SLOW`) |
| `vN.sustain` | — | 4-bit sustain (`0..15`, `SUS_ZERO`, `SUS_HALF`, `SUS_MAX`) |
| `vN.release` | — | 4-bit release (`0..15`, `REL_FAST`, `REL_MED`, `REL_SLOW`) |
| `vN.pan` | — | Stereo pan (`0..255`, `PAN_LEFT`=0, `PAN_CENTER`=128, `PAN_RIGHT`=255) |
| `vN.filter` | — | Route voice `N` through SID filter (`ON`/`OFF`) |
| `vN.algo` | — | YM2612 / YM2608 FM algorithm (`0..7`) |
| `vN.fb` | `vN.feedback` | YM2612 / YM2608 FM self-feedback (`0..7`) |

---

## 6. Virtualized Features (`virt_*`)

All engine-computed modulation shorthands are prefixed with `virt_` so you can easily distinguish them from direct hardware register writes. Aside from stereo `PAN` (which targets `SID+`), these features modulate real MOS 6581/8580 registers (`FREQ`, `PW`, `WAVE`, `CUTOFF`, `VOL`) and are designed to be unrollable or compiled to 6502 routines.

### Per-Voice Vibrato & Micro-Detune

| Field | Values / Units | Description |
|---|---|---|
| `vN.virt_vib_rate` | `0..50` (Hz, e.g. `5.5`) | Vibrato LFO rate in Hz (defaults to `5.5` Hz when depth > 0) |
| `vN.virt_vib_depth` | `0..1200` (cents) | Pitch modulation depth in cents (`0` = off) |
| `vN.virt_vib_delay` | `ms` (e.g. `140`) | Delay after `gate = ON` before vibrato ramps in over 150 ms |
| `vN.virt_detune` | `-1200..1200` (cents) | Static micro-detune in cents (combines with vibrato & pitch LFO) |

### Per-Voice Sub-Frame Attack Transients

| Field | Values / Units | Description |
|---|---|---|
| `vN.virt_transient_wave` | `NOISE`, `SAW`, `PULSE`, `TRI`, `OFF` | Temporary waveform engaged immediately on `gate = ON` |
| `vN.virt_transient_ms` | `0..500` (ms, default `6.0`) | Duration in ms before switching to the voice's main `wave` |

### Per-Voice & Global LFOs

| Field | Values / Units | Description |
|---|---|---|
| `vN.virt_lfo_target` | `PW`, `PAN`, `FREQ`, `OFF` | Per-voice modulation target |
| `vN.virt_lfo_rate` | `0..50` (Hz, default `2.0`) | Per-voice LFO rate in Hz |
| `vN.virt_lfo_depth` | Units depend on target | `PW`: 12-bit PW offset; `PAN`: 0..127 pan offset; `FREQ`: cents |
| `virt_lfo_target` | `CUTOFF`, `VOL`, `OFF` | Global modulation target (SID filter cutoff or master volume) |
| `virt_lfo_rate` | `0..50` (Hz, default `0.5`) | Global LFO rate in Hz |
| `virt_lfo_depth` | Units depend on target | `CUTOFF`: 11-bit cutoff offset (`0..1023`); `VOL`: `0..7` |

### Global SID Filter ADSR Envelope

| Field | Values / Units | Description |
|---|---|---|
| `virt_filter_env_attack` | `ms` | Attack time from base `filter.cutoff` to peak |
| `virt_filter_env_decay` | `ms` (default `200`) | Decay time from peak to sustain level |
| `virt_filter_env_sustain` | `0%..100%` or `0.0..1.0` | Sustain fraction of envelope depth |
| `virt_filter_env_release` | `ms` (default `120`) | Release time back to base `filter.cutoff` on `gate = OFF` |
| `virt_filter_env_depth` | `-2047..2047` | Cutoff sweep depth in 11-bit SID cutoff units (`0` = off) |
| `virt_filter_env_trig` | `ANY`, `V1`, `V2`, `V3` | Which voice's `gate` triggers the filter envelope (`ANY` = routed voices) |

See [vibrato_test.rslab](examples/vibrato_test.rslab), [lfo_synth_demo.rslab](examples/lfo_synth_demo.rslab), [transient_demo.rslab](examples/transient_demo.rslab), [filter_env_demo.rslab](examples/filter_env_demo.rslab), and [detune_demo.rslab](examples/detune_demo.rslab) for working examples.

---

## 7. Timed Blocks (`beat`, `milli`, `cycle`, `every`)

Timed blocks execute assignments when the script clock reaches the target time:

```text
beat(0) { v1.freq = A4; v1.gate = ON; }
beat(0.5) + milli(35) { v1.gate = OFF; }
milli(20): v1.freq_lo = $2C; v1.freq_hi = $10;
cycle(19890) { v3.pw = $0000; }
every beat(0.5) { v2.gate = OFF; }
```

### Time Calculation
Each block's trigger time in seconds is:

$$\text{time\_sec} = \text{beats} \cdot \frac{60}{\text{bpm}} + \frac{\text{milli}}{1000} + \frac{\text{cycles}}{\text{clock\_hz}}$$

- **`beat(N)` / `milli(MS)` / `cycle(C)`** can be combined with `+` and `-`.
- **`every <time_expr> { ... }`** fires repeatedly every `<time_expr>` seconds.
- **Block body**: Either `{ stmt1; stmt2; }` (multi-line or single-line) or `: stmt1; stmt2;` (to end of line).

---

## 8. Cycle-Exact `.sid` Conversion Model

When importing a `.sid` file (with `RSLAB_SAMPLE_FRAMES` unset),
**Retro Sound Lab** emulates the 6502 `init` and `play` routines and
reduces the resulting SID writes into a linear `cycle(N) { ... }`
stream:

- `clock_hz` is set to `985248` (PAL) or `1022727` (NTSC).
- Nearby intra-frame writes (within `RSLAB_CYCLE_WINDOW`, default
  `256` cycles) are grouped unless a register is rewritten (preserving
  hard-restart gate toggles and digi writes).
- Paired 8-bit register writes within 10 cycles are coalesced into
  16-bit writes (`vN.freq`, `vN.pw`, `filter.cutoff`).
- Redundant writes of the same value to a register are eliminated.

---

## 9. Exporting `.rslab` to `.sid` (Current & TBD)

### Current PSID v2 Exporter

`SAVE...` with a `.sid` extension (or `savesid`) simulates the loaded
`.rslab` script at **50 Hz PAL** (`20 ms/frame`, capped at 60 seconds
and a ~48 KB event stream at `$1080`) and writes a standard PSID v2
file with an embedded 6502 player at `$1000`. Because it samples at 50
Hz frame boundaries and stores raw `(delta_frames, reg, val)` events,
it works best for short, frame-rate `.rslab` tunes.

### Dense Bytecode / Cycle-Exact Export (TBD)

Compiling long or cycle-exact `cycle(N)` scripts back into standalone
6502 (or Z80 / 68k) machine code is still **TBD**. The `// Bytecode
stats: mov8=..., mov16=..., nop16=...` footer emitted by the
cycle-exact importer highlights the core constraint: an unrolled
linear stream of `NOP` + `MOV` instructions for a dense 60-second SID
tune easily reaches **85–110 KB**, which will not fit in a stock C64's
64 KB RAM.

Bridging that gap will likely require a compact bytecode VM in 6502 assembly:

- Pattern reuse (`CALL` / LZ77 back-references) to re-compress the
  repeating musical structures that unrolling expanded.
- Packing the 5-bit SID register (`0..24`) or 3-bit 16-bit pair
  (`0..6`) into the opcode byte (`2 B` / `3 B` instead of `3 B` / `4
  B`).
- Variable-length delays (`1 B` short `NOP`s and a `1 B` `WAIT_VBI`
  opcode instead of `3 B` `nop16` everywhere).

---

## 10. Comparing `.rslab` (`RSLAB Script`) to Standard MIDI Formats

Standard MIDI Files (`.mid` / `.smf`) come in three common
layouts—**SMF Type 0** (all channels merged into one track), **SMF
Type 1** (multiple synchronized tracks sharing a tempo map), and **SMF
Type 2** (independent patterns/sequences)—plus newer extensions like
**MPE** (MIDI Polyphonic Expression) and **MIDI 2.0** (32-bit
resolution, per-note controllers).

While both MIDI and `.rslab` describe timed musical events rather than
recorded audio, they target very different layers of the stack:

| Dimension | Standard MIDI (SMF Type 0 / 1 / 2) | `RSLAB Script` (`.rslab`) |
|---|---|---|
| **Encoding** | Compact binary (`MThd`/`MTrk` chunks, variable-length delta ticks) | Plain-text, diffable C/Verilog-style syntax |
| **Abstraction** | Performance-level (`Note On/Off`, velocity, `Program Change`, `CC`) | Hardware-register & synthesis-level (`vN.wave`, `vN.pw`, `filter.cutoff`, `vN.algo`) |
| **Sound Engine** | Unspecified — depends on target synth, SoundFont, or GM patch | Explicit rack (`SID`, `2 * SID`, `YM2612`, `YM2608`, stereo routing) |
| **Timing** | Musical ticks (`PPQN`, e.g. 480 ticks/quarter + `Set Tempo`) | Mixed `beat(...)`, `milli(...)`, and **exact CPU `cycle(...)`** (~1 µs @ 985 kHz), plus `+` relative blocks and `every` |
| **Pitch & Tuning** | 7-bit MIDI note (`0..127`) + channel-wide 14-bit Pitch Bend (per-note in MPE / MIDI 2.0) | Per-voice 16-bit frequency (`C4`, `A5 - 0.50Hz`, or `$045A`) with no channel contention |
| **Timbre / Modulation** | 7-bit CCs (`0..127`), SysEx for chip-specific parameters | Direct bitfields: 12-bit pulse width (`50%`), 4-bit ADSR, ring/sync, 11-bit filter cutoff, FM algo/feedback |
| **Polyphony & Channels** | 16 channels (per port), polyphonic per channel | Fixed hardware voices (`v1..v24`) mapped directly to chip slots |
| **File Size** | Very small (tens of KB for full songs) | Larger when unrolled from `.sid` (`cycle(N)` stream), compact when hand-authored |
| **Ecosystem** | Universal across DAWs, keyboards, notation tools | Specialized for Retro Sound Lab, `.sid` analysis, and chip-accurate playback |

### Key Takeaways

- **MIDI abstracts away the synthesizer; `.rslab` *is* the synthesizer
    program.** A `.mid` file says *"play C4 at velocity 100 on channel
    1"* and hopes the synth patch sounds right. A `.rslab` file
    specifies the exact chip rack, waveform, pulse width, envelope,
    and filter state—guaranteeing identical output across machines.
- **Cycle-exact effects don't map cleanly to MIDI.** Classic C64 SID
    techniques—such as 1-frame hard-restart gate resets, rapid
    arpeggio/wavetable switching, PWM sweeps, and sample/digi
    writes—require deterministic millisecond or CPU-cycle timing and
    register-level control that standard MIDI CCs cannot express
    without vendor-specific SysEx.
- **Human-readable & inspectable.** Unlike binary `.mid` or compiled
    6502 `.sid` machine code, `.rslab` can be read, searched, edited
    in any text editor, and version-controlled in Git, while still
    using musical notation (`C4`, `A5 - 0.50Hz`, `50%`) where helpful.

---

## 11. High-Level Instruments, Virtual Voices & Multi-Track Composition (Design Spec)

To bridge high-level musical performance (like live MIDI capture) with
low-level chip registers, `.rslab` defines a **high-level layer**
built around **Instruments**, **Tracks**, and **Virtual Voices**.

### Design Goals

1. **Instrument-Agnostic Tracks:** A recorded track stores *key-down*
(`pitch`, `velocity`) and *key-up* events bound to an instrument
ID—not hardcoded chip registers—so swapping a track from
`"warm_epiano"` to `"handbell"` is a one-line change.
2. **Instruments as Multi-Unit Synthesis Programs:** An instrument is a
   reusable formula/macro identified by a unique string ID. Given
   `(freq, velocity)`, it instantiates **one or more heterogeneous
   synthesis units** (`unit 1`, `unit 2`, ...)—mixing **FM** and
   **Subtractive** units freely, each with its own optional **`delay`**
   (initial offset from `note_on`), detune, panning, and envelope. On
   `note_off`, each unit enters its own **release** phase and returns
   its physical voice/chip resources to the free pool once its tail
   finishes.
3. **Unbounded Virtual Voices -> Multi-Unit Hardware Allocation:**
   Tracks use virtual voices with no fixed hardware limit. The player
   (or exporter) performs **compiler-style live-range register
   allocation** over each unit's `[note_on + delay, note_off +
   release_tail]` interval to pack virtual notes onto physical SID /
   YM2612 / YM2608 channels.

### Instrument Definitions (`instrument "<id>"`)

Each instrument has a unique string ID and contains one or more
`unit` blocks. Units within the same instrument **do not** have to be
the same synthesis type—an instrument can combine an FM unit with a
Subtractive/SID unit, or layer multiple slightly staggered units like
two violin players with slightly different starts, ends, and timbres:

```text
instrument "twin_violins" {
    // Player 1: enters immediately on left-center with quicker bow attack
    unit 1 {
        kind   = SUBTRACTIVE;
        delay  = 0ms;
        pan    = 64;
        detune = -6;
        osc    { wave = SAW; }
        env    { attack = 35ms; decay = 180ms; sustain = 80%; release = 220ms; }
        filter { mode = LP; cutoff = 1100; res = 4; }
        lfo    { target = FREQ; rate = 5.2Hz; depth = 18; }
    }

    // Player 2: enters 18ms later on right-center with gentler attack & warmer vibrato
    unit 2 {
        kind   = SUBTRACTIVE;
        delay  = 18ms;
        pan    = 192;
        detune = +6;
        osc    { wave = PULSE; pw = 42%; }
        env    { attack = 55ms; decay = 220ms; sustain = 75%; release = 280ms; }
        filter { mode = LP; cutoff = 950; res = 3; }
        lfo    { target = FREQ; rate = 5.8Hz; depth = 22; }
    }
}

instrument "hybrid_bell_pad" {
    // Unit 1: Immediate FM handbell strike
    unit 1 {
        kind = FM;
        delay = 0ms;
        algo = 4; fb = 0;
        op 1 { mul = 3; tl = 24; ar = 31; dr = 19; sl = 15; rr = 7; }
        op 2 { mul = 1; tl = 0;  ar = 31; dr = 9;  sl = 15; rr = 5; vel_sens = 4; }
        op 3 { mul = 7; tl = 32; ar = 31; dr = 17; sl = 15; rr = 7; }
        op 4 { mul = 2; tl = 14; ar = 31; dr = 11; sl = 15; rr = 6; vel_sens = 3; }
    }

    // Unit 2: Delayed Subtractive PWM shimmer pad
    unit 2 {
        kind  = SUBTRACTIVE;
        delay = 24ms;
        pan   = PAN_CENTER;
        osc   { wave = PULSE; pw = 50%; }
        env   { attack = 80ms; decay = 250ms; sustain = 65%; release = 350ms; }
        lfo   { target = PW; rate = 1.5Hz; depth = 400; }
    }
}
```

#### Unit Timing (`delay`) & Independent Lifetimes

- **`delay`** (`ms`, default `0ms`): Schedules a unit's key-down
  relative to `note_on`, creating natural ensemble stagger, flamming,
  or delayed swells without duplicating track notes.
- **Per-unit allocation & reclamation:** Because `unit 1` and `unit 2`
  may have different `delay` and `release` durations (and target
  different chip types—e.g. `YM2612` for an `FM` unit and `SID` for a
  `SUBTRACTIVE` unit), the allocator reserves and frees each unit's
  physical voice independently.

#### Subtractive Blocks & SID Lowering

A general subtractive instrument may combine multiple oscillators,
noise, an ADSR envelope, a multimode filter (`LP`/`BP`/`HP`), and
LFOs—more than a single physical SID voice can perform alone. Two
lowering strategies apply:

- **Trimmed Single-Voice SID Profile:** Drops secondary oscillators or
    collapses shared filter settings onto one SID voice (`vN`) when
    hardware channels are scarce.

- **Multi-Voice / Multi-SID Expansion:** Allocates multiple SID voices
    (or across multiple `SID` chips in the rack) when needed to
    realize detuned oscillator layers, separate filter cutoffs, or
    velocity-grouped master volume (`$D418`).

#### FM Blocks

An FM instrument specifies a 4-operator **algorithm** (`algo = 0..7`),
**self-feedback** (`fb = 0..7`), and per-operator parameters (`mul`,
`tl`, `ar`, `dr`, `sl`, `rr`, plus optional `vel_sens` so key-down
velocity scales modulator/carrier `tl`).

### Multi-Track Performance & Virtual Voices

A `track` binds to an `instrument` ID and records virtual note events
over time:

```text
track "melody" {
    instrument = "handbell";

    beat(0.000) { note_on(1, C5, 104); }
    beat(1.000) { note_off(1); note_on(2, E5, 96); }
    beat(2.000) { note_off(2); }
}
```

- `note_on(vid, pitch, velocity)` instantiates all `unit`s of the
  track's `instrument` for `(pitch, velocity)` at their respective
  `delay` offsets.
- `note_off(vid)` triggers the release stage on each active unit of
  that virtual note.
- Once each unit's release envelope completes (or immediately if stolen
  under voice exhaustion), its physical voice is returned to the
  rack's free pool.

### Live-Range Register Allocation

To map unbounded virtual voices onto a finite `SoundRack` (`SID` = 3
ch/chip, `YM2612` = 6 ch/chip, `YM2608` = 9 ch/chip):

- **Live Playback:** Tracks active physical voices per chip type (`SID`
    vs. `FM`) and their state (`FREE`, `ATTACK/SUSTAIN`, `RELEASE`),
    preferring `FREE` voices, then oldest `RELEASE` voices, and
    finally stealing the oldest active voice only when polyphony
    exceeds all available compatible channels.

- **Offline / `.sid` Export:** Computes each unit's live interval
    `[t_on + delay, t_off + t_release]`, runs linear-scan /
    graph-coloring allocation across all tracks, and emits minimal
    physical `v1..vN` register assignments (or reports the minimum
    chip count required for zero voice stealing).
