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
    peakHoldDb.fill (kMinDb);
    recentBlocks.fill (0.0f);
    integratedBlocks.reserve (36000);

    auto styleButton = [] (juce::TextButton& b, bool isToggle, bool initialOn)
    {
        b.setClickingTogglesState (isToggle);
        if (isToggle)
            b.setToggleState (initialOn, juce::dontSendNotification);

        b.setColour (juce::TextButton::buttonColourId,   Palette::pillBg);
        b.setColour (juce::TextButton::buttonOnColourId, Palette::accentBlue);
        b.setColour (juce::TextButton::textColourOffId,  Palette::textPrimary);
        b.setColour (juce::TextButton::textColourOnId,   juce::Colours::white);
    };

    styleButton (slopeButton,  false, false);
    styleButton (holdButton,   true,  showPeakHold);
    styleButton (freezeButton, true,  freezeSpectrum);
    styleButton (resetButton,  false, false);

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

    addAndMakeVisible (slopeButton);
    addAndMakeVisible (holdButton);
    addAndMakeVisible (freezeButton);
    addAndMakeVisible (resetButton);

    setResizable (true, true);
    setResizeLimits (720, 400, 1400, 860);
    setSize (880, 470);

    startTimerHz (45);
}

ClarityMeterAudioProcessorEditor::~ClarityMeterAudioProcessorEditor()
{
    stopTimer();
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
        updateSpectrum();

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

void ClarityMeterAudioProcessorEditor::updateSpectrum()
{
    constexpr int N = ClarityMeterAudioProcessor::fftSize;
    fftData.fill (0.0f);

    if (! audioProcessor.copyLatestFftSamples (fftData.data(), N))
        return;

    window.multiplyWithWindowingTable (fftData.data(), static_cast<size_t> (N));
    forwardFFT.performFrequencyOnlyForwardTransform (fftData.data());

    const double sr = audioProcessor.getCurrentSampleRate();
    const float slopeDbPerOct = (slopeMode == 0) ? 0.0f : (slopeMode == 1 ? 3.0f : 4.5f);
    const float normFactor = 2.0f / static_cast<float> (N);

    for (int i = 1; i < N / 2; ++i)
    {
        const float mag = fftData[static_cast<size_t> (i)] * normFactor;
        float db = juce::Decibels::gainToDecibels (mag, kMinDb);

        // Apply perceptual tilt pivoted around 1 kHz
        if (slopeDbPerOct > 0.0f)
        {
            const float freq = static_cast<float> (i) * static_cast<float> (sr) / static_cast<float> (N);
            if (freq > 1.0f)
                db += slopeDbPerOct * std::log2 (freq / 1000.0f);
        }

        db = juce::jlimit (kMinDb, kMaxDb, db);

        // Fast attack, smooth release
        const float prev = smoothedDb[static_cast<size_t> (i)];
        const float alpha = (db > prev) ? 0.55f : 0.18f;
        smoothedDb[static_cast<size_t> (i)] = prev + alpha * (db - prev);

        if (showPeakHold)
        {
            float& hold = peakHoldDb[static_cast<size_t> (i)];
            if (smoothedDb[static_cast<size_t> (i)] > hold)
                hold = smoothedDb[static_cast<size_t> (i)];
            else
                hold = juce::jmax (kMinDb, hold - 0.06f);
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

        // 400 ms Momentary window (4 x 100 ms blocks)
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

            // Absolute gate: > -70 LUFS (~ 1.172e-7)
            if (momentaryLufs > -70.0f && integratedBlocks.size() < 72000)
                integratedBlocks.push_back (static_cast<float> (p400));
        }

        // 3.0 s Short-Term window (30 x 100 ms blocks)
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

    // ITU-R BS.1770-4 Relative Gating (-10 LU below ungated mean)
    if (! integratedBlocks.empty())
    {
        double ungatedSum = 0.0;
        for (float p : integratedBlocks)
            ungatedSum += p;

        const double ungatedMean = ungatedSum / static_cast<double> (integratedBlocks.size());
        const double relThresholdPower = ungatedMean * 0.1; // -10 dB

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

    const int sideWidth = juce::jlimit (225, 275, bounds.getWidth() / 3 - 20);
    sidePanelBounds = bounds.removeFromRight (sideWidth);
    bounds.removeFromRight (12);
    spectrumCardBounds = bounds;

    // Header buttons (right aligned)
    auto btnRow = headerBounds.reduced (0, 5);
    resetButton.setBounds  (btnRow.removeFromRight (66));
    btnRow.removeFromRight (6);
    freezeButton.setBounds (btnRow.removeFromRight (68));
    btnRow.removeFromRight (6);
    holdButton.setBounds   (btnRow.removeFromRight (84));
    btnRow.removeFromRight (6);
    slopeButton.setBounds  (btnRow.removeFromRight (104));

    spectrumPlotBounds = spectrumCardBounds.toFloat().withTrimmedLeft (42.0f)
                                                     .withTrimmedRight (16.0f)
                                                     .withTrimmedTop (18.0f)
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
    g.drawText ("ClarityMeter", area.getX(), area.getY(), 150, area.getHeight(), juce::Justification::centredLeft);

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (12.5f)));
    g.drawText ("Master Spectrum & LUFS", area.getX() + 132, area.getY() + 2, 180, area.getHeight(), juce::Justification::centredLeft);
}

void ClarityMeterAudioProcessorEditor::drawSpectrumCard (juce::Graphics& g, juce::Rectangle<int> area)
{
    const auto cardF = area.toFloat();
    g.setColour (Palette::surfaceCard);
    g.fillRoundedRectangle (cardF, 10.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (cardF, 10.0f, 1.0f);

    const auto plot = spectrumPlotBounds;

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

    // Build spectrum paths (sampled per pixel for crisp, smooth curves)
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

    juce::Path livePath;
    juce::Path fillPath;
    juce::Path holdPath;

    const int steps = juce::jmax (64, static_cast<int> (plot.getWidth() * 0.5f));
    for (int s = 0; s <= steps; ++s)
    {
        const float t = static_cast<float> (s) / static_cast<float> (steps);
        const float x = plot.getX() + t * plot.getWidth();
        const float f = xToFreq (x, plot);

        const float yLive = dbToY (sampleArrayAtFreq (smoothedDb, f), plot);
        const float yHold = dbToY (sampleArrayAtFreq (peakHoldDb, f), plot);

        if (s == 0)
        {
            livePath.startNewSubPath (x, yLive);
            fillPath.startNewSubPath (x, plot.getBottom());
            fillPath.lineTo (x, yLive);
            holdPath.startNewSubPath (x, yHold);
        }
        else
        {
            livePath.lineTo (x, yLive);
            fillPath.lineTo (x, yLive);
            holdPath.lineTo (x, yHold);
        }
    }
    fillPath.lineTo (plot.getRight(), plot.getBottom());
    fillPath.closeSubPath();

    {
        juce::Graphics::ScopedSaveState clipState (g);
        g.reduceClipRegion (plot.toNearestInt());

        // Translucent gradient fill
        juce::ColourGradient grad (Palette::accentBlue.withAlpha (0.20f), plot.getX(), plot.getY(),
                                   Palette::accentBlue.withAlpha (0.02f), plot.getX(), plot.getBottom(), false);
        g.setGradientFill (grad);
        g.fillPath (fillPath);

        if (showPeakHold)
        {
            g.setColour (Palette::accentSky.withAlpha (0.75f));
            g.strokePath (holdPath, juce::PathStrokeType (1.25f));
        }

        g.setColour (Palette::accentBlue);
        g.strokePath (livePath, juce::PathStrokeType (1.85f));
    }

    // Plot border
    g.setColour (Palette::borderSubtle);
    g.drawRect (plot, 1.0f);

    // Interactive hover crosshair + readout badge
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
    auto lufsCard = panel.removeFromTop (188);
    g.setColour (Palette::surfaceCard);
    g.fillRoundedRectangle (lufsCard.toFloat(), 10.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (lufsCard.toFloat(), 10.0f, 1.0f);

    auto inner = lufsCard.reduced (14, 12);

    // Integrated LUFS (primary hero number)
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
    g.drawText ("INTEGRATED LUFS", inner.removeFromTop (14), juce::Justification::centredLeft);

    auto intRow = inner.removeFromTop (38);
    g.setColour (Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (30.0f, juce::Font::bold)));
    g.drawText (formatLufs (integratedLufs), intRow, juce::Justification::centredLeft);

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (12.0f)));
    g.drawText ("LUFS", intRow.withTrimmedLeft (86).withTrimmedTop (10), juce::Justification::centredLeft);

    inner.removeFromTop (6);
    g.setColour (Palette::gridLine);
    g.drawHorizontalLine (inner.getY(), static_cast<float> (inner.getX()), static_cast<float> (inner.getRight()));
    inner.removeFromTop (8);

    // Short-Term & Momentary side by side
    auto midRow = inner.removeFromTop (44);
    auto leftHalf = midRow.removeFromLeft (midRow.getWidth() / 2);
    auto rightHalf = midRow;

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.0f, juce::Font::bold)));
    g.drawText ("SHORT-TERM", leftHalf.removeFromTop (13), juce::Justification::centredLeft);
    g.drawText ("MOMENTARY",  rightHalf.removeFromTop (13), juce::Justification::centredLeft);

    g.setColour (Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (19.0f, juce::Font::bold)));
    g.drawText (formatLufs (shortTermLufs), leftHalf, juce::Justification::centredLeft);
    g.drawText (formatLufs (momentaryLufs), rightHalf, juce::Justification::centredLeft);

    inner.removeFromTop (6);
    g.setColour (Palette::gridLine);
    g.drawHorizontalLine (inner.getY(), static_cast<float> (inner.getX()), static_cast<float> (inner.getRight()));
    inner.removeFromTop (8);

    // Max Peak readout
    const float maxPk = audioProcessor.getMaxPeakDb();
    const bool isClipping = (maxPk >= -0.3f);
    auto pkRow = inner;

    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
    g.drawText ("MAX PEAK", pkRow.removeFromLeft (80), juce::Justification::centredLeft);

    g.setColour (isClipping ? Palette::meterRed : Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (16.5f, juce::Font::bold)));
    const juce::String pkStr = (maxPk <= -100.0f) ? "-inf dB" : (juce::String (maxPk, 1) + " dBFS");
    g.drawText (pkStr, pkRow, juce::Justification::centredRight);

    panel.removeFromTop (12);

    // 2. Bottom Card: Stereo Peak Meter + Correlation
    g.setColour (Palette::surfaceCard);
    g.fillRoundedRectangle (panel.toFloat(), 10.0f);
    g.setColour (Palette::borderSubtle);
    g.drawRoundedRectangle (panel.toFloat(), 10.0f, 1.0f);

    auto bottomInner = panel.reduced (14, 12);
    auto corrArea = bottomInner.removeFromBottom (46);
    bottomInner.removeFromBottom (10);

    drawLevelMeter (g, bottomInner);
    drawCorrelationBar (g, corrArea);
}

