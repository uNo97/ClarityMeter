#include "PluginEditor.h"
#include <cmath>
#include <algorithm>

namespace
{
constexpr float kMinFreq = 20.0f;
constexpr float kMaxFreq = 20000.0f;
constexpr float kMinDb   = -84.0f;
constexpr float kMaxDb   = 0.0f;
}

ClarityMeterAudioProcessorEditor::ClarityMeterAudioProcessorEditor (ClarityMeterAudioProcessor& p)
    : AudioProcessorEditor (&p), audioProcessor (p)
{
    smoothedDb.fill (kMinDb);
    smoothedSideDb.fill (kMinDb);
    peakHoldDb.fill (kMinDb);
    recentBlocks.fill (0.0f);
    scopeL.fill (0.0f);
    scopeR.fill (0.0f);
    integratedBlocks.reserve (36000);

    auto styleButton = [] (juce::TextButton& b, bool isToggle, bool initialOn, juce::Colour onCol)
    {
        b.setClickingTogglesState (isToggle);
        if (isToggle)
            b.setToggleState (initialOn, juce::dontSendNotification);

        b.setColour (juce::TextButton::buttonColourId,   Palette::pillBg);
        b.setColour (juce::TextButton::buttonOnColourId, onCol);
        b.setColour (juce::TextButton::textColourOffId,  Palette::textPrimary);
        b.setColour (juce::TextButton::textColourOnId,   juce::Colours::white);
    };

    styleButton (monitorButton, false, false, Palette::meterAmber);
    styleButton (msButton,      true,  showMidSide, Palette::meterTeal);
    styleButton (slopeButton,   false, false, Palette::accentBlue);
    styleButton (holdButton,    true,  showPeakHold, Palette::accentBlue);
    styleButton (freezeButton,  true,  freezeSpectrum, Palette::accentBlue);
    styleButton (resetButton,   false, false, Palette::accentBlue);

    updateMonitorButtonStyle();

    monitorButton.onClick = [this]
    {
        const int nextMode = (audioProcessor.getMonitorMode() + 1) % 3;
        audioProcessor.setMonitorMode (nextMode);
        updateMonitorButtonStyle();
    };

    msButton.onClick = [this]
    {
        showMidSide = msButton.getToggleState();
    };

    slopeButton.onClick = [this]
    {
        slopeMode = (slopeMode + 1) % 3;
        if (slopeMode == 0)      slopeButton.setButtonText ("Slope: Flat");
        else if (slopeMode == 1) slopeButton.setButtonText ("Slope: +3 dB");
        else                     slopeButton.setButtonText ("Slope: +4.5 dB");
        peakHoldDb.fill (kMinDb);
    };

    holdButton.onClick = [this]
    {
        showPeakHold = holdButton.getToggleState();
        if (! showPeakHold)
            peakHoldDb.fill (kMinDb);
    };

    freezeButton.onClick = [this]
    {
        freezeSpectrum = freezeButton.getToggleState();
    };

    resetButton.onClick = [this]
    {
        resetAll();
    };

    addAndMakeVisible (monitorButton);
    addAndMakeVisible (msButton);
    addAndMakeVisible (slopeButton);
    addAndMakeVisible (holdButton);
    addAndMakeVisible (freezeButton);
    addAndMakeVisible (resetButton);

    setResizable (true, true);
    setResizeLimits (760, 480, 1480, 920);
    setSize (920, 560);

    startTimerHz (45);
}

ClarityMeterAudioProcessorEditor::~ClarityMeterAudioProcessorEditor()
{
    stopTimer();
}

void ClarityMeterAudioProcessorEditor::updateMonitorButtonStyle()
{
    const int mode = audioProcessor.getMonitorMode();
    if (mode == ClarityMeterAudioProcessor::MonitorStereo)
    {
        monitorButton.setButtonText ("Mon: ST");
        monitorButton.setColour (juce::TextButton::buttonColourId,  Palette::pillBg);
        monitorButton.setColour (juce::TextButton::textColourOffId, Palette::textPrimary);
    }
    else if (mode == ClarityMeterAudioProcessor::MonitorMono)
    {
        monitorButton.setButtonText ("Mon: MONO");
        monitorButton.setColour (juce::TextButton::buttonColourId,  Palette::meterAmber);
        monitorButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    }
    else
    {
        monitorButton.setButtonText ("Mon: SIDE");
        monitorButton.setColour (juce::TextButton::buttonColourId,  Palette::meterTeal);
        monitorButton.setColour (juce::TextButton::textColourOffId, juce::Colours::white);
    }
}

