#include "PluginProcessor.h"
#include "PluginEditor.h"
#include <algorithm>

ClarityMeterAudioProcessor::ClarityMeterAudioProcessor()
    : AudioProcessor (BusesProperties()
                        .withInput  ("Input",  juce::AudioChannelSet::stereo(), true)
                        .withOutput ("Output", juce::AudioChannelSet::stereo(), true))
{
}

void ClarityMeterAudioProcessor::updateKWeightingFilters (double sampleRate)
{
    const double fs = (sampleRate > 8000.0) ? sampleRate : 48000.0;
    constexpr double pi = 3.14159265358979323846;

    // ITU-R BS.1770-4 Stage 1: High-shelf pre-filter (+3.999843853973347 dB)
    {
        const double db = 3.999843853973347;
        const double f0 = 1681.974450955533;
        const double Q  = 0.7071752369554196;
        const double K  = std::tan (pi * f0 / fs);
        const double Vh = std::pow (10.0, db / 20.0);
        const double Vb = std::pow (Vh, 0.4996667741545416);

        const double a0 = 1.0 + K / Q + K * K;
        shelfL.b0 = (Vh + Vb * K / Q + K * K) / a0;
        shelfL.b1 = 2.0 * (K * K - Vh) / a0;
        shelfL.b2 = (Vh - Vb * K / Q + K * K) / a0;
        shelfL.a1 = 2.0 * (K * K - 1.0) / a0;
        shelfL.a2 = (1.0 - K / Q + K * K) / a0;
        shelfR = shelfL;
    }

    // ITU-R BS.1770-4 Stage 2: High-pass RLB weighting filter
    {
        const double f0 = 38.13547087602444;
        const double Q  = 0.5003270373238773;
        const double K  = std::tan (pi * f0 / fs);

        const double a0 = 1.0 + K / Q + K * K;
        rlbL.b0 =  1.0 / a0;
        rlbL.b1 = -2.0 / a0;
        rlbL.b2 =  1.0 / a0;
        rlbL.a1 =  2.0 * (K * K - 1.0) / a0;
        rlbL.a2 = (1.0 - K / Q + K * K) / a0;
        rlbR = rlbL;
    }

    shelfL.reset();
    shelfR.reset();
    rlbL.reset();
    rlbR.reset();
}

void ClarityMeterAudioProcessor::prepareToPlay (double sampleRate, int /*samplesPerBlock*/)
{
    currentSampleRate.store (sampleRate, std::memory_order_relaxed);
    updateKWeightingFilters (sampleRate);

    samplesPerLoudnessBlock = juce::jmax (1, static_cast<int> (std::round (sampleRate * 0.1))); // 100 ms
    loudnessBlockSampleCounter = 0;
    loudnessBlockEnergySum = 0.0;
    loudnessFifo.reset();

    ringL.fill (0.0f);
    ringR.fill (0.0f);
    ringWriteIndex.store (0, std::memory_order_relaxed);

    // ~150 ms smoothing constant for stereo correlation
    corrCoeff = std::exp (-1.0 / (sampleRate * 0.15));
    corrDot = 0.0;
    corrEnergyL = 1e-12;
    corrEnergyR = 1e-12;

    resetMeters();
}

void ClarityMeterAudioProcessor::releaseResources()
{
}

bool ClarityMeterAudioProcessor::isBusesLayoutSupported (const BusesLayout& layouts) const
{
    const auto mainOut = layouts.getMainOutputChannelSet();
    if (mainOut != juce::AudioChannelSet::mono() && mainOut != juce::AudioChannelSet::stereo())
        return false;

    if (mainOut != layouts.getMainInputChannelSet())
        return false;

    return true;
}

