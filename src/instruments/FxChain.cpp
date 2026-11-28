#include "instruments/FxChain.h"

#include <algorithm>
#include <cmath>

namespace bb::inst
{

void FxChain::prepare (double sampleRate)
{
    sr = sampleRate;

    // Reverb do Overtone = convolução com ruído de 2,8 s × (1 − t/len)^2,4; aqui o juce::Reverb equivalente.
    juce::Reverb::Parameters rp;
    rp.roomSize = 0.82f;
    rp.damping = 0.45f;
    rp.wetLevel = 1.0f;
    rp.dryLevel = 0.0f;
    rp.width = 1.0f;
    reverb.setParameters (rp);
    reverb.setSampleRate (sampleRate);

    delayLine.assign ((size_t) (2.0 * sampleRate) + 8, 0.0f);

    paramCoef = (float) (1.0 - std::exp (-1.0 / (0.03 * sampleRate)));
    timeCoef = (float) (1.0 - std::exp (-1.0 / (0.05 * sampleRate)));

    const double w0 = 2.0 * juce::MathConstants<double>::pi * 3200.0 / sampleRate;
    const double alpha = std::sin (w0) / (2.0 * std::pow (10.0, 1.0 / 20.0));
    const double cosw = std::cos (w0);
    const double a0 = 1.0 + alpha;
    b1 = (float) ((1.0 - cosw) / a0);
    b0 = b2 = b1 * 0.5f;
    a1 = (float) (-2.0 * cosw / a0);
    a2 = (float) ((1.0 - alpha) / a0);

    reset();
}

void FxChain::reset()
{
    reverb.reset();
    std::fill (delayLine.begin(), delayLine.end(), 0.0f);
    writePos = 0;
    z1 = z2 = 0;
    snapParams = true;
}

void FxChain::setTargets (float reverbKnob, float delayKnob, double bpm) noexcept
{
    revTarget = reverbKnob * 0.9f;
    delTarget = delayKnob * 0.7f;
    fbTarget = std::min (0.75f, delayKnob * 0.8f);
    const double seconds = std::min (2.0, 60.0 / std::max (1.0, bpm) * 0.75);
    delayTarget = (float) (seconds * sr);

    if (snapParams)
    {
        snapParams = false;
        revSend = revTarget;
        delSend = delTarget;
        feedback = fbTarget;
        delaySamples = delayTarget;
    }
}

void FxChain::process (const float* mono, float* left, float* right, int numSamples) noexcept
{
    const int size = (int) delayLine.size();
    if (size == 0)   // sem prepare(): só silêncio
    {
        std::fill (left, left + numSamples, 0.0f);
        std::fill (right, right + numSamples, 0.0f);
        return;
    }

    for (int i = 0; i < numSamples; ++i)
    {
        revSend += (revTarget - revSend) * paramCoef;
        delSend += (delTarget - delSend) * paramCoef;
        feedback += (fbTarget - feedback) * paramCoef;
        delaySamples += (delayTarget - delaySamples) * timeCoef;

        const float x = mono[i];

        // leitura fracionária do delay
        float readPos = (float) writePos - delaySamples;
        while (readPos < 0)
            readPos += (float) size;
        const int i0 = std::min ((int) readPos, size - 1);
        const int i1 = (i0 + 1) % size;
        const float frac = readPos - (float) i0;
        const float delayed = delayLine[(size_t) i0] + (delayLine[(size_t) i1] - delayLine[(size_t) i0]) * frac;

        const float toned = b0 * delayed + z1;
        z1 = b1 * delayed - a1 * toned + z2;
        z2 = b2 * delayed - a2 * toned;

        delayLine[(size_t) writePos] = x * delSend + toned * feedback;
        writePos = (writePos + 1) % size;

        revL[i] = revR[i] = x * revSend;
        left[i] = x + toned;
        right[i] = x + toned;
    }

    reverb.processStereo (revL, revR, numSamples);
    for (int i = 0; i < numSamples; ++i)
    {
        left[i] += revL[i];
        right[i] += revR[i];
    }
}

} // namespace bb::inst