void ClarityMeterAudioProcessorEditor::resetAll()
{
    audioProcessor.resetMeters();
    peakHoldDb.fill (kMinDb);
    recentBlocks.fill (0.0f);
    recentBlockWriteIdx = 0;
    recentBlockCount = 0;
    integratedBlocks.clear();
    momentaryLufs  = -70.0f;
    shortTermLufs  = -70.0f;
    integratedLufs = -70.0f;
    holdPeakDbL    = -60.0f;
    holdPeakDbR    = -60.0f;
}

void ClarityMeterAudioProcessorEditor::timerCallback()
{
    if (! freezeSpectrum)
        updateSpectrumAndScope();

    updateLoudness();

    // Update stereo peak bars
    const float peakDbL = juce::Decibels::gainToDecibels (audioProcessor.getCurrentPeakL(), -60.0f);
    const float peakDbR = juce::Decibels::gainToDecibels (audioProcessor.getCurrentPeakR(), -60.0f);

    displayPeakDbL = (peakDbL > displayPeakDbL) ? peakDbL : (displayPeakDbL - 0.85f);
    displayPeakDbR = (peakDbR > displayPeakDbR) ? peakDbR : (displayPeakDbR - 0.85f);
    displayPeakDbL = juce::jmax (-60.0f, displayPeakDbL);
    displayPeakDbR = juce::jmax (-60.0f, displayPeakDbR);

    if (displayPeakDbL >= holdPeakDbL) { holdPeakDbL = displayPeakDbL; holdCounterL = 45; }
    else if (--holdCounterL <= 0)      { holdPeakDbL = juce::jmax (-60.0f, holdPeakDbL - 0.45f); }

    if (displayPeakDbR >= holdPeakDbR) { holdPeakDbR = displayPeakDbR; holdCounterR = 45; }
    else if (--holdCounterR <= 0)      { holdPeakDbR = juce::jmax (-60.0f, holdPeakDbR - 0.45f); }

    displayCorr += 0.25f * (audioProcessor.getCorrelation() - displayCorr);

    repaint();
}

void ClarityMeterAudioProcessorEditor::updateSpectrumAndScope()
{
    constexpr int N = ClarityMeterAudioProcessor::fftSize;
    if (! audioProcessor.copyLatestStereoSamples (tempL.data(), tempR.data(), N))
        return;

    // Copy latest 512 stereo samples for Vectorscope
    const int offset = N - scopeSamples;
    for (int i = 0; i < scopeSamples; ++i)
    {
        scopeL[static_cast<size_t> (i)] = tempL[static_cast<size_t> (offset + i)];
        scopeR[static_cast<size_t> (i)] = tempR[static_cast<size_t> (offset + i)];
    }

    fftDataMid.fill (0.0f);
    fftDataSide.fill (0.0f);

    for (int i = 0; i < N; ++i)
    {
        const float l = tempL[static_cast<size_t> (i)];
        const float r = tempR[static_cast<size_t> (i)];
        fftDataMid[static_cast<size_t> (i)]  = 0.5f * (l + r);
        fftDataSide[static_cast<size_t> (i)] = 0.5f * (l - r);
    }

    window.multiplyWithWindowingTable (fftDataMid.data(), static_cast<size_t> (N));
    forwardFFT.performFrequencyOnlyForwardTransform (fftDataMid.data());

    if (showMidSide)
    {
        window.multiplyWithWindowingTable (fftDataSide.data(), static_cast<size_t> (N));
        forwardFFT.performFrequencyOnlyForwardTransform (fftDataSide.data());
    }

    const double sr = audioProcessor.getCurrentSampleRate();
    const float slopeDbPerOct = (slopeMode == 0) ? 0.0f : (slopeMode == 1 ? 3.0f : 4.5f);
    const float normFactor = 2.0f / static_cast<float> (N);

    for (int i = 1; i < N / 2; ++i)
    {
        const float freq = static_cast<float> (i) * static_cast<float> (sr) / static_cast<float> (N);
        const float tilt = (slopeDbPerOct > 0.0f && freq > 1.0f)
                               ? (slopeDbPerOct * std::log2 (freq / 1000.0f))
                               : 0.0f;

        // Mid / Main spectrum (use -140 dB floor BEFORE tilt so silence never ramps upward)
        const float magM = fftDataMid[static_cast<size_t> (i)] * normFactor;
        float dbM = juce::Decibels::gainToDecibels (magM, -140.0f) + tilt;
        dbM = juce::jlimit (kMinDb, kMaxDb, dbM);

        const float prevM = smoothedDb[static_cast<size_t> (i)];
        const float alphaM = (dbM > prevM) ? 0.55f : 0.18f;
        smoothedDb[static_cast<size_t> (i)] = prevM + alphaM * (dbM - prevM);

        if (showPeakHold)
        {
            float& hold = peakHoldDb[static_cast<size_t> (i)];
            if (smoothedDb[static_cast<size_t> (i)] > hold)
                hold = smoothedDb[static_cast<size_t> (i)];
            else
                hold = juce::jmax (kMinDb, hold - 0.06f);
        }

        // Side spectrum
        if (showMidSide)
        {
            const float magS = fftDataSide[static_cast<size_t> (i)] * normFactor;
            float dbS = juce::Decibels::gainToDecibels (magS, -140.0f) + tilt;
            dbS = juce::jlimit (kMinDb, kMaxDb, dbS);

            const float prevS = smoothedSideDb[static_cast<size_t> (i)];
            const float alphaS = (dbS > prevS) ? 0.55f : 0.18f;
            smoothedSideDb[static_cast<size_t> (i)] = prevS + alphaS * (dbS - prevS);
        }
    }
}

