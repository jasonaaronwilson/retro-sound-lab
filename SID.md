# The MOS 6581/8580 SID Chip (and Stereo SID+ in Retro Sound Lab)

The **SID** (**Sound Interface Device**, MOS 6581 / 8580) is the 3-voice synthesizer chip designed by Bob Yannes for the **Commodore 64** (1982). Unlike simpler 8-bit square-wave/beep chips of its era, the SID combined digital oscillators and envelopes with a programmable analog multimode filter—giving the C64 its unmistakable warm, punchy, and expressive sound.

To a programmer, the SID is memory-mapped at **`$D400`–`$D41C`** (`54272`–`54300` in decimal). Making sound is just a matter of `POKE`-ing bytes into its 29 hardware registers. **Retro Sound Lab** implements this classic register map and adds 4 stereo registers at **`$D41D`–`$D420`**.

---

## 1. Architecture Overview

- **3 Independent Voices**: Voice 1 (`$D400`–`$D406`), Voice 2 (`$D407`–`$D40D`), Voice 3 (`$D40E`–`$D414`).
- **4 Waveforms per Voice**: Triangle, Sawtooth, Pulse (variable duty cycle), and 23-bit LFSR Noise—plus combined waveforms when multiple bits are set at once.
- **Cross-Voice Modulation**: Hard Sync and Ring Modulation between voices (`1←3`, `2←1`, `3←2`).
- **Per-Voice ADSR Envelope**: Hardware Attack, Decay, Sustain, Release (4 bits each, `0`–`15`).
- **1 Shared Multimode Filter**: Low-Pass (LP), Band-Pass (BP), High-Pass (HP), 11-bit cutoff, 4-bit resonance, and per-voice routing.
- **Master Volume**: 4-bit (`0`–`15`) in `$D418`.

---

## 2. Per-Voice Registers (7 Bytes per Voice)

Each voice has the exact same 7-register layout:
- **Voice 1**: `$D400`–`$D406` (`54272`–`54278`)
- **Voice 2**: `$D407`–`$D40D` (`54279`–`54285`)
- **Voice 3**: `$D40E`–`$D414` (`54286`–`54292`)

| Offset | Register | Bits | Description |
|---|---|---|---|
| `+0` | **FREQ LO** | `7..0` | Low byte of 16-bit frequency word |
| `+1` | **FREQ HI** | `7..0` | High byte of 16-bit frequency word |
| `+2` | **PW LO** | `7..0` | Low byte of 12-bit Pulse Width (`0`–`4095`) |
| `+3` | **PW HI** | `3..0` | Upper 4 bits of Pulse Width (`$0800` = 50% square) |
| `+4` | **CONTROL** | `7..0` | Waveforms, Test, Ring Mod, Sync, Gate (see below) |
| `+5` | **ATTACK / DECAY** | `7..4` / `3..0` | High nibble = Attack (`0`–`15`), Low nibble = Decay (`0`–`15`) |
| `+6` | **SUSTAIN / RELEASE** | `7..4` / `3..0` | High nibble = Sustain (`0`–`15`), Low nibble = Release (`0`–`15`) |

### Pitch / Frequency Formula
The SID uses a 24-bit phase accumulator clocked at the system clock ($\approx 985{,}248\text{ Hz}$ on PAL, $1{,}022{,}727\text{ Hz}$ on NTSC). The output frequency is:

$$f_{\text{out}} = \frac{\text{FreqWord} \times f_{\text{clk}}}{2^{24}}$$

Conversely, for a desired pitch in Hz (using PAL clock):

$$\text{FreqWord} = \text{round}\left(\frac{f_{\text{out}} \times 16{,}777{,}216}{985{,}248}\right)$$

For example, **A4 (440 Hz)** $\approx 7493$ (`$1D45`), so `FREQ LO = $45` and `FREQ HI = $1D`.

### Control Register (`+4`: `$D404`, `$D40B`, `$D412`)

| Bit | Hex | Name | Effect |
|---|---|---|---|
| `0` | `$01` | **GATE** | `1` = Trigger Attack→Decay→Sustain; `0` = Trigger Release |
| `1` | `$02` | **SYNC** | Hard-sync this voice's phase to the previous voice |
| `2` | `$04` | **RING** | Ring-modulate Triangle wave with previous voice |
| `3` | `$08` | **TEST** | Holds oscillator at 0 while set (resets phase) |
| `4` | `$10` | **TRI** | Enable Triangle waveform |
| `5` | `$20` | **SAW** | Enable Sawtooth waveform |
| `6` | `$40` | **PULSE** | Enable Pulse (square/rectangle) waveform |
| `7` | `$80` | **NOISE** | Enable 23-bit LFSR Noise generator |

> **Tip:** To hear a note, you must set **at least one waveform bit** *and* the **GATE bit** (`$01`), plus set a non-zero **ADSR** and **Master Volume** (`$D418`). For example, `$21` = Sawtooth (`$20`) + Gate (`$01`).

