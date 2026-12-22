#pragma once

#include <juce_audio_processors/juce_audio_processors.h>

#include "timeline/MidiClip.h"
#include "timeline/Project.h"

#include <functional>
#include <memory>
#include <vector>

namespace bb::tl
{

using EffectChain = std::vector<std::unique_ptr<juce::AudioPluginInstance>>;

struct EffectRenderJob
{
    juce::File source, dest;            // dest = WAV novo (float 32, estéreo). source vazio = só as notas
    std::vector<SequenceEvent> notes;   // vão para o primeiro da cadeia (o instrumento); posições da timeline
    double sampleRate = 48000.0;        // só sem source
    float gainL = 1.0f, gainR = 1.0f;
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
EffectRenderResult renderEffects (const EffectRenderJob&, const std::vector<juce::AudioPluginInstance*>&,
                                  const std::function<bool (float)>& progress = {});
EffectRenderResult renderEffects (const EffectRenderJob&, EffectChain&, const std::function<bool (float)>& progress = {});

// O pedido que toca as notas da faixa pelo instrumento dela: um clipe (onlyClip) ou todos, do primeiro ao último, já
// com o volume e o pan do instrumento. Falta só `dest`.
EffectRenderJob notesRenderJob (const Project&, int trackIndex, const juce::String& onlyClip = {});
// Na cópia usada para exportar: saem os clipes de notas da faixa e entra o áudio deles (caminho absoluto).
void replaceNotesWithAudio (Track&, const juce::String& file, SamplePos start, SamplePos length);

} // namespace bb::tl