void ClarityMeterAudioProcessorEditor::updateLoudness()
{
    float newBlocks[ClarityMeterAudioProcessor::loudnessFifoCapacity];
    const int count = audioProcessor.popLoudnessBlocks (newBlocks, ClarityMeterAudioProcessor::loudnessFifoCapacity);
    if (count <= 0)
        return;

    auto powerToLufs = [] (double p) -> float
    {
        if (p <= 1e-10)
            return -70.0f;
        return static_cast<float> (-0.691 + 10.0 * std::log10 (p));
    };

    for (int i = 0; i < count; ++i)
    {
        recentBlocks[static_cast<size_t> (recentBlockWriteIdx)] = newBlocks[i];
        recentBlockWriteIdx = (recentBlockWriteIdx + 1) % static_cast<int> (recentBlocks.size());
        recentBlockCount = juce::jmin (recentBlockCount + 1, static_cast<int> (recentBlocks.size()));

        if (recentBlockCount >= 4)
        {
            double sum4 = 0.0;
            for (int k = 1; k <= 4; ++k)
            {
                const int idx = (recentBlockWriteIdx - k + static_cast<int> (recentBlocks.size()))
                                % static_cast<int> (recentBlocks.size());
                sum4 += recentBlocks[static_cast<size_t> (idx)];
            }
            const double p400 = sum4 * 0.25;
            momentaryLufs = powerToLufs (p400);

            if (momentaryLufs > -70.0f && integratedBlocks.size() < 72000)
                integratedBlocks.push_back (static_cast<float> (p400));
        }

        if (recentBlockCount > 0)
        {
            double sum30 = 0.0;
            for (int k = 1; k <= recentBlockCount; ++k)
            {
                const int idx = (recentBlockWriteIdx - k + static_cast<int> (recentBlocks.size()))
                                % static_cast<int> (recentBlocks.size());
                sum30 += recentBlocks[static_cast<size_t> (idx)];
            }
            shortTermLufs = powerToLufs (sum30 / static_cast<double> (recentBlockCount));
        }
    }

    if (! integratedBlocks.empty())
    {
        double ungatedSum = 0.0;
        for (float p : integratedBlocks)
            ungatedSum += p;

        const double ungatedMean = ungatedSum / static_cast<double> (integratedBlocks.size());
        const double relThresholdPower = ungatedMean * 0.1;

        double gatedSum = 0.0;
        int gatedCount = 0;
        for (float p : integratedBlocks)
        {
            if (p >= relThresholdPower)
            {
                gatedSum += p;
                ++gatedCount;
            }
        }

        if (gatedCount > 0)
            integratedLufs = powerToLufs (gatedSum / static_cast<double> (gatedCount));
    }
}

