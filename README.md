# Retro Sound Lab

This is a sound *laboratory* for retro computer sound synthesis which
means playing and analyzing existing retro sound formats (current only
SID files) or using the simpler rslab format to create your own retro
sound compositions. For new compositions, we aren't limited to actual
hardware: you may configure an imaginary retro "rack" of retro sound
synthesis chips to create compositions for imaginary machines. Whereas
even the simplest C64 BASIC sound program is typically very hard to
understand, the higher level rslab format is quite readable for folks
with some knowledge of the hardware and concepts.

If you just want to play ".sid" files from the High Voltage SID
Collection (https://www.hvsc.c64.org/), then there are probably better
options for your system. My guestimate is that we can play way more
than half of them (basic and MUS formats plus files that really want
to run on a fully emulated C64 or the real deal hardware). More
investigation is required but I've already used this tool to
understand some existing creations.

## Purpose

The most import reason I have to use rslab is to answer the question
*why does this sound so good* and *how _did_ they do that*?

Once a song is loaded, the Analysis button lets you examine the
simpler rslab script. For low level hackers, you can also examine the
incoming assembly language code.

### Big Caveats

Since ".sid" files are (apparently) never ending programs that loop, I
can't yet tell when a "loop" actually happens (in some cases I could
already with a bit of code, but not in general). In theory this is
analogous to the "halting problem" but there are heuristics that
attempt to find what the looping behavior is which will probably need
to be improved over time.

## Why Try Retro Sound Lab

If you want to see what songs you *could* create on an imaginary
machine with 8 SID chips, you have come to the right place though
nothing really helps you compose them yet (give me more time, I have
an AI dialed into this mission). If you've produced such a beast of a
song, I would love to put that into a Creative Commons sub-directory
so that people can play with that out of the box! Your two SID chips
for left and two SID chips for right might be just the composition
some retro nerd really needed to hear.

# Best Input Source

Support for loading ".sid" files from https://www.hvsc.c64.org/ has
been partially implemented and tested.

You can save an rslab file from a SID file that sounds about right
(some minor cycle inaccuracies, probably not more than a real machine
might do while RAM refreshes, unknown of the effect on real hardware,
other players etc.) or even a ".wav" file to bring your retro sound to
the modern age and share without needing special programs since .wav
files are easily converted to mp3, etc.

## Analysis

I started this project as a kid that POKEd values into the SID
register on my C64. I never made anything that sounded good for a
variety of reasons (I didn't know math, I didn't know music theory, I
didn't know about sonic theory of any sorts, I didn't actually have
programming chops to write much assembly, etc.)

While I wouldn't exactly trust my analysis mode yet, it should already
provide some key insights into what code is running and perhaps more
importantly how that code actually manipulates the SID chips to make
it do more than anyone thought possible. With a few compiler inspired
optimizations (plus some "quantization") we "unroll" dense space
saving 6502 ".sid" code and will eventually recompress it. Or
translate it into z80 so you can enjoy sounds that way if you're extra
out of the box!

The point is that 6502 assembly of ".sid" files are likely anathema to
a certain part of the question *how did they do that?*. A ".rslab"
file might help us get there a bit. I'd like to borrow tricks from
these legendary sound designers to help idiots like me bring a certain
charm to gaming that is often lacking. I'm trying to create a fun
stack of essential "like" games and sounds that won't get you into
copyright law. Preservation is nice, but I'd rather have 100 people using
those same tricks and techniques to make new novelties. Who actually
knows?

# AI Generated README.md follows

An 8-bit/16-bit retro sound synthesizer and analysis laboratory written in C (`clang`) and **SDL2**, modeled after the **Commodore 64 MOS 6581/8580 SID** chip (`$D400`–`$D41C`) with **Stereo extensions** (`$D41D`–`$D420`), multi-chip **SoundRack** routing, and experimental **YM2612 (OPN2)** / **YM2608 (OPNA)** support.

## Interface Modes (`F5` / `F6` / `F7`)