### ADSR Rates (`+5` and `+6`)
Each nibble (`0`–`15`) selects an Attack time (`2 ms` up to `8 s`) or Decay/Release time (`6 ms` up to `24 s`). Sustain (`0`–`15`) sets the held volume level while `GATE = 1`.
- Snappy percussive hit: `AD = $04`, `SR = $03` (0 sustain, quick decay/release).
- Organ/lead: `AD = $06`, `SR = $A4`.
- Slow pad: `AD = $88`, `SR = $C9`.

---

## 3. Shared Filter & Volume (`$D415`–`$D418`)

| Address | Register | Bits | Description |
|---|---|---|---|
| `$D415` | **FC LO** | `2..0` | Low 3 bits of 11-bit Filter Cutoff (`0`–`2047`) |
| `$D416` | **FC HI** | `7..0` | High 8 bits of 11-bit Filter Cutoff |
| `$D417` | **RES / FILT** | `7..4` / `2..0` | High nibble = Resonance (`0`–`15`); Bits 0–2 = Route V1/V2/V3 through filter |
| `$D418` | **MODE / VOL** | `7..4` / `3..0` | Bits 0–3 = Master Volume (`0`–`15`); `$10`=LP, `$20`=BP, `$40`=HP, `$80`=3-OFF |

- **Filter Routing (`$D417` bits 0–2)**: A voice only goes through the filter if its bit is `1` (`$01`=V1, `$02`=V2, `$04`=V3). Otherwise it goes straight to the output.
- **3-OFF (`$D418` bit 7, `$80`)**: Disconnects Voice 3 from the direct audio output. Classic C64 composers used this so Voice 3 could silently act as a Ring Mod / Hard Sync modulator or have its `OSC3`/`ENV3` registers read by software as an LFO!

---

## 4. Read-Only Registers (`$D419`–`$D41C`)

On real C64 hardware, `$D419`–`$D41C` are read-only:
- `$D419` / `$D41A`: **POTX / POTY** (paddle analog-to-digital inputs).
- `$D41B`: **OSC3** — current 8-bit output of Voice 3's oscillator (great for random numbers when Voice 3 is set to Noise!).
- `$D41C`: **ENV3** — current 8-bit output of Voice 3's ADSR envelope.

---

## 5. Stereo Extensions in Retro Sound Lab (`$D41D`–`$D420`)

The original SID chip was mono. In **Retro Sound Lab**, registers `$D41D`–`$D420` add stereo control:

| Address | Offset | Register | Description |
|---|---|---|---|
| `$D41D` | `29` | **V1 PAN** | Voice 1 pan: `$00` (0) = Left, `$80` (128) = Center, `$FF` (255) = Right |
| `$D41E` | `30` | **V2 PAN** | Voice 2 pan: `$00` (0) = Left, `$80` (128) = Center, `$FF` (255) = Right |
| `$D41F` | `31` | **V3 PAN** | Voice 3 pan: `$00` (0) = Left, `$80` (128) = Center, `$FF` (255) = Right |
| `$D420` | `32` | **STEREO** | Bit 0 (`$01`): `1` = Stereo ON, `0` = Mono (identical L/R mix) |

---

## 6. Hands-On `POKE` Recipes

You can type these directly into the `SID>` terminal prompt or the in-window `CMD>` bar:

### Classic Sawtooth Note (Voice 1)
```text
poke $D418 $0F      # Max volume (15)
poke $D405 $06      # Attack=0, Decay=6
poke $D406 $A4      # Sustain=10, Release=4
poke $D400 $45      # Freq Lo for A4 (440 Hz)
poke $D401 $1D      # Freq Hi for A4 (440 Hz)
poke $D404 $21      # Sawtooth ($20) + Gate ON ($01)
```
To release the note:
```text
poke $D404 $20      # Gate OFF (triggers Release)
```

### Resonant Low-Pass Bassline
```text
poke $D400 $D1      # Freq Lo for A2 (110 Hz)
poke $D401 $07      # Freq Hi for A2
poke $D405 $05      # Snappy Attack=0, Decay=5
poke $D406 $84      # Sustain=8, Release=4
poke $D416 $40      # Low filter cutoff
poke $D417 $91      # Resonance=9, Route Voice 1 through filter
poke $D418 $1F      # Low-Pass ($10) + Volume 15 ($0F)
poke $D404 $21      # Sawtooth + Gate ON
```

### Stereo Panning Experiment
```text
poke $D420 $01      # Ensure Stereo is ON
poke $D41D $00      # Pan Voice 1 hard Left
poke $D41F $FF      # Pan Voice 3 hard Right
```
Now play Voice 1 and Voice 3 together (`note 1 C4`, `note 3 G4`) and watch the Cyan (L) and Magenta (R) oscilloscope traces separate!