void ClarityMeterAudioProcessorEditor::resized()
{
    auto bounds = getLocalBounds().reduced (14);

    headerBounds = bounds.removeFromTop (40);
    bounds.removeFromTop (10);

    const int sideWidth = juce::jlimit (235, 290, bounds.getWidth() / 3 - 16);
    sidePanelBounds = bounds.removeFromRight (sideWidth);
    bounds.removeFromRight (12);
    spectrumCardBounds = bounds;

    // Header buttons (right aligned)
    auto btnRow = headerBounds.reduced (0, 5);
    resetButton.setBounds   (btnRow.removeFromRight (60));
    btnRow.removeFromRight (5);
    freezeButton.setBounds  (btnRow.removeFromRight (64));
    btnRow.removeFromRight (5);
    holdButton.setBounds    (btnRow.removeFromRight (78));
    btnRow.removeFromRight (5);
    slopeButton.setBounds   (btnRow.removeFromRight (98));
    btnRow.removeFromRight (5);
    msButton.setBounds      (btnRow.removeFromRight (48));
    btnRow.removeFromRight (5);
    monitorButton.setBounds (btnRow.removeFromRight (88));

    spectrumPlotBounds = spectrumCardBounds.toFloat().withTrimmedLeft (42.0f)
                                                     .withTrimmedRight (16.0f)
                                                     .withTrimmedTop (22.0f)
                                                     .withTrimmedBottom (28.0f);
}

void ClarityMeterAudioProcessorEditor::mouseMove (const juce::MouseEvent& e)
{
    hoverPos = e.position;
    isHoveringPlot = spectrumPlotBounds.contains (hoverPos);
}

void ClarityMeterAudioProcessorEditor::mouseExit (const juce::MouseEvent&)
{
    isHoveringPlot = false;
}

float ClarityMeterAudioProcessorEditor::freqToX (float freq, juce::Rectangle<float> plot) const noexcept
{
    const float norm = std::log10 (juce::jlimit (kMinFreq, kMaxFreq, freq) / kMinFreq)
                       / std::log10 (kMaxFreq / kMinFreq);
    return plot.getX() + norm * plot.getWidth();
}

float ClarityMeterAudioProcessorEditor::xToFreq (float x, juce::Rectangle<float> plot) const noexcept
{
    const float norm = juce::jlimit (0.0f, 1.0f, (x - plot.getX()) / juce::jmax (1.0f, plot.getWidth()));
    return kMinFreq * std::pow (kMaxFreq / kMinFreq, norm);
}

float ClarityMeterAudioProcessorEditor::dbToY (float db, juce::Rectangle<float> plot) const noexcept
{
    const float norm = (juce::jlimit (kMinDb, kMaxDb, db) - kMinDb) / (kMaxDb - kMinDb);
    return plot.getBottom() - norm * plot.getHeight();
}

float ClarityMeterAudioProcessorEditor::yToDb (float y, juce::Rectangle<float> plot) const noexcept
{
    const float norm = juce::jlimit (0.0f, 1.0f, (plot.getBottom() - y) / juce::jmax (1.0f, plot.getHeight()));
    return kMinDb + norm * (kMaxDb - kMinDb);
}

juce::String ClarityMeterAudioProcessorEditor::freqToNoteName (float freq)
{
    if (freq < 16.0f)
        return "-";
    static const char* names[12] = { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
    const int midi = static_cast<int> (std::round (69.0 + 12.0 * std::log2 (freq / 440.0)));
    const int noteIdx = ((midi % 12) + 12) % 12;
    const int octave = (midi / 12) - 1;
    return juce::String (names[noteIdx]) + juce::String (octave);
}

juce::String ClarityMeterAudioProcessorEditor::formatLufs (float lufs)
{
    if (lufs <= -69.5f)
        return "-inf";
    return juce::String (lufs, 1);
}

void ClarityMeterAudioProcessorEditor::paint (juce::Graphics& g)
{
    g.fillAll (Palette::bgCanvas);

    drawHeader (g, headerBounds);
    drawSpectrumCard (g, spectrumCardBounds);
    drawSidePanel (g, sidePanelBounds);
}

void ClarityMeterAudioProcessorEditor::drawHeader (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setColour (Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (20.0f, juce::Font::bold)));
    g.drawText ("ClarityMeter", area.getX(), area.getY(), 140, area.getHeight(), juce::Justification::centredLeft);

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (12.0f)));
    g.drawText ("Spectrum, LUFS & Stereo", area.getX() + 132, area.getY() + 2, 180, area.getHeight(), juce::Justification::centredLeft);
}

