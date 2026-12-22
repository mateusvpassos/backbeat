#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "timeline/Project.h"

#include <functional>
#include <memory>
#include <vector>

namespace bb::tl
{

using EffectChain = std::vector<std::unique_ptr<juce::AudioPluginInstance>>;

struct EffectRenderJob
{
    juce::File source, dest;            // dest = WAV novo (float 32, estéreo)
    SamplePos offset = 0, length = 0;   // trecho do arquivo que o clipe usa
    SamplePos timelineStart = 0;        // posição do clipe (os efeitos leem o transporte)
    SamplePos maxTail = 0;              // quanto a cauda (reverb, delay) pode passar do fim
    double bpm = 120.0;
    int beatsPerBar = 4;
};

struct EffectRenderResult
{
    bool ok = false, cancelled = false;
    juce::String error;
    SamplePos length = 0;               // com a cauda que sobrou
};

// Passa um trecho de áudio pela cadeia, fora do tempo real, e grava um arquivo novo (o original fica). A latência
// dos plugins é descontada. A cadeia já vem com o estado aplicado. Qualquer thread que não a de áudio.
EffectRenderResult renderEffects (const EffectRenderJob&, EffectChain&, const std::function<bool (float)>& progress = {});

} // namespace bb::tl
