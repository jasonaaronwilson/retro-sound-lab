# Retro Sound Lab — Source Architecture

`retro-sound-lab` is a C11 / SDL2 multi-chip retro sound synthesizer with a live graphical UI, a concurrent terminal REPL, and a Verilog/C-inspired timed scripting language (`.rslab`).

## Data Flow Overview

```text
  Terminal (cli.c) ─┐
                    ├─► SoundRack (rack.c) ──► SDL2 Audio Callback (main.c)
  SDL2 GUI (gui.c) ─┤     ├─ SidChip (sid.c)
  .rslab / .sid     │     └─ YmChip  (ym.c)
   (script.c /      │
    fileio.c +      └─► GUI Oscilloscope & 512-pt FFT Spectrum (gui.c)
    cpu6502.c)
```

All mutations to `SoundRack` and `SoundScript` are synchronized with a single `SDL_mutex`.

## Files in `src/`

- **[main.c](file:///home/jawilson/src/retro-sound-lab/src/main.c)** — Application entry point, version constant (`RETRO_SOUND_LAB_VERSION`), SDL2 audio/video initialization, audio callback (`script_tick` + `rack_render_stereo`), main event/render loop, and clean thread-joined shutdown.
- **[rack.h](file:///home/jawilson/src/retro-sound-lab/src/rack.h), [rack.c](file:///home/jawilson/src/retro-sound-lab/src/rack.c)** — Multi-chip audio rack (`SoundRack`) managing up to 8 chips (`SID`, `YM2612`, `YM2608`) with `LEFT`/`RIGHT`/`MONO` routing, unified global voice indexing (`v1`–`v24`), non-destructive per-voice software mute, `rack_silence_all()`, and the mixed stereo oscilloscope ring buffer.
- **[sid.h](file:///home/jawilson/src/retro-sound-lab/src/sid.h), [sid.c](file:///home/jawilson/src/retro-sound-lab/src/sid.c)** — MOS 6581/8580 SID chip emulator (`$D400`–`$D41C` + stereo extensions `$D41D`–`$D420`): 3 voices with 24-bit phase accumulators, Triangle/Saw/Pulse/LFSR-Noise/combined waveforms, Hard Sync, Ring Modulation, 16-level ADSR, and a 2x-oversampled 2-pole State-Variable Filter.
- **[ym.h](file:///home/jawilson/src/retro-sound-lab/src/ym.h), [ym.c](file:///home/jawilson/src/retro-sound-lab/src/ym.c)** — Yamaha OPN2 (`YM2612`, 6 × 4-op FM channels) and OPNA (`YM2608`, 6 FM + 3 SSG square/noise channels) synthesizer with 8 FM algorithms, `OP1` feedback, register-level `ym_poke`/`ym_peek`, and abstracted frequency/waveform/ADSR helpers.
- **[script.h](file:///home/jawilson/src/retro-sound-lab/src/script.h), [script.c](file:///home/jawilson/src/retro-sound-lab/src/script.c)** — `.rslab` language parser, document model (`SoundScript`), and sample-accurate scheduler: supports chip/rack configuration, human-readable bitfield assignments, `beat(N) +/- milli(MS)` time expressions, `script_seek()`, built-in chip demos, and `.rslab` serialization (`script_save_rslab()`).
- **[cpu6502.h](file:///home/jawilson/src/retro-sound-lab/src/cpu6502.h), [cpu6502.c](file:///home/jawilson/src/retro-sound-lab/src/cpu6502.c)** — MOS 6502 CPU emulator with 64 KB C64 memory map, official + common undocumented opcodes, and `$D400`–`$D7FF` write hooks so HVSC `.sid` machine-code routines can be executed and traced.
- **[fileio.h](file:///home/jawilson/src/retro-sound-lab/src/fileio.h), [fileio.c](file:///home/jawilson/src/retro-sound-lab/src/fileio.c)** — File import/export: 3-pass HVSC `.sid` (PSID/RSID) importer with `IrFrame` dead-assignment elimination (`sidfile_import_to_rslab()`), PSID v2 `.sid` exporter with embedded 6502 player (`sidfile_export_from_script()`), and offline 44.1 kHz 16-bit stereo PCM `.wav` exporter (`sidfile_export_wav()`).
- **[cli.h](file:///home/jawilson/src/retro-sound-lab/src/cli.h), [cli.c](file:///home/jawilson/src/retro-sound-lab/src/cli.c)** — Shared command dispatcher (`cli_execute()`) used by both the terminal `stdin` REPL thread (with `select()` polling for clean exit) and the in-window `CMD>` console.
- **[gui.h](file:///home/jawilson/src/retro-sound-lab/src/gui.h), [gui.c](file:///home/jawilson/src/retro-sound-lab/src/gui.c)** — SDL2 graphical interface: transport & document scrubber bar, stereo/mono oscilloscope, 512-point FFT frequency spectrum analyzer, 3-voice bank cards with `MUTE` toggles, live register/channel map, 5-line `CMD>` console, and modal Load (`*.rslab`/`*.sid`) and Save/Export (`*.rslab`/`*.sid`/`*.wav`) dialogs.
- **[font8x8.h](file:///home/jawilson/src/retro-sound-lab/src/font8x8.h)** — Embedded 8×8 ASCII bitmap font so the SDL2 GUI renders crisp retro text with zero external font dependencies.
