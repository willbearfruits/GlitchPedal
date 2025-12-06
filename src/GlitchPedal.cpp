#include "daisy_seed.h"
#include "daisysp.h"
#include "daisysp-lgpl.h"
#include "dev/oled_ssd130x.h"
#include "arm_math.h"

using namespace daisy;
using namespace daisysp;

//=============================================================================
// Hardware Pin Configuration
//=============================================================================

// ADC Pins for Potentiometers
constexpr dsy_gpio_pin POT_MIX_PIN = seed::A0;       // Mix/Dry-Wet control
constexpr dsy_gpio_pin POT_PARAM1_PIN = seed::A1;    // Effect parameter 1
constexpr dsy_gpio_pin POT_PARAM2_PIN = seed::A2;    // Effect parameter 2

// GPIO Pin for Footswitch
constexpr dsy_gpio_pin FOOTSWITCH_PIN = {DSY_GPIOB, 7};  // Pin D13 (PB7)

// Display I2C Configuration
constexpr uint8_t DISPLAY_I2C_ADDRESS = 0x3C;
constexpr dsy_gpio_pin DISPLAY_SCL_PIN = {DSY_GPIOB, 8};  // Pin D11 (PB8)
constexpr dsy_gpio_pin DISPLAY_SDA_PIN = {DSY_GPIOB, 9};  // Pin D12 (PB9)

//=============================================================================
// Configuration Constants
//=============================================================================

// Audio Configuration
constexpr size_t AUDIO_BLOCK_SIZE = 4;               // Minimum for lowest latency
constexpr float SAMPLE_RATE = 48000.0f;              // 48kHz sample rate
constexpr float CONTROL_UPDATE_RATE_HZ = 100.0f;     // Update controls at 100Hz
constexpr float DISPLAY_UPDATE_RATE_HZ = 10.0f;      // Update display at 10Hz
constexpr uint32_t CONTROL_UPDATE_MS = static_cast<uint32_t>(1000.0f / CONTROL_UPDATE_RATE_HZ);
constexpr uint32_t DISPLAY_UPDATE_MS = static_cast<uint32_t>(1000.0f / DISPLAY_UPDATE_RATE_HZ);

// ADC Configuration
constexpr size_t NUM_ADC_CHANNELS = 3;

// Delay Configuration
constexpr size_t MAX_DELAY_SAMPLES = 96000;          // 2 seconds at 48kHz
constexpr float DELAY_FEEDBACK_MAX = 0.85f;          // Maximum feedback to prevent runaway

// Pitch Shift Configuration
constexpr float PITCH_SHIFT_MIN = 0.5f;              // Octave down
constexpr float PITCH_SHIFT_MAX = 2.0f;              // Octave up
constexpr float PITCH_SHIFT_RANGE = PITCH_SHIFT_MAX - PITCH_SHIFT_MIN;

// Drone Configuration
constexpr float DRONE_DECAY_MIN = 0.99f;
constexpr float DRONE_DECAY_MAX = 0.999f;
constexpr float DRONE_DECAY_RANGE = DRONE_DECAY_MAX - DRONE_DECAY_MIN;

// Reverb Configuration
constexpr float REVERB_FEEDBACK_MIN = 0.1f;
constexpr float REVERB_FEEDBACK_MAX = 0.9f;
constexpr float REVERB_LP_MIN = 2000.0f;
constexpr float REVERB_LP_MAX = 18000.0f;

// Chorus Configuration
constexpr float CHORUS_LFO_MIN = 0.1f;
constexpr float CHORUS_LFO_MAX = 2.1f;

// Hardware
DaisySeed hw;
OledDisplay<SSD130xI2c128x64Driver> display;
bool displayInitialized = false;

// Memory placement macros
#define DTCM __attribute__((section(".dtcmram_bss")))
#define SDRAM __attribute__((section(".sdram_bss")))

