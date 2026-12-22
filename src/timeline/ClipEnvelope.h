#pragma once

#include <juce_audio_basics/juce_audio_basics.h>

#include "timeline/Project.h"

#include <algorithm>
#include <cmath>

namespace bb::tl
{

// Volume e fades de um clipe, iguais no player e nas exportações.
struct ClipEnvelope
{
    float gain = 1.0f;
    SamplePos fadeIn = 0, fadeOut = 0;

    bool isFlat() const noexcept { return gain == 1.0f && fadeIn <= 0 && fadeOut <= 0; }

    // Ganho na amostra `pos` (0..length-1 do clipe). Curva de potência constante: um cruzamento não afunda no meio.
    float at (SamplePos pos, SamplePos length) const noexcept
    {
        float g = gain;
        if (pos < fadeIn)
            g *= (float) std::sin (juce::MathConstants<double>::halfPi * ((double) pos + 0.5) / (double) fadeIn);
        if (const auto left = length - 1 - pos; left < fadeOut)
            g *= (float) std::sin (juce::MathConstants<double>::halfPi * ((double) left + 0.5) / (double) fadeOut);
        return g;
    }

    // Aplica nas amostras [0, n) do buffer, que correspondem a pos.. do clipe.
    void apply (juce::AudioBuffer<float>& b, int n, SamplePos pos, SamplePos length) const noexcept
    {
        if (isFlat())
            return;
        if (pos >= fadeIn && pos + n <= length - fadeOut)
        {
            b.applyGain (0, n, gain);
            return;
        }
        for (int i = 0; i < n; ++i)
        {
            const float g = at (pos + i, length);
            for (int ch = 0; ch < b.getNumChannels(); ++ch)
                b.getWritePointer (ch)[i] *= g;
        }
    }
};

inline ClipEnvelope envelopeOf (const Clip& c)
{
    ClipEnvelope e;
    e.gain = juce::Decibels::decibelsToGain (c.gainDb, -120.0f);
    e.fadeIn = std::clamp<SamplePos> (c.fadeIn, 0, c.length);
    e.fadeOut = std::clamp<SamplePos> (c.fadeOut, 0, c.length - e.fadeIn);
    return e;
}

// Como o clipe soa na faixa. Onde o áudio foi cortado no meio, 3 ms de fade evitam o estalo: a entrada usa as amostras
// logo ANTES do corte (o ataque da nota fica inteiro) e a saída, as últimas do clipe; clipes encostados viram um
// cruzamento curto. Corte que continua o mesmo som (S sem mover) e começo/fim do arquivo ficam intactos.
struct SoundingClip
{
    SamplePos start = 0, offset = 0, length = 0;
    ClipEnvelope envelope;
};

inline SoundingClip soundingClip (const std::vector<Clip>& clips, size_t index, int sampleRate)
{
    const auto& c = clips[index];
    SoundingClip s { c.start, c.offset, c.length, envelopeOf (c) };
    const auto edge = (SamplePos) (0.003 * sampleRate);
    const auto continues = [] (const Clip& a, const Clip& b)
    {
        return a.file == b.file && a.start + a.length == b.start && a.offset + a.length == b.offset && a.gainDb == b.gainDb
            && ! a.missing && ! b.missing;
    };
    if (s.envelope.fadeOut == 0 && c.offset + c.length < c.fileLength && ! (index + 1 < clips.size() && continues (c, clips[index + 1])))
        s.envelope.fadeOut = std::min (edge, c.length - s.envelope.fadeIn);
    if (s.envelope.fadeIn == 0 && c.offset > 0 && ! (index > 0 && continues (clips[index - 1], c)))
    {
        const auto pre = std::min ({ edge, c.offset, c.start });
        s.start -= pre;
        s.offset -= pre;
        s.length += pre;
        s.envelope.fadeIn = pre;
    }
    return s;
}

// Pan de -1 (esquerda) a 1 (direita): abaixa só o lado oposto, o centro não muda o volume.
inline float panLeft (float pan) noexcept  { return pan > 0.0f ? 1.0f - std::min (1.0f, pan) : 1.0f; }
inline float panRight (float pan) noexcept { return pan < 0.0f ? 1.0f + std::max (-1.0f, pan) : 1.0f; }

} // namespace bb::tl
