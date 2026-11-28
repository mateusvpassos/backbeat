#pragma once

#include "capture/ProcessLoopbackCapture.h"
#include "engine/AudioEngine.h"

namespace bb
{

// Slots dos programas capturados (pura, sem COM): `current` tem maxAppSources posições ("" = livre).
// Quem continua em `wanted` mantém o slot; os novos ocupam os livres na ordem de `wanted`; o que passar de
// maxAppSources fica sem slot. Nomes em minúsculas, sem repetidos.
inline juce::StringArray assignAppSlots (const juce::StringArray& current, const juce::StringArray& wanted)
{
    juce::StringArray want;
    for (const auto& w : wanted)
        if (const auto exe = w.trim().toLowerCase(); exe.isNotEmpty())
            want.addIfNotAlreadyThere (exe);

    juce::StringArray slots;
    for (int k = 0; k < maxAppSources; ++k)
    {
        const auto exe = current[k].trim().toLowerCase();
        slots.add (want.contains (exe) && ! slots.contains (exe) ? exe : juce::String());
    }
    for (const auto& exe : want)
    {
        if (slots.contains (exe))
            continue;
        const int free = slots.indexOf (juce::String());
        if (free < 0)
            break;
        slots.set (free, exe);
    }
    return slots;
}

// Programas abertos com janela visível (exe em minúsculas), sem repetidos, em ordem alfabética.
juce::StringArray listRunningApps();

// Capturas por processo dos programas usados pelas faixas (thread de mensagens). Cada programa desejado
// ganha um slot fixo do motor (AudioEngine::setAppStream) enquanto continuar desejado, e para cada um:
//   - acha o processo principal (ex.: chrome.exe) e captura a árvore dele;
//   - se o programa fechar/reabrir ou a captura cair, tenta de novo a cada 2 s;
//   - se a taxa do ASIO mudar, reinicia na taxa nova.
class AppCaptures
{
public:
    explicit AppCaptures (AudioEngine&);
    ~AppCaptures();

    // Escolhe os slots (até 4 distintos, minúsculas; o resto fica sem slot) e para as capturas dos slots
    // que mudaram. Não inicia nada: publique as origens das faixas com slotFor() e depois chame startNew().
    void setWanted (const juce::StringArray& exes);
    void startNew();                                  // inicia as capturas dos slots recém-escolhidos
    int slotFor (const juce::String& exe) const;      // -1 sem slot
    bool isCapturing (const juce::String& exe) const;
    juce::String statusFor (const juce::String& exe) const;

    void poll();                 // ~2x por segundo


private:
    struct Slot
    {
        juce::String exe;        // "" = livre
        std::unique_ptr<ProcessLoopbackCapture> capture;
        juce::String status;
        double captureRate = 0.0;
        double nextRetryMs = 0.0;
    };

    void tryStart (int slot);
    void stopCapture (int slot);
    void pollSlot (int slot);

    AudioEngine& engine;
    Slot slots[maxAppSources];
};

} // namespace bb