// FFT Configuration
#define FFT_SIZE 1024
#define HOP_SIZE (FFT_SIZE / 4)  // 75% overlap

// FFT buffers in SDRAM (too large for DTCMRAM, need ~40KB total)
SDRAM float fftInput[FFT_SIZE];
SDRAM float fftOutput[FFT_SIZE * 2];
SDRAM float fftWindow[FFT_SIZE];
SDRAM float fftMagnitude[FFT_SIZE / 2];
SDRAM float fftPhase[FFT_SIZE / 2];
SDRAM float prevPhase[FFT_SIZE / 2];
SDRAM float synthPhase[FFT_SIZE / 2];
SDRAM float overlapAdd[FFT_SIZE];

// Circular input buffer (in SDRAM)
SDRAM float inputRing[FFT_SIZE * 2];
volatile size_t inputWritePos = 0;
volatile size_t fftReadPos = 0;

// Output buffer (overlap-add reconstruction, in SDRAM)
SDRAM float outputRing[FFT_SIZE * 2];
volatile size_t outputWritePos = 0;
volatile size_t outputReadPos = 0;

// FFT instance
arm_rfft_fast_instance_f32 fftInstance;
volatile bool fftProcessingNeeded = false;

// Delay lines in SDRAM (too large for fast RAM - ~768KB for buffers)
SDRAM float delayBufferL[MAX_DELAY_SAMPLES];
SDRAM float delayBufferR[MAX_DELAY_SAMPLES];
SDRAM DelayLine<float, MAX_DELAY_SAMPLES> delayL;
SDRAM DelayLine<float, MAX_DELAY_SAMPLES> delayR;

// Other effects
Overdrive overdrive;
SDRAM ReverbSc reverb;  // ReverbSc has large internal buffers (~650KB), must be in SDRAM
Chorus chorus;

// Hardware controls
Switch footswitch;
AdcChannelConfig adcConfig[NUM_ADC_CHANNELS];
float potValues[NUM_ADC_CHANNELS] = {0.5f, 0.5f, 0.5f};  // Cached ADC values

// Spectral freeze buffer (in SDRAM)
SDRAM float frozenMagnitude[FFT_SIZE / 2];
SDRAM float frozenPhase[FFT_SIZE / 2];

// Effect states
enum Effect {
    FX_BYPASS = 0,
    FX_OVERDRIVE,
    FX_REVERB,
    FX_CHORUS,
    FX_DELAY,
    FX_PITCH_SHIFT,
    FX_SPECTRAL_FREEZE,
    FX_DRONE,
    FX_COUNT
};
volatile Effect currentEffect = FX_BYPASS;

// Parameters (updated at control rate, not audio rate)
float effectMix = 0.5f;
float effectParam1 = 0.5f;
float effectParam2 = 0.5f;

// Cached effect parameters (pre-calculated)
float pitchShiftRatio = 1.0f;
float droneDecay = 0.995f;
bool freezeActive = false;

// FFT hop counter (moved outside audio callback for real-time safety)
size_t fftSampleCounter = 0;

// Effect names for display
const char* effectNames[] = {
    "BYPASS", "OVERDRIVE", "REVERB", "CHORUS",
    "DELAY", "PITCH", "FREEZE", "DRONE"
};

// Parameter names per effect
const char* param1Names[] = {
    "---", "Drive", "Decay", "Rate",
    "Time", "Shift", "Hold", "Decay"
};
const char* param2Names[] = {
    "---", "Tone", "Damp", "Depth",
    "Fdbk", "Form", "Blend", "Harm"
};

//=============================================================================
// FFT Processing Functions
//=============================================================================

