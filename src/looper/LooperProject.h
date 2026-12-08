#pragma once

// Modelo salvo do looper (chave `looper` do projeto.json). Os WAVs das camadas (audio/looper/<loopId>-<n>.wav)
// ficam em LayerFiles. Desfazer/refazer de camadas e de aparar não são salvos.

#include <juce_core/juce_core.h>

#include <cstdint>
#include <vector>

namespace bb::looper
{

struct LoopData
{
    juce::String id, name;
    std::uint32_t colour = 0xff2dd4bf;    // ARGB
    juce::String sourceInstrumentId;      // instrumento de origem (id); "" = nenhum
    juce::String legacySourceTrackId;     // só leitura: faixa de origem de projetos antigos (LooperSession::load converte)
    int mult = 1;                         // 1, 2, 4, 8
    float gain = 0.9f;                    // 0..1,2
    bool muted = false;
    std::vector<juce::String> layers;     // caminhos relativos a audio/ ("looper/<id>-<n>.wav")
};

struct LooperProject
{
    std::int64_t masterLength = 0;   // amostras; 0 = nenhum loop gravado
    bool sync = true;
    int bars = 0;                    // 0 = livre
    float gain = 1.0f;               // volume geral
    std::vector<LoopData> loops;
};

juce::var toVar (const LooperProject&);
LooperProject fromVar (const juce::var&);   // chave ausente/inválida = looper vazio

// Paleta de 8 cores da família, pela ordem de criação dos loops.
std::uint32_t loopColour (int index) noexcept;

// "looper/<loopId>-<n>.wav" (relativo a audio/).
juce::String layerFileName (const juce::String& loopId, int n);
// n do nome de camada ("looper/abc-3.wav" → 3); -1 se não for desse loop ou desse formato.
int layerNumber (const juce::String& relativePath, const juce::String& loopId);
// Caminho de camada aceito do JSON: "looper/<nome>" sem pastas, "..", barra invertida nem ":" (nunca sai de audio/looper).
bool isLayerPath (const juce::String& relativePath);
// Nome de camada de algum loop ("<id>-<n>.wav", sem "-mix-"): só esses são apagados quando sobram.
bool isLayerFileName (const juce::String& fileName);

} // namespace bb::looper