void ClarityMeterAudioProcessorEditor::drawLevelMeter (juce::Graphics& g, juce::Rectangle<int> area)
{
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
    g.drawText ("STEREO OUTPUT (dBFS)", area.removeFromTop (16), juce::Justification::centredLeft);
    area.removeFromTop (6);

    auto drawBar = [&] (juce::Rectangle<int> r, float dbVal, float holdDb, const char* chLabel)
    {
        g.setColour (Palette::textSecondary);
        g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
        g.drawText (chLabel, r.removeFromLeft (18), juce::Justification::centredLeft);

        const auto track = r.toFloat().reduced (0.0f, 3.0f);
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

        // Peak hold tick
        const float holdNorm = juce::jlimit (0.0f, 1.0f, (holdDb + 60.0f) / 60.0f);
        if (holdNorm > 0.01f)
        {
            const float hx = track.getX() + track.getWidth() * holdNorm;
            g.setColour (holdDb >= -1.0f ? Palette::meterRed : Palette::textPrimary);
            g.fillRect (hx - 1.0f, track.getY(), 2.0f, track.getHeight());
        }
    };

    const int barH = juce::jmin (26, (area.getHeight() - 22) / 2);
    drawBar (area.removeFromTop (barH), displayPeakDbL, holdPeakDbL, "L");
    area.removeFromTop (4);
    drawBar (area.removeFromTop (barH), displayPeakDbR, holdPeakDbR, "R");

    // Scale ticks under bars
    auto tickRow = area.removeFromTop (16).withTrimmedLeft (18);
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (9.5f)));
    const int ticks[] = { -60, -36, -24, -12, -6, 0 };
    for (int t : ticks)
    {
        const float norm = static_cast<float> (t + 60) / 60.0f;
        const int x = tickRow.getX() + static_cast<int> (norm * static_cast<float> (tickRow.getWidth()));
        g.drawText (juce::String (t), x - 12, tickRow.getY(), 24, 14, juce::Justification::centred);
    }
}