void InitFFT() {
    arm_rfft_fast_init_f32(&fftInstance, FFT_SIZE);

    // Hann window
    for(int i = 0; i < FFT_SIZE; i++) {
        fftWindow[i] = 0.5f * (1.0f - cosf(2.0f * PI * i / (float)FFT_SIZE));
    }

    memset(overlapAdd, 0, sizeof(overlapAdd));
    memset(inputRing, 0, sizeof(inputRing));
    memset(outputRing, 0, sizeof(outputRing));
    memset(prevPhase, 0, sizeof(prevPhase));
    memset(synthPhase, 0, sizeof(synthPhase));
    memset(frozenMagnitude, 0, sizeof(frozenMagnitude));
    memset(frozenPhase, 0, sizeof(frozenPhase));
}

// Cartesian to polar
inline void CartToPolar(float re, float im, float* mag, float* phase) {
    *mag = sqrtf(re * re + im * im);
    *phase = atan2f(im, re);
}

// Polar to Cartesian
inline void PolarToCart(float mag, float phase, float* re, float* im) {
    *re = mag * cosf(phase);
    *im = mag * sinf(phase);
}

// Process FFT frame - called from main loop
void ProcessFFTFrame() {
    int numBins = FFT_SIZE / 2;

    // Copy input with window
    for(int i = 0; i < FFT_SIZE; i++) {
        size_t idx = (fftReadPos + i) % (FFT_SIZE * 2);
        fftInput[i] = inputRing[idx] * fftWindow[i];
    }

    // Forward FFT
    arm_rfft_fast_f32(&fftInstance, fftInput, fftOutput, 0);

    // Convert to magnitude/phase
    for(int i = 0; i < numBins; i++) {
        CartToPolar(fftOutput[i * 2], fftOutput[i * 2 + 1],
                    &fftMagnitude[i], &fftPhase[i]);
    }

    //=========================================================================
    // SPECTRAL EFFECTS
    //=========================================================================

    if(currentEffect == FX_PITCH_SHIFT) {
        // Pitch shifting via phase vocoder
        float tempMag[FFT_SIZE / 2] = {0};
        float tempPhase[FFT_SIZE / 2] = {0};

        float freqPerBin = SAMPLE_RATE / (float)FFT_SIZE;
        float expectedPhaseAdvance = 2.0f * PI * (float)HOP_SIZE / (float)FFT_SIZE;

        for(int i = 1; i < numBins - 1; i++) {
            // Calculate true frequency
            float phaseDiff = fftPhase[i] - prevPhase[i];
            phaseDiff -= (float)i * expectedPhaseAdvance;

            // Wrap to -pi to pi
            while(phaseDiff > PI) phaseDiff -= 2.0f * PI;
            while(phaseDiff < -PI) phaseDiff += 2.0f * PI;

            float trueFreq = (float)i * freqPerBin + phaseDiff * freqPerBin / expectedPhaseAdvance;

            // Shift to new bin
            int newBin = (int)(i * pitchShiftRatio + 0.5f);
            if(newBin > 0 && newBin < numBins - 1) {
                tempMag[newBin] += fftMagnitude[i];

                // Accumulate phase
                float newFreq = trueFreq * pitchShiftRatio;
                synthPhase[newBin] += 2.0f * PI * newFreq * (float)HOP_SIZE / SAMPLE_RATE;
                tempPhase[newBin] = synthPhase[newBin];
            }
        }

        memcpy(fftMagnitude, tempMag, sizeof(tempMag));
        memcpy(fftPhase, tempPhase, sizeof(tempPhase));
    }
    else if(currentEffect == FX_SPECTRAL_FREEZE) {
        if(freezeActive) {
            // Use frozen spectrum
            memcpy(fftMagnitude, frozenMagnitude, sizeof(frozenMagnitude));
            // Keep evolving phase for natural sound
            for(int i = 0; i < numBins; i++) {
                synthPhase[i] += frozenPhase[i];
                fftPhase[i] = synthPhase[i];
            }
        } else {
            // Capture current spectrum
            memcpy(frozenMagnitude, fftMagnitude, sizeof(frozenMagnitude));
            for(int i = 0; i < numBins; i++) {
                float phaseDiff = fftPhase[i] - prevPhase[i];
                frozenPhase[i] = phaseDiff;
            }
        }
    }
    else if(currentEffect == FX_DRONE) {
        // Drone: accumulate and sustain harmonics
        for(int i = 0; i < numBins; i++) {
            frozenMagnitude[i] = fmaxf(frozenMagnitude[i] * droneDecay, fftMagnitude[i]);
            fftMagnitude[i] = frozenMagnitude[i];

            // Slowly evolve phase
            synthPhase[i] += 2.0f * PI * (float)i * (float)HOP_SIZE / (float)FFT_SIZE;
            fftPhase[i] = synthPhase[i];
        }
    }

    // Store phase for next frame
    memcpy(prevPhase, fftPhase, sizeof(prevPhase));

    // Convert back to Cartesian
    for(int i = 0; i < numBins; i++) {
        PolarToCart(fftMagnitude[i], fftPhase[i],
                    &fftOutput[i * 2], &fftOutput[i * 2 + 1]);
    }

    // Inverse FFT
    arm_rfft_fast_f32(&fftInstance, fftOutput, fftInput, 1);

    // Overlap-add to output ring buffer
    float gain = 1.0f / (float)(FFT_SIZE / HOP_SIZE);
    for(int i = 0; i < FFT_SIZE; i++) {
        size_t idx = (outputWritePos + i) % (FFT_SIZE * 2);
        outputRing[idx] += fftInput[i] * fftWindow[i] * gain;
    }

    // Advance positions
    fftReadPos = (fftReadPos + HOP_SIZE) % (FFT_SIZE * 2);
    outputWritePos = (outputWritePos + HOP_SIZE) % (FFT_SIZE * 2);
}