void ClarityMeterAudioProcessorEditor::drawSpectrumCard (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto cardF = area.toFloat();
    g.setColour (Palette::surfaceCard);
    g.fillRoundedRectangle (cardF, 10.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (cardF, 10.0f, 1.0f);

    const auto plot = spectrumPlotBounds;

    // Subtle legend in top-right of spectrum card
    if (showMidSide)
    {
        const float ly = area.getY() + 6.0f;
        const float rx = plot.getRight();
        g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));

        g.setColour (Palette::accentBlue);
        g.fillRoundedRectangle (rx - 102.0f, ly + 3.0f, 8.0f, 8.0f, 2.0f);
        g.setColour (Palette::textSecondary);
        g.drawText ("Mid", static_cast<int> (rx - 90.0f), static_cast<int> (ly), 30, 14, juce::Justification::centredLeft);

        g.setColour (Palette::meterTeal);
        g.fillRoundedRectangle (rx - 48.0f, ly + 3.0f, 8.0f, 8.0f, 2.0f);
        g.setColour (Palette::textSecondary);
        g.drawText ("Side", static_cast<int> (rx - 36.0f), static_cast<int> (ly), 34, 14, juce::Justification::centredLeft);
    }

    // Horizontal dB grid
    g.setFont (juce::Font (juce::FontOptions (10.5f)));
    for (int db = 0; db >= -84; db -= 12)
    {
        const float y = dbToY (static_cast<float> (db), plot);
        g.setColour (Palette::gridLine);
        g.drawHorizontalLine (static_cast<int> (std::round (y)), plot.getX(), plot.getRight());

        g.setColour (Palette::textSecondary);
        g.drawText (juce::String (db),
                    static_cast<int> (area.getX() + 4),
                    static_cast<int> (y - 7.0f),
                    32, 14, juce::Justification::centredRight);
    }

    // Vertical frequency grid
    const float gridFreqs[] = { 30.0f, 50.0f, 100.0f, 200.0f, 500.0f, 1000.0f, 2000.0f, 5000.0f, 10000.0f, 20000.0f };
    const char* gridLabels[] = { "30", "50", "100", "200", "500", "1k", "2k", "5k", "10k", "20k" };

    for (int i = 0; i < 10; ++i)
    {
        const float x = freqToX (gridFreqs[i], plot);
        g.setColour (Palette::gridLine);
        g.drawVerticalLine (static_cast<int> (std::round (x)), plot.getY(), plot.getBottom());

        g.setColour (Palette::textSecondary);
        g.drawText (gridLabels[i],
                    static_cast<int> (x - 16.0f),
                    static_cast<int> (plot.getBottom() + 5.0f),
                    32, 16, juce::Justification::centred);
    }

    const double sr = audioProcessor.getCurrentSampleRate();
    constexpr int N = ClarityMeterAudioProcessor::fftSize;
    const int numBins = N / 2;

    auto sampleArrayAtFreq = [&] (const std::array<float, N / 2>& arr, float freq) -> float
    {
        const float binF = freq * static_cast<float> (N) / static_cast<float> (sr);
        const int b0 = juce::jlimit (1, numBins - 2, static_cast<int> (std::floor (binF)));
        const int b1 = b0 + 1;
        const float frac = binF - static_cast<float> (b0);
        return arr[static_cast<size_t> (b0)] * (1.0f - frac) + arr[static_cast<size_t> (b1)] * frac;
    };

    juce::Path livePath, fillPath, sidePath, sideFillPath, holdPath;

    const int steps = juce::jmax (64, static_cast<int> (plot.getWidth() * 0.5f));
    for (int s = 0; s <= steps; ++s)
    {
        const float t = static_cast<float> (s) / static_cast<float> (steps);
        const float x = plot.getX() + t * plot.getWidth();
        const float f = xToFreq (x, plot);

        const float yLive = dbToY (sampleArrayAtFreq (smoothedDb, f), plot);
        const float ySide = dbToY (sampleArrayAtFreq (smoothedSideDb, f), plot);
        const float yHold = dbToY (sampleArrayAtFreq (peakHoldDb, f), plot);

        if (s == 0)
        {
            livePath.startNewSubPath (x, yLive);
            fillPath.startNewSubPath (x, plot.getBottom());
            fillPath.lineTo (x, yLive);

            sidePath.startNewSubPath (x, ySide);
            sideFillPath.startNewSubPath (x, plot.getBottom());
            sideFillPath.lineTo (x, ySide);

            holdPath.startNewSubPath (x, yHold);
        }
        else
        {
            livePath.lineTo (x, yLive);
            fillPath.lineTo (x, yLive);

            sidePath.lineTo (x, ySide);
            sideFillPath.lineTo (x, ySide);

            holdPath.lineTo (x, yHold);
        }
    }
    fillPath.lineTo (plot.getRight(), plot.getBottom());
    fillPath.closeSubPath();
    sideFillPath.lineTo (plot.getRight(), plot.getBottom());
    sideFillPath.closeSubPath();

    {
        juce::Graphics::ScopedSaveState clipState (g);
        g.reduceClipRegion (plot.toNearestInt());

        // Mid fill
        juce::ColourGradient grad (Palette::accentBlue.withAlpha (0.18f), plot.getX(), plot.getY(),
                                   Palette::accentBlue.withAlpha (0.02f), plot.getX(), plot.getBottom(), false);
        g.setGradientFill (grad);
        g.fillPath (fillPath);

        // Side overlay fill & curve
        if (showMidSide)
        {
            juce::ColourGradient sideGrad (Palette::meterTeal.withAlpha (0.16f), plot.getX(), plot.getY(),
                                           Palette::meterTeal.withAlpha (0.01f), plot.getX(), plot.getBottom(), false);
            g.setGradientFill (sideGrad);
            g.fillPath (sideFillPath);

            g.setColour (Palette::meterTeal.withAlpha (0.90f));
            g.strokePath (sidePath, juce::PathStrokeType (1.45f));
        }

        if (showPeakHold)
        {
            g.setColour (Palette::accentSky.withAlpha (0.72f));
            g.strokePath (holdPath, juce::PathStrokeType (1.2f));
        }

        g.setColour (Palette::accentBlue);
        g.strokePath (livePath, juce::PathStrokeType (1.85f));
    }

    g.setColour (Palette::borderSubtle);
    g.drawRect (plot, 1.0f);

    if (isHoveringPlot)
    {
        const float f = xToFreq (hoverPos.x, plot);
        const float db = yToDb (hoverPos.y, plot);

        g.setColour (Palette::textSecondary.withAlpha (0.45f));
        g.drawHorizontalLine (static_cast<int> (hoverPos.y), plot.getX(), plot.getRight());
        g.drawVerticalLine   (static_cast<int> (hoverPos.x), plot.getY(), plot.getBottom());

        const juce::String freqStr = (f >= 1000.0f)
                                         ? (juce::String (f / 1000.0f, 2) + " kHz")
                                         : (juce::String (static_cast<int> (std::round (f))) + " Hz");
        const juce::String badgeText = freqStr + " (" + freqToNoteName (f) + ")   " + juce::String (db, 1) + " dB";

        const float badgeW = 178.0f;
        const float badgeH = 24.0f;
        float bx = hoverPos.x + 10.0f;
        float by = hoverPos.y - 30.0f;
        if (bx + badgeW > plot.getRight() - 4.0f) bx = hoverPos.x - badgeW - 10.0f;
        if (by < plot.getY() + 4.0f)              by = hoverPos.y + 10.0f;

        const juce::Rectangle<float> badge (bx, by, badgeW, badgeH);
        g.setColour (Palette::textPrimary.withAlpha (0.92f));
        g.fillRoundedRectangle (badge, 5.0f);
        g.setColour (juce::Colours::white);
        g.setFont (juce::Font (juce::FontOptions (11.5f)));
        g.drawText (badgeText, badge, juce::Justification::centred);
    }
}

