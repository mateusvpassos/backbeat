#pragma once

#include <juce_core/juce_core.h>

#include <functional>

namespace bb::tl
{

// WAV (44,1 ou 48 kHz) → MP3 estéreo de 320 kbps pelo codificador do próprio Windows (Media Foundation): nada a
// distribuir nem a licenciar. Fora da thread de mensagens. false + error (vazio = cancelado).
bool encodeMp3 (const juce::File& wav, const juce::File& mp3, juce::String& error,
                const std::function<bool (float)>& progress = {});

} // namespace bb::tl