//=============================================================================
// Audio Callback - Ultra-optimized
//=============================================================================

void AudioCallback(AudioHandle::InputBuffer in, AudioHandle::OutputBuffer out, size_t size) {
    for(size_t i = 0; i < size; i++) {
        float inL = in[0][i];
        float inR = in[1][i];
        float outL, outR;
        float mono = (inL + inR) * 0.5f;

        switch(currentEffect) {
            case FX_BYPASS:
                outL = inL;
                outR = inR;
                break;

            case FX_OVERDRIVE:
                outL = overdrive.Process(inL);
                outR = overdrive.Process(inR);
                outL = inL * (1.f - effectMix) + outL * effectMix;
                outR = inR * (1.f - effectMix) + outR * effectMix;
                break;

            case FX_REVERB: {
                float wetL, wetR;
                reverb.Process(inL, inR, &wetL, &wetR);
                outL = inL * (1.f - effectMix) + wetL * effectMix;
                outR = inR * (1.f - effectMix) + wetR * effectMix;
                break;
            }

            case FX_CHORUS:
                outL = chorus.Process(inL);
                outR = chorus.Process(inR);
                outL = inL * (1.f - effectMix) + outL * effectMix;
                outR = inR * (1.f - effectMix) + outR * effectMix;
                break;

            case FX_DELAY: {
                float delL = delayL.Read();
                float delR = delayR.Read();
                delayL.Write(inL + delL * effectParam2 * DELAY_FEEDBACK_MAX);
                delayR.Write(inR + delR * effectParam2 * DELAY_FEEDBACK_MAX);
                outL = inL + delL * effectMix;
                outR = inR + delR * effectMix;
                break;
            }

            case FX_PITCH_SHIFT:
            case FX_SPECTRAL_FREEZE:
            case FX_DRONE: {
                // Write to input ring buffer
                inputRing[inputWritePos] = mono;
                inputWritePos = (inputWritePos + 1) % (FFT_SIZE * 2);

                // Check if we need FFT processing (using global counter for real-time safety)
                fftSampleCounter++;
                if(fftSampleCounter >= HOP_SIZE) {
                    fftSampleCounter = 0;
                    fftProcessingNeeded = true;
                }

                // Read from output ring buffer
                float fftOut = outputRing[outputReadPos];
                outputRing[outputReadPos] = 0;  // Clear for overlap-add
                outputReadPos = (outputReadPos + 1) % (FFT_SIZE * 2);

                // Mix with dry
                outL = inL * (1.f - effectMix) + fftOut * effectMix;
                outR = inR * (1.f - effectMix) + fftOut * effectMix;
                break;
            }

            default:
                outL = inL;
                outR = inR;
                break;
        }

        out[0][i] = outL;
        out[1][i] = outR;
    }
}

