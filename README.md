# GlitchPedal - Multi-Effects Guitar Pedal for Daisy Seed

**Status:** ✅ Fully working, deployed to hardware
**Platform:** Daisy Seed (STM32H750IB)
**Flash Usage:** 162KB in QSPI flash (2% of 8MB available)
**Memory Usage:** 1.98MB SDRAM (3% of 64MB)

## Overview

GlitchPedal is a sophisticated multi-effects processor featuring 8 distinct effects:
1. **Bypass** - Clean pass-through
2. **Overdrive** - Warm tube-like distortion
3. **Reverb** - Lush algorithmic reverb (ReverbSc)
4. **Chorus** - Rich modulation effect
5. **Delay** - Up to 2 seconds stereo delay
6. **Pitch Shift** - Real-time pitch shifting (±1 octave) using FFT phase vocoder
7. **Spectral Freeze** - Freeze the current spectrum
8. **Drone** - Infinite sustain with harmonic accumulation

## Hardware Requirements

- Daisy Seed development board
- 3 potentiometers (mix, parameter 1, parameter 2)
- 1 momentary footswitch (effect selector)
- Optional: SSD1306 OLED display (128x64, I2C)

## Pin Configuration

```
Potentiometers:
  - Mix/Dry-Wet: A0 (seed::A0)
  - Parameter 1: A1 (seed::A1)
  - Parameter 2: A2 (seed::A2)

Footswitch:
  - Effect Selector: D13 (PB7)

Display (optional):
  - SCL: D11 (PB8)
  - SDA: D12 (PB9)
  - Address: 0x3C
```

## Build Instructions

### Prerequisites

```bash
# Ensure libDaisy and DaisySP-LGPL are installed
cd ~/DaisyExamples/libDaisy
make
cd ~/DaisyExamples/DaisySP/DaisySP-LGPL
make
```

### One-Time Setup: Create Assembly Symlink

```bash
cd ~/DaisyExamples/libDaisy/Drivers/CMSIS/DSP/Source/TransformFunctions
ln -s arm_bitreversal2.S arm_bitreversal2.s
```

### Build and Upload

```bash
cd ~/Documents/neworganization/embedded-audio/GlitchPedal
make clean
make
```

### First-Time Upload (Install Bootloader)

If you haven't used QSPI flash before on this Daisy:

```bash
# Put Daisy in DFU mode (hold BOOT, press RESET, release BOOT)
make program-boot
# Wait 3 seconds for reboot
make program-dfu
```

### Subsequent Uploads

```bash
# Put Daisy in DFU mode
make program-dfu
```

## Technical Details

### QSPI Flash Configuration

This project uses QSPI flash due to code size exceeding the 128KB internal flash limit. Key configuration:

**Makefile settings:**
```makefile
APP_TYPE = BOOT_QSPI
OPT = -O3
```

**Memory usage:**
- Internal flash: 0% (bootloader only)
- QSPI flash: 162KB / 8MB (2%)
- SRAM: 33.7KB / 512KB (6.4%)
- SDRAM: 1.98MB / 64MB (3%)

### FFT Processing

The pitch shift, spectral freeze, and drone effects use a 1024-point FFT with 75% overlap (hop size 256). FFT processing runs in the main loop (non-real-time) while audio callback remains ultra-lean.

**FFT parameters:**
- Size: 1024 samples
- Hop size: 256 samples (75% overlap)
- Window: Hann
- Sample rate: 48kHz
- Processing rate: ~187 frames/second

### Real-Time Safety

The audio callback is optimized for minimal CPU usage:
- Block size: 4 samples (ultra-low latency)
- Sample rate: 48kHz
- Callback rate: 12kHz (inaudible)
- No blocking operations in audio thread
- FFT processing deferred to main loop
- Controls updated at 100Hz (non-blocking ADC)
- Display updated at 10Hz

### CMSIS DSP Integration

Required source files (all included in Makefile):
```
arm_rfft_fast_init_f32.c
arm_rfft_fast_f32.c
arm_cfft_f32.c
arm_cfft_radix8_f32.c
arm_bitreversal.c
arm_common_tables.c
arm_const_structs.c
arm_bitreversal2.s (assembly)
```

## Effect Parameters

### Overdrive
- **Mix:** Dry/wet blend
- **Parameter 1:** Drive amount (distortion intensity)
- **Parameter 2:** Tone (currently unused)

### Reverb
- **Mix:** Dry/wet blend
- **Parameter 1:** Decay time (feedback amount)
- **Parameter 2:** Damping (low-pass filter cutoff)