void ClarityMeterAudioProcessorEditor::drawSidePanel (juce::Graphics& g, juce::Rectangle<int> area)
{
    auto panel = area;

    // 1. Loudness Readout Card
    auto lufsCard = panel.removeFromTop (168);
    g.setColour (Palette::surfaceCard);
    g.fillRoundedRectangle (lufsCard.toFloat(), 10.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (lufsCard.toFloat(), 10.0f, 1.0f);

    auto inner = lufsCard.reduced (14, 10);

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    g.drawText ("INTEGRATED LUFS", inner.removeFromTop (13), juce::Justification::centredLeft);

    auto intRow = inner.removeFromTop (34);
    g.setColour (Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (27.0f, juce::Font::bold)));
    g.drawText (formatLufs (integratedLufs), intRow, juce::Justification::centredLeft);

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (11.5f)));
    g.drawText ("LUFS", intRow.withTrimmedLeft (80).withTrimmedTop (8), juce::Justification::centredLeft);

    inner.removeFromTop (5);
    g.setColour (Palette::gridLine);
    g.drawHorizontalLine (inner.getY(), static_cast<float> (inner.getX()), static_cast<float> (inner.getRight()));
    inner.removeFromTop (6);

    auto midRow = inner.removeFromTop (38);
    auto leftHalf = midRow.removeFromLeft (midRow.getWidth() / 2);
    auto rightHalf = midRow;

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
    g.drawText ("SHORT-TERM", leftHalf.removeFromTop (12), juce::Justification::centredLeft);
    g.drawText ("MOMENTARY",  rightHalf.removeFromTop (12), juce::Justification::centredLeft);

    g.setColour (Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (17.5f, juce::Font::bold)));
    g.drawText (formatLufs (shortTermLufs), leftHalf, juce::Justification::centredLeft);
    g.drawText (formatLufs (momentaryLufs), rightHalf, juce::Justification::centredLeft);

    inner.removeFromTop (5);
    g.setColour (Palette::gridLine);
    g.drawHorizontalLine (inner.getY(), static_cast<float> (inner.getX()), static_cast<float> (inner.getRight()));
    inner.removeFromTop (6);

    const float maxPk = audioProcessor.getMaxPeakDb();
    const bool isClipping = (maxPk >= -0.3f);
    auto pkRow = inner;

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    g.drawText ("MAX PEAK", pkRow.removeFromLeft (78), juce::Justification::centredLeft);

    g.setColour (isClipping ? Palette::meterRed : Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (15.5f, juce::Font::bold)));
    const juce::String pkStr = (maxPk <= -100.0f) ? "-inf dB" : (juce::String (maxPk, 1) + " dBFS");
    g.drawText (pkStr, pkRow, juce::Justification::centredRight);

    panel.removeFromTop (10);

    // 2. Stereo Field (Vectorscope + Correlation) Card
    const int meterCardH = 98;
    auto stereoCard = panel.removeFromTop (juce::jmax (150, panel.getHeight() - meterCardH - 10));
    g.setColour (Palette::surfaceCard);
    g.fillRoundedRectangle (stereoCard.toFloat(), 10.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (stereoCard.toFloat(), 10.0f, 1.0f);

    auto stereoInner = stereoCard.reduced (14, 10);
    auto corrArea = stereoInner.removeFromBottom (42);
    stereoInner.removeFromBottom (6);
    drawVectorscope (g, stereoInner);
    drawCorrelationBar (g, corrArea);

    panel.removeFromTop (10);

    // 3. Stereo Output Level Card
    g.setColour (Palette::surfaceCard);
    g.fillRoundedRectangle (panel.toFloat(), 10.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (panel.toFloat(), 10.0f, 1.0f);

    drawLevelMeter (g, panel.reduced (14, 10));
}

void ClarityMeterAudioProcessorEditor::drawVectorscope (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    g.drawText ("STEREO FIELD (VECTORSCOPE)", area.removeFromTop (14), juce::Justification::centredLeft);
    area.removeFromTop (4);

    const auto box = area.toFloat();
    g.setColour (Palette::bgCanvas);
    g.fillRoundedRectangle (box, 6.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (box, 6.0f, 1.0f);

    const float cx = box.getCentreX();
    const float cy = box.getCentreY();
    const float rad = std::min (box.getWidth(), box.getHeight()) * 0.44f;

    // Guide axes: M (vertical), S (horizontal), +L (-45 deg), +R (+45 deg)
    g.setColour (Palette::gridLine);
    g.drawLine (cx, cy - rad, cx, cy + rad, 1.0f);
    g.drawLine (cx - rad, cy, cx + rad, cy, 1.0f);

    const float diag = rad * 0.7071f;
    g.drawLine (cx - diag, cy - diag, cx + diag, cy + diag, 1.0f);
    g.drawLine (cx + diag, cy - diag, cx - diag, cy + diag, 1.0f);
    g.drawEllipse (cx - rad, cy - rad, rad * 2.0f, rad * 2.0f, 1.0f);

    // Axis labels
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
    g.drawText ("L", static_cast<int> (cx - diag - 14.0f), static_cast<int> (cy - diag - 10.0f), 14, 12, juce::Justification::centred);
    g.drawText ("R", static_cast<int> (cx + diag + 1.0f),  static_cast<int> (cy - diag - 10.0f), 14, 12, juce::Justification::centred);
    g.drawText ("M", static_cast<int> (cx - 7.0f),         static_cast<int> (box.getY() + 1.0f), 14, 11, juce::Justification::centred);

    // Draw Lissajous stereo cloud
    juce::Graphics::ScopedSaveState clipState (g);
    g.reduceClipRegion (box.toNearestInt().reduced (2));

    juce::Path trace;
    bool started = false;
    for (int i = 0; i < scopeSamples; ++i)
    {
        const float l = scopeL[static_cast<size_t> (i)];
        const float r = scopeR[static_cast<size_t> (i)];

        // Soft-compressed visual scaling so quiet passages remain clear
        const float m = std::tanh ((l + r) * 0.9f);
        const float s = std::tanh ((r - l) * 0.9f);

        const float px = cx + s * rad;
        const float py = cy - m * rad;

        if (! started)
        {
            trace.startNewSubPath (px, py);
            started = true;
        }
        else
        {
            trace.lineTo (px, py);
        }
    }

    g.setColour (Palette::accentBlue.withAlpha (0.65f));
    g.strokePath (trace, juce::PathStrokeType (1.25f));
}

void ClarityMeterAudioProcessorEditor::drawLevelMeter (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    g.drawText ("STEREO OUTPUT (dBFS)", area.removeFromTop (14), juce::Justification::centredLeft);
    area.removeFromTop (4);

    auto drawBar = [&] (juce::Rectangle<int> r, float dbVal, float holdDb, const char* chLabel)
    {
        g.setColour (Palette::textSecondary);
        g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
        g.drawText (chLabel, r.removeFromLeft (16), juce::Justification::centredLeft);

        const auto track = r.toFloat().reduced (0.0f, 2.0f);
        g.setColour (Palette::pillBg);
        g.fillRoundedRectangle (track, 4.0f);

        const float norm = juce::jlimit (0.0f, 1.0f, (dbVal + 60.0f) / 60.0f);
        const float fillW = track.getWidth() * norm;
        if (fillW > 1.0f)
        {
            juce::Colour barCol = Palette::meterTeal;
            if (dbVal >= -1.0f)      barCol = Palette::meterRed;
            else if (dbVal >= -6.0f) barCol = Palette::meterAmber;

            g.setColour (barCol);
            g.fillRoundedRectangle (track.withWidth (fillW), 4.0f);
        }

        const float holdNorm = juce::jlimit (0.0f, 1.0f, (holdDb + 60.0f) / 60.0f);
        if (holdNorm > 0.01f)
        {
            const float hx = track.getX() + track.getWidth() * holdNorm;
            g.setColour (holdDb >= -1.0f ? Palette::meterRed : Palette::textPrimary);
            g.fillRect (hx - 1.0f, track.getY(), 2.0f, track.getHeight());
        }
    };

    const int barH = juce::jmin (20, (area.getHeight() - 18) / 2);
    drawBar (area.removeFromTop (barH), displayPeakDbL, holdPeakDbL, "L");
    area.removeFromTop (3);
    drawBar (area.removeFromTop (barH), displayPeakDbR, holdPeakDbR, "R");

    auto tickRow = area.removeFromTop (14).withTrimmedLeft (16);
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (9.0f)));
    const int ticks[] = { -60, -36, -24, -12, -6, 0 };
    for (int t : ticks)
    {
        const float norm = static_cast<float> (t + 60) / 60.0f;
        const int x = tickRow.getX() + static_cast<int> (norm * static_cast<float> (tickRow.getWidth()));
        g.drawText (juce::String (t), x - 12, tickRow.getY(), 24, 13, juce::Justification::centred);
    }
}