//=============================================================================
// Display & Control
//=============================================================================

bool InitDisplay() {
    OledDisplay<SSD130xI2c128x64Driver>::Config cfg;
    cfg.driver_config.transport_config.i2c_address = DISPLAY_I2C_ADDRESS;
    cfg.driver_config.transport_config.i2c_config.periph = I2CHandle::Config::Peripheral::I2C_1;
    cfg.driver_config.transport_config.i2c_config.speed = I2CHandle::Config::Speed::I2C_400KHZ;
    cfg.driver_config.transport_config.i2c_config.pin_config.scl = DISPLAY_SCL_PIN;
    cfg.driver_config.transport_config.i2c_config.pin_config.sda = DISPLAY_SDA_PIN;

    // Initialize the display
    display.Init(cfg);
    displayInitialized = true;
    return true;
}

void InitADC() {
    // Configure ADC channels for 3 potentiometers
    adcConfig[0].InitSingle(POT_MIX_PIN);
    adcConfig[1].InitSingle(POT_PARAM1_PIN);
    adcConfig[2].InitSingle(POT_PARAM2_PIN);

    // Initialize and start ADC
    hw.adc.Init(adcConfig, NUM_ADC_CHANNELS);
    hw.adc.Start();
}

void InitFootswitch() {
    // Initialize footswitch with pull-up resistor and momentary behavior
    footswitch.Init(FOOTSWITCH_PIN, 0.0f, Switch::TYPE_MOMENTARY,
                    Switch::POLARITY_INVERTED, Switch::PULL_UP);
}

void InitEffects(float sr) {
    overdrive.Init();
    reverb.Init(sr);
    chorus.Init(sr);
    delayL.Init();
    delayR.Init();

    reverb.SetFeedback(0.85f);
    reverb.SetLpFreq(10000.f);
    chorus.SetLfoFreq(0.5f);
    chorus.SetLfoDepth(0.5f);
    chorus.SetDelay(0.5f);
}

void ReadControls() {
    // Read ADC values (non-blocking, DMA-based)
    potValues[0] = hw.adc.GetFloat(0);  // Mix
    potValues[1] = hw.adc.GetFloat(1);  // Param1
    potValues[2] = hw.adc.GetFloat(2);  // Param2

    // Update parameters from pots
    effectMix = potValues[0];
    effectParam1 = potValues[1];
    effectParam2 = potValues[2];

    // Debounce footswitch
    footswitch.Debounce();

    // Check for effect switching on footswitch press
    if(footswitch.RisingEdge()) {
        currentEffect = static_cast<Effect>((currentEffect + 1) % FX_COUNT);
        // Reset FFT counter when switching to/from spectral effects
        fftSampleCounter = 0;
    }
}

