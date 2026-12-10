# Acoustics, Psychoacoustics, and Dynamics in Retro Sound Lab

(This is an AI generated document.)

When every voice in a chiptune arrangement runs at `vol = MAX_VOLUME`
(`15`) with `sustain = SUS_MAX` (`15`), songs sound **flat, fatiguing,
and overcrowded**: quiet phrases and climaxes have the same energy,
high notes pierce above the mix, and accompaniment buries the melody.

This guide explains the acoustic and psychoacoustic reasons behind
that behavior—and how to shape dynamics and timbre in `.rslab`
scripts.

---

## 1. Equal-Loudness Contours (Why High Notes Sound Louder)

Human hearing is **not** flat across frequency. Because of the ear
canal's natural resonance around **2–5 kHz** (described by the
Fletcher-Munson / ISO 226 equal-loudness contours):

- **Mid-high and high notes** (`C5`–`C7`, ~523 Hz–2093 Hz, plus their
    upper harmonics) sit right in our most sensitive hearing band and
    sound noticeably louder than midrange notes at the same amplitude.

- **Low bass notes** (`F1`–`C3`, ~44 Hz–130 Hz) require significantly
    more physical energy to sound equally loud.

**Mixing takeaway:**

- Pull **high voices** (SSG upper harmonies, bells, soprano doublings)
  down in sustain (`0`–`5`) and shorten their decay (`DEC_FAST` /
  `DEC_MED`).
- Give **bass / pedal voices** (`v2`, `v6`) solid sustain (`9`–`12`)
  or harmonic richness so the foundation stays audible without
  cranking master volume.

---

## 2. Pulse Width, RMS Energy, and Harmonic Balance

On the SID chip, a pulse wave's 12-bit `pw` (`$000`–`$FFF`) sets its
duty cycle $D \in (0, 1)$:

- **50% Square (`pw = $0800`)** has the **maximum RMS AC energy**
    ($\sqrt{D(1-D)} = 0.50$). All even harmonics ($2f, 4f, \dots$)
    cancel, concentrating energy into a strong fundamental and odd
    harmonics ($f, 3f, 5f, \dots$). It sounds full, loud, and
    authoritative—ideal for a **lead voice**.
- **30% Pulse (`pw = $04CC`)** drops RMS energy ($\sqrt{0.30 \times
    0.70} \approx 0.458$) and spreads energy across both even and odd
    harmonics, sounding thinner and brighter with less low-mid weight.
- **15–20% Narrow Pulse (`pw = $0266`–`$0333`)** drops RMS energy
    further ($\approx 0.36$–$0.40$), sitting cleanly behind a lead as
    an airy texture or arpeggio without masking the melody.

**Mixing takeaway:** Use near-50% pulse (`$0740`–`$0800`) for lead
  voices that need weight, and narrower pulse widths (`$0380`–`$0500`)
  for supporting parts.

---

## 3. Waveform Spectral Density & FM Feedback

Different waveforms carry very different amounts of upper-harmonic energy:

- **Triangle (`TRI`)**: Harmonics roll off steeply at **$-12\text{
    dB/octave}$** ($1/n^2$). Almost no energy reaches the 2–5 kHz
    sensitivity peak, so `TRI` sounds soft and warm—great for pads,
    alto harmonies, and sub-bass, but easily masked by `SAW` or
    `PULSE`.
- **Sawtooth (`SAW`)**: Harmonics roll off gently at **$-6\text{
    dB/octave}$** ($1/n$), packing dense energy into the 1–5 kHz
    band. At the same sustain level, `SAW` sounds markedly louder and
    brighter than `TRI`.
- **YM2608 / YM2612 FM (`fb`)**: Increasing feedback (`fb = 4..7`)
    adds dense high-frequency sidebands (brighter, louder); keeping
    `fb = 1..2` produces a mellow, pad-like tone that stays out of the
    lead's way.

## 4. Per-Voice Volume Shaping Without Per-Voice Volume Registers

The C64 SID has **no per-voice volume register**—only the global 4-bit
master volume (`vol = 0..15`). In `.rslab`, per-voice balance and
musical dynamics come from combining four tools:

1. **Role-Based `sustain` (`0..15`)**:
   - Avoid `SUS_MAX` (`15`) across all voices; if every voice stays at
     100% sustain, notes never breathe and 12 summed voices eat all
     headroom.
   - Typical hierarchy:
     - **Lead melody**: `sustain = 11..13`
     - **Bass / Pedal**: `sustain = 9..11`
     - **Choir / Pad harmony**: `sustain = 5..7`
     - **High chimes / Bells / SSG upper layer**: `sustain = 0..4`
         with `DEC_MED` / `DEC_FAST`
2. **Dynamic Master `vol` Automation**:
   - Leave headroom during verses (`vol = 11..12`), swell into
     climaxes (`vol = 15`), and taper down for quiet intros and
     endings (`vol = 9..10`).
3. **Pulse Width Contrast**:
   - Give the lead a fuller duty cycle (`$0780`) and supporting pulse
     parts narrower widths (`$0400`).
4. **SID Low-Pass Filter (`filter.mode = LP`)**:
   - Route warm accompaniment SID voices (e.g. `v2`, `v3`) through a
     gentle low-pass filter (`filter.cutoff = $0480`) while leaving
     the lead (`v1`) unfiltered so the melody naturally cuts through.