void ClarityMeterAudioProcessorEditor::drawCorrelationBar (juce::Graphics& g, juce::Rectangle<int> area)
{
    auto titleRow = area.removeFromTop (14);
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (9.5f, juce::Font::bold)));
    g.drawText ("PHASE CORRELATION", titleRow.removeFromLeft (130), juce::Justification::centredLeft);

    g.setColour (displayCorr < 0.0f ? Palette::meterRed : Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
    g.drawText (juce::String (displayCorr, 2), titleRow, juce::Justification::centredRight);

    area.removeFromTop (3);
    const auto track = area.removeFromTop (11).toFloat();
    g.setColour (Palette::pillBg);
    g.fillRoundedRectangle (track, 4.0f);

    const float midX = track.getCentreX();
    const float valX = midX + juce::jlimit (-1.0f, 1.0f, displayCorr) * (track.getWidth() * 0.5f);

    g.setColour (displayCorr >= 0.0f ? Palette::accentBlue : Palette::meterRed);
    const float leftX = std::min (midX, valX);
    const float w = std::max (2.0f, std::abs (valX - midX));
    g.fillRoundedRectangle (leftX, track.getY(), w, track.getHeight(), 3.0f);

    g.setColour (Palette::textSecondary);
    g.fillRect (midX - 0.5f, track.getY() - 1.0f, 1.0f, track.getHeight() + 2.0f);

    auto labelRow = area;
    g.setFont (juce::Font (juce::FontOptions (9.0f)));
    g.drawText ("-1", labelRow, juce::Justification::centredLeft);
    g.drawText ("0",  labelRow, juce::Justification::centred);
    g.drawText ("+1", labelRow, juce::Justification::centredRight);
}
