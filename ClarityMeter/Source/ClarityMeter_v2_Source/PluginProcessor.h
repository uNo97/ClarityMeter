#pragma once

#include <juce_audio_processors/juce_audio_processors.h>
#include <juce_dsp/juce_dsp.h>
#include <array>
#include <atomic>
#include <cmath>

class ClarityMeterAudioProcessor : public juce::AudioProcessor
{
public:
    static constexpr int fftOrder = 12;              // 4096-point FFT
    static constexpr int fftSize  = 1 << fftOrder;   // 4096
    static constexpr int fifoCapacity = 16384;       // Stereo ring buffer capacity (power of 2)
    static constexpr int loudnessFifoCapacity = 64;  // 100 ms K-weighted block FIFO

    enum MonitorMode
    {
        MonitorStereo = 0,
        MonitorMono   = 1,
        MonitorSide   = 2
    };

    ClarityMeterAudioProcessor();
    ~ClarityMeterAudioProcessor() override = default;

    void prepareToPlay (double sampleRate, int samplesPerBlock) override;
    void releaseResources() override;

    bool isBusesLayoutSupported (const BusesLayout& layouts) const override;
    void processBlock (juce::AudioBuffer<float>&, juce::MidiBuffer&) override;

    juce::AudioProcessorEditor* createEditor() override;
    bool hasEditor() const override { return true; }

    const juce::String getName() const override { return JucePlugin_Name; }
    bool acceptsMidi() const override { return false; }
    bool producesMidi() const override { return false; }
    bool isMidiEffect() const override { return false; }
    double getTailLengthSeconds() const override { return 0.0; }

    int getNumPrograms() override { return 1; }
    int getCurrentProgram() override { return 0; }
    void setCurrentProgram (int) override {}
    const juce::String getProgramName (int) override { return {}; }
    void changeProgramName (int, const juce::String&) override {}

    void getStateInformation (juce::MemoryBlock& destData) override;
    void setStateInformation (const void* data, int sizeInBytes) override;

    // UI-thread stereo sample reader (used by FFT and Vectorscope)
    bool copyLatestStereoSamples (float* destL, float* destR, int numSamples) const;
    int popLoudnessBlocks (float* dest, int maxBlocks);

    float getCurrentPeakL() const noexcept { return currentPeakL.load (std::memory_order_relaxed); }
    float getCurrentPeakR() const noexcept { return currentPeakR.load (std::memory_order_relaxed); }
    float getMaxPeakDb() const noexcept    { return maxPeakDb.load (std::memory_order_relaxed); }
    float getCorrelation() const noexcept  { return stereoCorrelation.load (std::memory_order_relaxed); }
    double getCurrentSampleRate() const noexcept { return currentSampleRate.load (std::memory_order_relaxed); }

    void setMonitorMode (int mode) noexcept { monitorMode.store (juce::jlimit (0, 2, mode), std::memory_order_relaxed); }
    int getMonitorMode() const noexcept     { return monitorMode.load (std::memory_order_relaxed); }

    void resetMeters() noexcept;

private:
    struct Biquad
    {
        double b0 = 1.0, b1 = 0.0, b2 = 0.0;
        double a1 = 0.0, a2 = 0.0;
        double z1 = 0.0, z2 = 0.0;

        void reset() noexcept { z1 = 0.0; z2 = 0.0; }

        inline double process (double x) noexcept
        {
            const double y = b0 * x + z1;
            z1 = b1 * x - a1 * y + z2;
            z2 = b2 * x - a2 * y;
            return y;
        }
    };

    void updateKWeightingFilters (double sampleRate);

    // K-weighting filters (Stage 1: High-shelf, Stage 2: High-pass RLB) for L/R
    Biquad shelfL, shelfR;
    Biquad rlbL, rlbR;

    // 100 ms loudness block accumulator (audio thread only)
    int samplesPerLoudnessBlock = 4800;
    int loudnessBlockSampleCounter = 0;
    double loudnessBlockEnergySum = 0.0;

    // Lock-free FIFO for 100 ms K-weighted block mean-square power
    juce::AbstractFifo loudnessFifo { loudnessFifoCapacity };
    std::array<float, loudnessFifoCapacity> loudnessRing {};

    // Lock-free stereo ring buffers for FFT & Vectorscope
    std::array<float, fifoCapacity> ringL {};
    std::array<float, fifoCapacity> ringR {};
    std::atomic<int> ringWriteIndex { 0 };

    // Meter & monitoring atomics
    std::atomic<float> currentPeakL { 0.0f };
    std::atomic<float> currentPeakR { 0.0f };
    std::atomic<float> maxPeakDb { -120.0f };
    std::atomic<float> stereoCorrelation { 1.0f };
    std::atomic<double> currentSampleRate { 48000.0 };
    std::atomic<int> monitorMode { MonitorStereo };

    // Smoothed stereo correlation accumulators (audio thread only)
    double corrDot = 0.0;
    double corrEnergyL = 1e-12;
    double corrEnergyR = 1e-12;
    double corrCoeff = 0.999;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClarityMeterAudioProcessor)
};