void UpdateEffectParams() {
    // Map parameters to effect-specific values
    switch(currentEffect) {
        case FX_OVERDRIVE:
            overdrive.SetDrive(effectParam1);
            break;

        case FX_REVERB:
            reverb.SetFeedback(REVERB_FEEDBACK_MIN + effectParam1 *
                             (REVERB_FEEDBACK_MAX - REVERB_FEEDBACK_MIN));
            reverb.SetLpFreq(REVERB_LP_MIN + effectParam2 *
                           (REVERB_LP_MAX - REVERB_LP_MIN));
            break;

        case FX_CHORUS:
            chorus.SetLfoFreq(CHORUS_LFO_MIN + effectParam1 *
                            (CHORUS_LFO_MAX - CHORUS_LFO_MIN));
            chorus.SetLfoDepth(effectParam2);
            break;

        case FX_DELAY:
            delayL.SetDelay(effectParam1 * static_cast<float>(MAX_DELAY_SAMPLES - 100) + 100.0f);
            delayR.SetDelay(effectParam1 * static_cast<float>(MAX_DELAY_SAMPLES - 100) + 100.0f);
            break;

        case FX_PITCH_SHIFT:
            pitchShiftRatio = PITCH_SHIFT_MIN + effectParam1 * PITCH_SHIFT_RANGE;
            break;

        case FX_SPECTRAL_FREEZE:
            freezeActive = (effectParam1 > 0.5f);
            break;

        case FX_DRONE:
            droneDecay = DRONE_DECAY_MIN + effectParam1 * DRONE_DECAY_RANGE;
            break;

        default:
            break;
    }
}

void UpdateDisplay() {
    // Only update display if it initialized successfully
    if(!displayInitialized) {
        return;
    }

    display.Fill(false);

    // Yellow section - Effect name (top 16 pixels)
    display.SetCursor(0, 0);
    display.WriteString(effectNames[currentEffect], Font_11x18, true);

    // Parameters
    char buf[16];
    int val;

    display.SetCursor(0, 20);
    display.WriteString("Mix:", Font_7x10, true);
    val = static_cast<int>(effectMix * 100.0f);
    snprintf(buf, sizeof(buf), "%3d%%", val);
    display.SetCursor(70, 20);
    display.WriteString(buf, Font_7x10, true);

    display.SetCursor(0, 32);
    display.WriteString(param1Names[currentEffect], Font_7x10, true);
    val = static_cast<int>(effectParam1 * 100.0f);
    snprintf(buf, sizeof(buf), "%3d%%", val);
    display.SetCursor(70, 32);
    display.WriteString(buf, Font_7x10, true);

    display.SetCursor(0, 44);
    display.WriteString(param2Names[currentEffect], Font_7x10, true);
    val = static_cast<int>(effectParam2 * 100.0f);
    snprintf(buf, sizeof(buf), "%3d%%", val);
    display.SetCursor(70, 44);
    display.WriteString(buf, Font_7x10, true);

    display.Update();
}

//=============================================================================
// Main
//=============================================================================

int main(void) {
    // Initialize hardware
    hw.Configure();
    hw.Init();

    // Optimal audio settings for low latency
    hw.SetAudioSampleRate(SaiHandle::Config::SampleRate::SAI_48KHZ);
    hw.SetAudioBlockSize(AUDIO_BLOCK_SIZE);

    float sr = hw.AudioSampleRate();

    // Initialize all subsystems
    InitADC();
    InitFootswitch();
    InitDisplay();  // Returns false if display not connected - pedal still works
    InitEffects(sr);
    InitFFT();

    // Start audio processing
    hw.StartAudio(AudioCallback);

    // Timing for control loops
    uint32_t lastDisplay = 0;
    uint32_t lastControl = 0;

    // Main control loop
    while(1) {
        uint32_t now = System::GetNow();

        // FFT processing (when needed, outside audio callback for real-time safety)
        if(fftProcessingNeeded) {
            fftProcessingNeeded = false;
            if(currentEffect >= FX_PITCH_SHIFT) {
                ProcessFFTFrame();
            }
        }

        // Control rate updates (100Hz)
        if(now - lastControl >= CONTROL_UPDATE_MS) {
            lastControl = now;

            // Read hardware controls (pots and footswitch)
            ReadControls();

            // Update effect parameters based on control values
            UpdateEffectParams();
        }

        // Display updates (10Hz to reduce CPU)
        if(now - lastDisplay >= DISPLAY_UPDATE_MS) {
            lastDisplay = now;
            UpdateDisplay();
        }
    }
}
