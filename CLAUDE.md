# CLAUDE.md

This file provides guidance to Claude Code (claude.ai/code) when working with code in this repository.

## Project Overview

Multi-effects guitar pedal firmware for Daisy Seed with OLED display. Implements real-time audio effects including traditional effects (overdrive, reverb, chorus, delay) and spectral effects (pitch shifting, spectral freeze, drone machine) using ARM CMSIS-DSP FFT.

## Build & Upload Commands

```bash
# Build only
./build.sh
# or: make clean && make -j$(nproc)

# Upload only (requires DFU mode: hold BOOT, press RESET, release BOOT)
./upload.sh
# or: make program-dfu

# Build and upload in one step
./build-and-upload.sh

# Clean build artifacts
./clean.sh
# or: make clean
```

## Dependencies

**Required Libraries:**
- libDaisy: `/home/glitches/DaisyExamples/libDaisy`
- DaisySP: `/home/glitches/DaisyExamples/DaisySP`

These paths are hardcoded in the Makefile and must exist. The build system includes `$(LIBDAISY_DIR)/core/Makefile` which provides ARM GCC toolchain configuration and DFU upload targets.

## Architecture

### Memory Layout Strategy

Critical for real-time audio performance on STM32H750:

- **DTCMRAM (fast)**: FFT buffers, ring buffers, spectral data, all audio-rate processing
  - Use `DTCM` macro: `DTCM float buffer[SIZE];`
  - 128KB total, lowest latency

- **SDRAM (large, slower)**: Delay line buffers (~176KB total for 2-second stereo delay)
  - Use `SDRAM` macro: `SDRAM float delayBuffer[88200];`
  - Only for large buffers that don't fit in fast RAM

### Audio Processing Architecture

**Dual-path design:**

1. **Time-domain effects** (FX_BYPASS, FX_OVERDRIVE, FX_REVERB, FX_CHORUS, FX_DELAY):
   - Process directly in `AudioCallback()`
   - 44.1kHz sample rate, 4-sample block size (ultra-low latency)
   - Use DaisySP effect classes

2. **Spectral effects** (FX_PITCH_SHIFT, FX_SPECTRAL_FREEZE, FX_DRONE):
   - FFT size: 1024 samples
   - Hop size: 256 samples (75% overlap)
   - Audio callback writes to `inputRing[]`, reads from `outputRing[]`
   - Main loop calls `ProcessFFTFrame()` when `fftProcessingNeeded` flag is set
   - Uses ARM CMSIS-DSP `arm_rfft_fast_f32()` for performance
   - Phase vocoder technique for pitch shifting
   - Hann windowing with overlap-add reconstruction

**Why FFT in main loop?** FFT processing (1024-point) is too expensive for audio interrupt context. The ring buffer + flag pattern allows FFT to run in main loop without blocking audio.

### Effect Parameter System

Parameters updated at control rate (100Hz) in main loop, not audio rate:
- `effectMix`: Wet/dry blend (0-1)
- `effectParam1`: Effect-specific parameter 1
- `effectParam2`: Effect-specific parameter 2

`UpdateEffectParams()` maps generic parameters to effect-specific settings (e.g., param1 → reverb feedback, chorus LFO rate, pitch shift ratio, etc.).

### Display System

SSD1306 128x64 OLED on I2C_1:
- SCL: Pin D11 (PB8)
- SDA: Pin D12 (PB9)
- I2C address: 0x3C
- Update rate: 10Hz (to minimize CPU usage)

Display shows current effect name, mix level, and two effect parameters with dynamic labels.

## Critical Implementation Details

### Optimization Settings

`OPT = -O3` in Makefile is required for real-time performance. Lower optimization will cause audio glitches.

### Effect Switching

Currently hardcoded to `FX_BYPASS` on startup. Effect switching via footswitch/button is TODO (see lines 469-471 in GlitchPedal.cpp).

### ADC Control

Potentiometer reading is stubbed out (lines 464-466). When implementing:
- Use hardware's ADC to read 3+ pots for mix/param1/param2
- Read at control rate (100Hz), not audio rate
- Map ADC range (0-1) to parameter ranges in `UpdateEffectParams()`

### Spectral Effect Details

- **Pitch Shift**: Phase vocoder with bin resampling, ratio 0.5-2.0 (octave down to octave up)
- **Spectral Freeze**: Captures magnitude/phase snapshot, evolves phase for natural sound
- **Drone**: Magnitude accumulator with decay, creates infinite sustain/resonance

## Common Development Tasks

When adding new effects:
1. Add enum value to `Effect` enum
2. Add effect name to `effectNames[]` array
3. Add parameter labels to `param1Names[]` and `param2Names[]`
4. Add case in `AudioCallback()` switch statement
5. Add parameter mapping in `UpdateEffectParams()`
6. If spectral effect (needs FFT), add case in `ProcessFFTFrame()`

When modifying FFT parameters:
- Changing `FFT_SIZE` affects latency and frequency resolution
- Changing `HOP_SIZE` affects overlap percentage and processing frequency
- Ensure `HOP_SIZE` divides evenly into audio block processing
- Update window gain calculation if changing overlap

## Hardware Notes

Audio I/O uses Daisy Seed's built-in WM8731 codec (default configuration). Input/output jacks connect to codec's line in/out.

Current audio settings: 44.1kHz sample rate (CD quality), 4-sample blocks (~90μs latency).

**FFT Processing Timing:**
- Hop size: 256 samples = 5.8ms at 44.1kHz
- FFT must complete within 5.8ms to avoid buffer overflow
- Ring buffer provides 42.6ms of buffering headroom