void ClarityMeterAudioProcessorEditor::drawCorrelationBar (juce::Graphics& g, juce::Rectangle<int> area)
{
    auto titleRow = area.removeFromTop (16);
    g.setColour (Palette::textSecondary);
    g.setFont (juce::Font (juce::FontOptions (10.5f, juce::Font::bold)));
    g.drawText ("PHASE CORRELATION", titleRow.removeFromLeft (130), juce::Justification::centredLeft);

    g.setColour (displayCorr < 0.0f ? Palette::meterRed : Palette::textPrimary);
    g.setFont (juce::Font (juce::FontOptions (11.0f, juce::Font::bold)));
    g.drawText (juce::String (displayCorr, 2), titleRow, juce::Justification::centredRight);

    area.removeFromTop (4);
    const auto track = area.removeFromTop (12).toFloat();
    g.setColour (Palette::pillBg);
    g.fillRoundedRectangle (track, 4.0f);

    const float midX = track.getCentreX();
    const float valX = midX + juce::jlimit (-1.0f, 1.0f, displayCorr) * (track.getWidth() * 0.5f);

    g.setColour (displayCorr >= 0.0f ? Palette::accentBlue : Palette::meterRed);
    const float leftX = std::min (midX, valX);
    const float w = std::max (2.0f, std::abs (valX - midX));
    g.fillRoundedRectangle (leftX, track.getY(), w, track.getHeight(), 3.0f);

    // Center zero divider
    g.setColour (Palette::textSecondary);
    g.fillRect (midX - 0.5f, track.getY() - 1.0f, 1.0f, track.getHeight() + 2.0f);

    auto labelRow = area;
    g.setFont (juce::Font (juce::FontOptions (9.5f)));
    g.drawText ("-1", labelRow, juce::Justification::centredLeft);
    g.drawText ("0",  labelRow, juce::Justification::centred);
    g.drawText ("+1", labelRow, juce::Justification::centredRight);
}
