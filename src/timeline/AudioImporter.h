#pragma once

#include <juce_audio_formats/juce_audio_formats.h>

#include "timeline/Project.h"

#include <functional>

namespace bb::tl
{

struct ImportResult
{
    bool ok = false;
    juce::String error;
    juce::File file;
    SamplePos length = 0;
};

// Converte qualquer arquivo suportado para WAV 24 bits estereo na taxa do projeto.
// Mono duplica nos dois canais. Grava num temporario e renomeia para um nome unico
// em destDir ("nome.wav", "nome (2).wav"...). progress (0..1) devolve false para cancelar.
// Roda fora da thread de audio e de mensagens (juce::Thread da interface).
ImportResult convertToProjectWav (const juce::File& source, const juce::File& destDir, int projectRate,
                                  const std::function<bool (float)>& progress = {});

} // namespace bb::tl
