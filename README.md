# Retro Sound Lab

This is a fun vibe-coded sound laboratory for retro computer sound
synthesis with a machine neutral scripting language based on time
triggers to power low-level bit mashing of simulated retro sound
chips. If you want to see what songs you could create on an imaginary
machine with 8 SID chips, you have come to the right place.

Support for loading ".sid" files from https://www.hvsc.c64.org/ has
been partially implemented and tested. (Tests against .wav output
hasn't been attempted yet.)

# AI Generated README.md follows

An 8-bit/16-bit retro sound synthesizer written in C (`clang`) and
**SDL2**, modeled after the **Commodore 64 MOS 6581/8580 SID** chip
(`$D400`–`$D41C`) with **Stereo extensions** (`$D41D`–`$D420`) and
more (you can have even more SID chips than a real machine if
desired). YM2608 and YM2612 has been experimentally added as well.

It runs **both text-based and graphical at the same time**:

- **Graphical (SDL2)**: Live stereo/mono oscilloscope, 3 voice panels
    (waveforms, ADSR bars, live envelope meter, stereo pan sliders),
    filter controls, preset buttons, live `$D400–$D420` hex register
    map, clickable 2-octave piano, and an in-window `CMD>` bar.

- **Text-based (Terminal REPL)**: Concurrent `SID>` prompt where you
    can `poke`, `peek`, `dump`, change notes/waveforms/ADSR/filters,
    toggle stereo, or play the built-in chiptune demo.

## Build & Run

```bash
make run
```

Requires `clang` and `SDL2` (`pkg-config --cflags --libs sdl2`).

## Classic `POKE` Examples

You can type commands in **either** the terminal `SID>` prompt or the
SDL2 window's `CMD>` bar (click it or press `Enter` / `:` / `/` /
`Tab`). Addresses accept C64 hex (`$D404`), C hex (`0xD404`), C64
decimal (`54276`), or register offsets (`0`–`32`):

```text
poke $D418 $0F      # Max master volume (15)
poke $D401 $1C      # Voice 1 frequency high byte
poke $D404 $21      # Voice 1 Sawtooth ($20) + Gate ON ($01)
poke 54276, 33      # Same thing in classic C64 BASIC decimal!
poke $D404 $20      # Gate OFF (triggers Release)
```

## Stereo Setting & Panning

- **Toggle Stereo / Mono**:
  - Click **STEREO: ON/OFF** in the GUI header, or
  - Type `stereo on` / `stereo off`, or
  - `poke $D420 1` (Stereo) / `poke $D420 0` (Mono).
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
- `Space` — Play / Stop built-in chiptune demo
- `Enter` / `:` / `/` / `Tab` — Focus in-window `CMD>` bar (`Esc` to unfocus)