### Chorus
- **Mix:** Dry/wet blend
- **Parameter 1:** LFO rate (modulation speed)
- **Parameter 2:** LFO depth (modulation intensity)

### Delay
- **Mix:** Dry/wet blend
- **Parameter 1:** Delay time (100 samples to 2 seconds)
- **Parameter 2:** Feedback amount

### Pitch Shift
- **Mix:** Dry/wet blend
- **Parameter 1:** Pitch ratio (0.5 to 2.0, ±1 octave)
- **Parameter 2:** Formant preservation (currently unused)

### Spectral Freeze
- **Mix:** Dry/wet blend
- **Parameter 1:** Freeze on/off (>50% = freeze)
- **Parameter 2:** Blend control

### Drone
- **Mix:** Dry/wet blend
- **Parameter 1:** Decay rate (how fast harmonics fade)
- **Parameter 2:** Harmonic balance (currently unused)

## Performance

- CPU usage: <50% at 48kHz with all effects
- Latency: ~83μs (4 samples at 48kHz)
- No audio glitches or dropouts
- Smooth real-time parameter changes

## Code Architecture

```
GlitchPedal.cpp (607 lines)
├── Hardware Configuration (pins, constants)
├── Global State (effects, buffers)
├── FFT Processing (ProcessFFTFrame)
├── Audio Callback (ultra-optimized)
├── Display & Control (UpdateDisplay, ReadControls)
└── Main Loop (FFT, control updates, display)
```

### Memory Placement

```cpp
// Fast RAM for frequently accessed data
float potValues[3];
Effect currentEffect;

// SDRAM for large buffers
SDRAM float delayBufferL[96000];
SDRAM float delayBufferR[96000];
SDRAM float fftInput[1024];
SDRAM float fftOutput[2048];
SDRAM float inputRing[2048];
SDRAM float outputRing[2048];
SDRAM ReverbSc reverb;  // ~650KB
```

## Troubleshooting

### Build Errors

**Error:** `region 'FLASH' overflowed by XXXXX bytes`
- **Solution:** Verify `APP_TYPE = BOOT_QSPI` is in Makefile

**Error:** `undefined reference to arm_radix8_butterfly_f32`
- **Solution:** Add missing CMSIS DSP source file (arm_cfft_radix8_f32.c)

**Error:** `undefined reference to arm_bitreversal_32`
- **Solution:** Add assembly file and create symlink (see one-time setup)

### Upload Errors

**Error:** `dfu-util: Last page at 0x90067983 is not writeable`
- **Solution:** Flash Daisy bootloader first with `make program-boot`

**Error:** Device not found
- **Solution:** Put Daisy in DFU mode (BOOT+RESET sequence)

### Runtime Issues

**No audio output:**
- Check: Are input/output cables connected?
- Check: Is effect set to bypass? (footswitch cycles through effects)
- Check: Is mix pot turned up?

**Crackling/glitching audio:**
- This shouldn't happen with proper QSPI configuration
- Check: Is SDRAM properly configured in hardware?
- Try: Power cycle the device

**Display not working:**
- Display is optional - pedal works without it
- Check: I2C connections (SCL, SDA, GND, 3.3V)
- Check: I2C address (default 0x3C)

## Future Enhancements

Potential additions:
- MIDI control for parameter automation
- Preset storage in QSPI flash
- Additional effects (flanger, phaser, bit crusher)
- Stereo width control
- CV inputs for modulation
- USB audio interface mode

## Dependencies

- libDaisy: ~/DaisyExamples/libDaisy
- DaisySP: ~/DaisyExamples/DaisySP
- DaisySP-LGPL: ~/DaisyExamples/DaisySP/DaisySP-LGPL

## License

Code uses libDaisy (MIT), DaisySP (MIT), DaisySP-LGPL (LGPL 2.1), and CMSIS DSP (Apache 2.0).

## References

- [Daisy Seed Documentation](https://electro-smith.github.io/libDaisy/)
- [DaisySP Library](https://electro-smith.github.io/DaisySP/)
- [CMSIS DSP Library](https://arm-software.github.io/CMSIS_5/DSP/html/index.html)
- Knowledge base: ~/EMBEDDED_KNOWLEDGE_BASE.md (section on QSPI flash)

---

**Built with:** libDaisy, DaisySP-LGPL, CMSIS DSP, ARM Cortex-M7
**Author:** glitches
**Date:** 2025-12-06