- **PLAYER (`F5`)**: Now Playing metadata with `.sid` subtune `< >` switching and a quick file browser, stereo/mono oscilloscope, 3 voice cards (waveforms, `GATE/SYNC/RING`, ADSR, live envelope meter, pan slider, `MUTE`), compact filter & voice-bank panel, 512-pt FFT spectrum analyzer (`50 Hz – 12 kHz`), and live `$D400–$D420` hex register map.
- **ANALYSIS (`F6`)**: Docked split-pane viewer with profiled 2-pass 6502 disassembly (runtime execution, jump-target, and data R/W tracking with `.DATA` separation and `.ORG` pruning) alongside the unrolled `cycle(N)` `RSLAB Script`, 6502 memory activity heatmap, `CYCLE`/`FRAME` & grouping-window (`0` / `256` / `1024`) re-import controls, and bytecode stats (`mov8`, `mov16`, `nop16`).
- **CREATE (`F7`)**: Interactive filter & patch lab (`LP`/`BP`/`HP`, `V1..V3` routing, draggable Cutoff & Resonance bars), editable voice cards, and a 16-step pattern sequencer with `BAKE TO .RSLAB`.
- **RACK**: Modal window showing chip slot configuration, `STEREO: ON/OFF`, `RESET RACK`, per-chip memory-mapped register layout, and `.rslab` rack header preview.
- **SAVE...**: Unified extension-based save/export (`.rslab` script, `.sid` PSID v2, `.wav` 44.1 kHz stereo audio, `.asm` 6502 disassembly) with overwrite confirmation.

## Build & Run

```bash
make run
```

Requires `clang` and `SDL2` (`pkg-config --cflags --libs sdl2`).

## In-GUI `CMD>` Console & `POKE` Examples

Click the `CMD CONSOLE` box at the bottom of the window (or press `Enter`, `:`, `/`, or `Tab`) to type commands or inline `RSLAB Script` statements. Addresses accept C64 hex (`$D404`), C hex (`0xD404`), C64 decimal (`54276`), or register offsets (`0`–`32`):

```text
poke $D418 $0F      # Max master volume (15)
poke $D401 $1C      # Voice 1 frequency high byte
poke $D404 $21      # Voice 1 Sawtooth ($20) + Gate ON ($01)
poke 54276, 33      # Same thing in classic C64 BASIC decimal!
poke $D404 $20      # Gate OFF (triggers Release)
```

## Stereo Setting & Panning

- **Toggle Stereo / Mono**:
  - Open **RACK** and click **STEREO: ON/OFF**, or
  - Type `stereo on` / `stereo off`, or `poke $D420 1` / `poke $D420 0`.
- **Per-Voice Panning**:
  - Drag the **PAN** slider on any voice card, or
  - Type `pan 1 left` / `pan 2 center` / `pan 3 right` (or `0`–`255`), or
  - `poke $D41D $00` (Voice 1 Left), `poke $D41E $80` (Voice 2 Center), `poke $D41F $FF` (Voice 3 Right).

## Register Map (`$D400`–`$D420`)

| Address | Offset | Register | Description |
|---|---|---|---|
| `$D400`–`$D406` | `00`–`06` | Voice 1 | Freq Lo, Freq Hi, PW Lo, PW Hi (4-bit), Control, AD, SR |
| `$D407`–`$D40D` | `07`–`0D` | Voice 2 | Freq Lo, Freq Hi, PW Lo, PW Hi (4-bit), Control, AD, SR |
| `$D40E`–`$D414` | `0E`–`14` | Voice 3 | Freq Lo, Freq Hi, PW Lo, PW Hi (4-bit), Control, AD, SR |
| `$D415`–`$D416` | `15`–`16` | Filter Cutoff | 11-bit cutoff (`$D415` bits 0–2 = Lo, `$D416` = Hi) |
| `$D417` | `17` | Filter Res/Route | Bits 4–7 = Resonance (0–15), Bits 0–2 = Route V1/V2/V3 |
| `$D418` | `18` | Mode / Volume | Bits 0–3 = Vol, `$10`=LP, `$20`=BP, `$40`=HP, `$80`=3-Off |
| `$D41B`–`$D41C` | `1B`–`1C` | OSC3 / ENV3 | Read-only Voice 3 oscillator & envelope output |
| `$D41D`–`$D41F` | `1D`–`1F` | V1–V3 Pan | `0` (`$00`) = Left, `128` (`$80`) = Center, `255` (`$FF`) = Right |
| `$D420` | `20` | Stereo Ctrl | Bit 0 (`$01`): `1` = Stereo ON, `0` = Mono |

## Keyboard Shortcuts (GUI)

- `Z S X D C V G B H N J M` — Lower octave (`C3`–`B3`)
- `Q 2 W 3 E R 5 T 6 Y 7 U` — Upper octave (`C4`–`B4`)
- `F1` / `F2` / `F3` — Select active keyboard voice (1–3)
- `F5` / `F6` / `F7` — Switch mode (`PLAYER` / `ANALYSIS` / `CREATE`)
- `Space` — Play / Pause loaded script (or start built-in demo)
- `Enter` / `:` / `/` / `Tab` — Focus in-window `CMD>` bar (`Esc` to unfocus)
