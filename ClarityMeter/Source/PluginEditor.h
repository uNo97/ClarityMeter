#pragma once

#include <juce_gui_extra/juce_gui_extra.h>
#include <juce_dsp/juce_dsp.h>
#include "PluginProcessor.h"
#include <array>
#include <vector>

class ClarityMeterAudioProcessorEditor : public juce::AudioProcessorEditor,
                                         private juce::Timer
{
public:
    explicit ClarityMeterAudioProcessorEditor (ClarityMeterAudioProcessor&);
    ~ClarityMeterAudioProcessorEditor() override;

    void paint (juce::Graphics&) override;
    void resized() override;

    void mouseMove (const juce::MouseEvent& e) override;
    void mouseExit (const juce::MouseEvent& e) override;

private:
    void timerCallback() override;
    void updateSpectrumAndScope();
    void updateLoudness();
    void resetAll();
    void updateMonitorButtonStyle();

    void drawHeader (juce::Graphics& g, juce::Rectangle<int> area);
    void drawSpectrumCard (juce::Graphics& g, juce::Rectangle<int> area);
    void drawSidePanel (juce::Graphics& g, juce::Rectangle<int> area);
    void drawVectorscope (juce::Graphics& g, juce::Rectangle<int> area);
    void drawLevelMeter (juce::Graphics& g, juce::Rectangle<int> area);
    void drawCorrelationBar (juce::Graphics& g, juce::Rectangle<int> area);

    float freqToX (float freq, juce::Rectangle<float> plot) const noexcept;
    float xToFreq (float x, juce::Rectangle<float> plot) const noexcept;
    float dbToY (float db, juce::Rectangle<float> plot) const noexcept;
    float yToDb (float y, juce::Rectangle<float> plot) const noexcept;
    static juce::String freqToNoteName (float freq);
    static juce::String formatLufs (float lufs);

    ClarityMeterAudioProcessor& audioProcessor;

    // FFT engine (UI thread)
    juce::dsp::FFT forwardFFT { ClarityMeterAudioProcessor::fftOrder };
    juce::dsp::WindowingFunction<float> window {
        static_cast<size_t> (ClarityMeterAudioProcessor::fftSize),
        juce::dsp::WindowingFunction<float>::hann
    };

    std::array<float, ClarityMeterAudioProcessor::fftSize> tempL {};
    std::array<float, ClarityMeterAudioProcessor::fftSize> tempR {};
    std::array<float, ClarityMeterAudioProcessor::fftSize * 2> fftDataMid {};
    std::array<float, ClarityMeterAudioProcessor::fftSize * 2> fftDataSide {};

    std::array<float, ClarityMeterAudioProcessor::fftSize / 2> smoothedDb {};
    std::array<float, ClarityMeterAudioProcessor::fftSize / 2> smoothedSideDb {};
    std::array<float, ClarityMeterAudioProcessor::fftSize / 2> peakHoldDb {};

    // Vectorscope stereo samples (latest 512 stereo pairs)
    static constexpr int scopeSamples = 512;
    std::array<float, scopeSamples> scopeL {};
    std::array<float, scopeSamples> scopeR {};

    // Loudness state (UI thread, 100 ms blocks)
    std::array<float, 30> recentBlocks {};
    int recentBlockWriteIdx = 0;
    int recentBlockCount = 0;
    std::vector<float> integratedBlocks;

    float momentaryLufs  = -70.0f;
    float shortTermLufs  = -70.0f;
    float integratedLufs = -70.0f;

    // Smoothed UI meters
    float displayPeakDbL = -60.0f;
    float displayPeakDbR = -60.0f;
    float holdPeakDbL    = -60.0f;
    float holdPeakDbR    = -60.0f;
    int holdCounterL     = 0;
    int holdCounterR     = 0;
    float displayCorr    = 1.0f;

    // Interactive options
    int slopeMode = 1; // 0 = Flat, 1 = +3.0 dB/oct, 2 = +4.5 dB/oct
    bool showMidSide = true;
    bool showPeakHold = true;
    bool freezeSpectrum = false;

    juce::TextButton monitorButton { "Mon: ST" };
    juce::TextButton msButton      { "M/S" };
    juce::TextButton slopeButton   { "Slope: +3 dB" };
    juce::TextButton holdButton    { "Peak Hold" };
    juce::TextButton freezeButton  { "Freeze" };
    juce::TextButton resetButton   { "Reset" };

    // Cached layout rectangles
    juce::Rectangle<int> headerBounds;
    juce::Rectangle<int> spectrumCardBounds;
    juce::Rectangle<float> spectrumPlotBounds;
    juce::Rectangle<int> sidePanelBounds;

    // Hover crosshair state
    bool isHoveringPlot = false;
    juce::Point<float> hoverPos;

    // Light Slate-Blue High-Contrast Palette
    struct Palette
    {
        static inline const juce::Colour bgCanvas      { 0xFFF4F7FA };
        static inline const juce::Colour surfaceCard   { 0xFFFFFFFF };
        static inline const juce::Colour borderSubtle  { 0xFFDCE4EE };
        static inline const juce::Colour gridLine      { 0xFFE6EDF5 };
        static inline const juce::Colour textPrimary   { 0xFF0F172A };
        static inline const juce::Colour textSecondary { 0xFF64748B };
        static inline const juce::Colour accentBlue    { 0xFF2563EB };
        static inline const juce::Colour accentSky     { 0xFF0EA5E9 };
        static inline const juce::Colour meterTeal     { 0xFF0D9488 };
        static inline const juce::Colour meterAmber    { 0xFFD97706 };
        static inline const juce::Colour meterRed      { 0xFFDC2626 };
        static inline const juce::Colour pillBg        { 0xFFEFF4FA };
    };

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (ClarityMeterAudioProcessorEditor)
};