void ClarityMeterAudioProcessor::processBlock (juce::AudioBuffer<float>& buffer, juce::MidiBuffer&)
{
    juce::ScopedNoDenormals noDenormals;

    const int numChannels = buffer.getNumChannels();
    const int numSamples  = buffer.getNumSamples();
    if (numChannels == 0 || numSamples == 0)
        return;

    float* outL = buffer.getWritePointer (0);
    float* outR = (numChannels > 1) ? buffer.getWritePointer (1) : nullptr;

    float blockPeakL = 0.0f;
    float blockPeakR = 0.0f;

    int writeIdx = ringWriteIndex.load (std::memory_order_relaxed);
    const int mode = monitorMode.load (std::memory_order_relaxed);

    for (int i = 0; i < numSamples; ++i)
    {
        const float l = outL[i];
        const float r = (outR != nullptr) ? outR[i] : l;

        blockPeakL = std::max (blockPeakL, std::abs (l));
        blockPeakR = std::max (blockPeakR, std::abs (r));

        // Write stereo samples to ring buffers (always pre-monitor)
        ringL[static_cast<size_t> (writeIdx)] = l;
        ringR[static_cast<size_t> (writeIdx)] = r;
        writeIdx = (writeIdx + 1) & (fifoCapacity - 1);

        // K-weighted loudness energy accumulation
        const double kl = rlbL.process (shelfL.process (static_cast<double> (l)));
        const double kr = rlbR.process (shelfR.process (static_cast<double> (r)));
        loudnessBlockEnergySum += (kl * kl + kr * kr);
        ++loudnessBlockSampleCounter;

        if (loudnessBlockSampleCounter >= samplesPerLoudnessBlock)
        {
            const float blockPower = static_cast<float> (
                loudnessBlockEnergySum / static_cast<double> (samplesPerLoudnessBlock));

            int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
            loudnessFifo.prepareToWrite (1, start1, size1, start2, size2);
            if (size1 > 0)
            {
                loudnessRing[static_cast<size_t> (start1)] = blockPower;
                loudnessFifo.finishedWrite (1);
            }

            loudnessBlockEnergySum = 0.0;
            loudnessBlockSampleCounter = 0;
        }

        // Stereo correlation exponential smoothing
        const double dl = static_cast<double> (l);
        const double dr = static_cast<double> (r);
        corrDot     = corrCoeff * corrDot     + (1.0 - corrCoeff) * (dl * dr);
        corrEnergyL = corrCoeff * corrEnergyL + (1.0 - corrCoeff) * (dl * dl);
        corrEnergyR = corrCoeff * corrEnergyR + (1.0 - corrCoeff) * (dr * dr);

        // Audition monitor mode (only alters output when Mono or Side is selected)
        if (outR != nullptr)
        {
            if (mode == MonitorMono)
            {
                const float mid = 0.5f * (l + r);
                outL[i] = mid;
                outR[i] = mid;
            }
            else if (mode == MonitorSide)
            {
                const float side = 0.5f * (l - r);
                outL[i] = side;
                outR[i] = -side;
            }
        }
    }

    ringWriteIndex.store (writeIdx, std::memory_order_release);

    // Smooth decay for instantaneous bar meters
    const float prevL = currentPeakL.load (std::memory_order_relaxed);
    const float prevR = currentPeakR.load (std::memory_order_relaxed);
    currentPeakL.store (std::max (blockPeakL, prevL * 0.88f), std::memory_order_relaxed);
    currentPeakR.store (std::max (blockPeakR, prevR * 0.88f), std::memory_order_relaxed);

    const float blockMaxLin = std::max (blockPeakL, blockPeakR);
    if (blockMaxLin > 1e-6f)
    {
        const float blockMaxDb = juce::Decibels::gainToDecibels (blockMaxLin, -120.0f);
        float prevMaxDb = maxPeakDb.load (std::memory_order_relaxed);
        while (blockMaxDb > prevMaxDb
               && ! maxPeakDb.compare_exchange_weak (prevMaxDb, blockMaxDb, std::memory_order_relaxed))
        {
        }
    }

    const double denom = std::sqrt (corrEnergyL * corrEnergyR);
    if (denom > 1e-9)
    {
        const float corr = static_cast<float> (juce::jlimit (-1.0, 1.0, corrDot / denom));
        stereoCorrelation.store (corr, std::memory_order_relaxed);
    }
    else
    {
        stereoCorrelation.store (1.0f, std::memory_order_relaxed);
    }
}

bool ClarityMeterAudioProcessor::copyLatestStereoSamples (float* destL, float* destR, int numSamples) const
{
    if (numSamples <= 0 || numSamples > fifoCapacity)
        return false;

    const int endIdx = ringWriteIndex.load (std::memory_order_acquire);
    int readIdx = (endIdx - numSamples) & (fifoCapacity - 1);

    for (int i = 0; i < numSamples; ++i)
    {
        destL[i] = ringL[static_cast<size_t> (readIdx)];
        destR[i] = ringR[static_cast<size_t> (readIdx)];
        readIdx = (readIdx + 1) & (fifoCapacity - 1);
    }
    return true;
}

int ClarityMeterAudioProcessor::popLoudnessBlocks (float* dest, int maxBlocks)
{
    const int available = loudnessFifo.getNumReady();
    const int toRead = juce::jmin (available, maxBlocks);
    if (toRead <= 0)
        return 0;

    int start1 = 0, size1 = 0, start2 = 0, size2 = 0;
    loudnessFifo.prepareToRead (toRead, start1, size1, start2, size2);

    int outIdx = 0;
    for (int i = 0; i < size1; ++i)
        dest[outIdx++] = loudnessRing[static_cast<size_t> (start1 + i)];
    for (int i = 0; i < size2; ++i)
        dest[outIdx++] = loudnessRing[static_cast<size_t> (start2 + i)];

    loudnessFifo.finishedRead (size1 + size2);
    return size1 + size2;
}

void ClarityMeterAudioProcessor::resetMeters() noexcept
{
    currentPeakL.store (0.0f, std::memory_order_relaxed);
    currentPeakR.store (0.0f, std::memory_order_relaxed);
    maxPeakDb.store (-120.0f, std::memory_order_relaxed);
}

juce::AudioProcessorEditor* ClarityMeterAudioProcessor::createEditor()
{
    return new ClarityMeterAudioProcessorEditor (*this);
}

void ClarityMeterAudioProcessor::getStateInformation (juce::MemoryBlock&)
{
}

void ClarityMeterAudioProcessor::setStateInformation (const void*, int)
{
}

juce::AudioProcessor* JUCE_CALLTYPE createPluginFilter()
{
    return new ClarityMeterAudioProcessor();
}
