# ALVA // UTOPOTRONIK

**Quantum Frequency & Audiovisual Performance Instrument**  
*Engineered by Utopotronik Industrial Acoustic Lab — Open Source (MPL-2.0)*

> *"Recovered from a deep-subsurface acoustic anomaly, the ALVA artifact does not generate music—it translates physical pressure, Euclidean time-lattices, and xenoharmonic interference into audible matter."*  
> — Read the full archival dossier in **[LORE.md](LORE.md)**

- **Web Emulator, Firmware Installer & USB-C Sample Loader:** [utopotronik.github.io/FM-1_Base_ALVA](https://github.io)
- **Source Repository:** [https://github.com](https://github.com)

---

## The Alien Artifact (Lore & Design Philosophy)

Every hardware and software incarnation of **ALVA** is modeled after a recovered non-terrestrial acoustic monolith documented in **[LORE.md](LORE.md)**. Instead of traditional subtractive synthesis or linear piano-roll sequencing, ALVA operates across **4 parallel physical strata** driven by hardware electrical entropy (Von Neumann extractor + Markov chains):

1. **Band 1 — SUB-BASS:** Physical sub-harmonic generator (22–52 Hz) with sub-octave reinforcement, 808/Alva Noto pitch-drop transient, and Euclidean/Markov pulse engine (`DENSITY`, `RATE DIV`, `PUNCH`, `CHAOS`).
2. **Band 2 — CLICK-FX:** Resonant FM micro-impulses, electrostatic clicks, and sample-rate decimation.
3. **Band 3 — GRANULAR:** 12-grain real-time granular processor with 240px waveform display, moving playhead, 2D grain cloud, and 8 memory slots (`A1–A4` synthetic + `B1–B4` user WAV/MP3 via USB-C SysEx).
4. **Band 4 — SCALE / SINE-L/R:** Stereo phase-offset sine and harmonic bell engine with a global 16-scale quantizer (*Chromatic, Minor Pentatonic, Sakamoto, Hirajoshi, In-Sen, Natural Minor, Dorian, Phrygian, Mixolydian, Lydian Dominant, Bhairav, Todi, Whole Tone, Just Intonation, Bohlen-Pierce, Slendro*) routing both internal audio and 5-channel MIDI / 6-voice MPE (±48 semitones).

### Master FX, Dual Display & 13-Language Glyph Renderer
- **Tape Delay & VOID Blackhole Reverb:** Per-band sends (`EDIT x2 -> OUT`) feeding a modulated tape delay and 8-line FDN spatial reverb (`GRAVITY`, `SIZE`, `MOD DEPTH`, `MIX`) with natural decay tails on `STOP` and `QUANTUM LOCK` freeze on `ARP`.
- **Dual Display (`SEL + HOME`):** Instantly toggles between the **16-Step Euclidean Geometric Circle** (`EUCLIDEAN`) and the **Live Master Oscilloscope** (`WAVEFORM`).
- **13 Languages & Native `8x10` Glyph Renderer (`ON + SEL` at boot or `ENV x3 -> GLOBAL -> K4 LANG`):** Supports 4 Latin languages (*English, Italiano, Deutsch, Español*) and 9 native bitmap glyph sets (*Nihongo, Zhongwen, Hanguel, Russkiy, Devanagari, Norse Runes, Klingon, Vulcan, Dune*).

---

## Ecosystem Roadmap

1. **ALVA FM-1 Reference Firmware (`app/`):** Portable hardware firmware for M-VAVE FM-1 (`.fwsc` and iOS RemoteFM1 `.rfm1` packages) + WebAssembly browser emulator (`docs/`).
2. **ALVA for iPadOS / iOS (`ipad/`):** Native SwiftUI application sharing the exact C DSP core (`app/drone_dsp.c`), 120fps Metal shader visualizer, and bidirectional CoreMIDI over USB-C.
3. **ALVA Tactile Controller (Raspberry Pi Pico 2W):** Boutique physical controller inspired by the recovered artifact, featuring rotary encoders, tactile switches, OLED telemetry, and USB-C / BLE-MIDI.
4. **ALVA Flagship Monolith (Raspberry Pi 5):** Standalone hardware instrument with studio-grade audio outputs, direct HDMI vector/shader visual output, and 5-pin DIN MIDI IN/OUT.

---

## Building & Credits

Built on `fm1-base` and `felucca-bsp` (derived from *Felucca* by Leo Kuroshita / Hügelton Instruments, and *ALVA* by Utopotronik Industrial Acoustic Lab). Licensed under **MPL-2.0** (see [LICENSE](LICENSE)).

```sh
./build.sh --host          # Build host simulator
sh tests/run_tests.sh      # Run automated test suite
./build.sh                 # Build FM-1 firmware (.fwsc) via JieLi AC79 toolchain
```
