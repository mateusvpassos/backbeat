#pragma once

#include <juce_audio_devices/juce_audio_devices.h>

#include "engine/MidiEvent.h"
#include "mapping/MappingTable.h"
#include "util/SeqLock.h"
#include "util/SpscQueue.h"

#include <array>
#include <memory>

namespace bb
{

class AudioEngine;

// Slots dos dispositivos MIDI abertos (pura): `current` tem maxMidiInputs posições ("" = livre; o índice do
// dispositivo é posição + 1). Quem continua em `wanted` mantém o slot; os novos ocupam os livres na ordem de
// `wanted`; o que passar de maxMidiInputs fica sem slot. Ignora "" e "pc" (teclado do PC = índice 0).
inline std::array<juce::String, maxMidiInputs> assignMidiSlots (const std::array<juce::String, maxMidiInputs>& current,
                                                                const juce::StringArray& wanted)
{
    juce::StringArray want;
    for (const auto& w : wanted)
        if (w.isNotEmpty() && w != "pc")
            want.addIfNotAlreadyThere (w);

    const auto placed = [] (const std::array<juce::String, maxMidiInputs>& s, const juce::String& id)
    {
        for (const auto& x : s)
            if (x == id)
                return true;
        return false;
    };

    std::array<juce::String, maxMidiInputs> slots;
    for (size_t k = 0; k < slots.size(); ++k)
        if (current[k].isNotEmpty() && want.contains (current[k]) && ! placed (slots, current[k]))
            slots[k] = current[k];

    for (const auto& id : want)
    {
        if (placed (slots, id))
            continue;
        for (auto& s : slots)
            if (s.isEmpty())
            {
                s = id;
                break;
            }
    }
    return slots;
}

// Identificador com que abrir a entrada MIDI de uma faixa (pura): o próprio `identifier` se o dispositivo existe;
// senão, se exatamente um dispositivo tem o nome salvo (`name`), o identificador dele (o Windows muda o id quando
// o dispositivo troca de porta USB). "" e "pc" passam direto.
inline juce::String resolveMidiInput (const juce::String& identifier, const juce::String& name,
                                      const juce::Array<juce::MidiDeviceInfo>& devices)
{
    if (identifier.isEmpty() || identifier == "pc")
        return identifier;
    juce::String byName;
    int sameName = 0;
    for (const auto& d : devices)
    {
        if (d.identifier == identifier)
            return identifier;
        if (name.isNotEmpty() && d.name == name)
        {
            byName = d.identifier;
            ++sameName;
        }
    }
    return sameName == 1 ? byName : identifier;
}

// Abre as entradas MIDI usadas pelas faixas de instrumento (até maxMidiInputs) e repassa as mensagens:
//   - para a fila do AudioEngine, cruas e marcadas com o índice do dispositivo (o motor roteia por faixa);
//   - para uma fila de monitoramento que a UI lê (mostrar a última nota).
// Os callbacks rodam em threads MIDI do JUCE (possivelmente várias ao mesmo tempo); um SpinLock curto
// serializa os produtores das filas SPSC. Sem alocação nem I/O.
// DÍVIDA TÉCNICA: o SpinLock existe só porque vários dispositivos viram um produtor só; o ideal seria uma
// fila SPSC por porta, drenada pelo motor e pela UI. Sem redesenho por ora (o trecho protegido é curto).
class MidiInputRouter final
{
public:
    explicit MidiInputRouter (AudioEngine& engine);
    ~MidiInputRouter();

    // Lista e abertura: thread de mensagens.
    static juce::Array<juce::MidiDeviceInfo> availableDevices();

    // Abre os dispositivos de `identifiers` (até 8) e fecha os outros; quem continua mantém o índice.
    // "" e "pc" são ignorados. Dispositivo que não abre fica sem índice (indexFor = -1) e só é tentado de novo
    // quando o conjunto muda ou com retryFailed (botão Atualizar), que também fecha as portas de dispositivos que
    // sumiram (desconectados com a porta aberta) para reabrir quando voltarem.
    void setWanted (const juce::StringArray& identifiers, bool retryFailed = false);

    // Índice (1..maxMidiInputs) com que o dispositivo chega ao motor; "pc" = 0; -1 = não aberto / vazio.
    int indexFor (const juce::String& identifier) const;
    bool isOpen (const juce::String& identifier) const { return indexFor (identifier) > 0; }

    void closeAll();

    // Fila de monitoramento (consumida pela UI): mensagem crua + resultado do mapeamento em `mapped`.
    bool popMonitorEvent (MidiEvent& e) noexcept { return monitorQueue.pop (e); }

    // Mapeamento só para a exibição do monitor (o motor aplica o de cada faixa). Thread de mensagens.
    void setMapping (const MappingTable& table) noexcept { mapping.store (table); }

private:
    struct Port final : private juce::MidiInputCallback
    {
        Port (MidiInputRouter& r, int i) : router (r), index (i) {}
        ~Port() override { close(); }
        bool open (const juce::String& identifier);
        void close();
        bool isOpen() const noexcept { return input != nullptr; }

        MidiInputRouter& router;
        const int index;
        std::unique_ptr<juce::MidiInput> input;
        juce::String identifier;

    private:
        void handleIncomingMidiMessage (juce::MidiInput*, const juce::MidiMessage&) override;
    };

    void handle (int device, const juce::MidiMessage&);

    AudioEngine& engine;
    SeqLock<MappingTable> mapping { MappingTable::identity() };
    std::array<std::unique_ptr<Port>, maxMidiInputs> ports;
    std::array<juce::String, maxMidiInputs> slots;   // slot atribuído (aberto ou não)
    juce::SpinLock producerLock;
    SpscQueue<MidiEvent, 256> monitorQueue;
};

} // namespace bb
