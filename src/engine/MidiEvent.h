#pragma once

#include <cstdint>

namespace bb
{

// Dispositivos MIDI abertos ao mesmo tempo (índices 1..maxMidiInputs; 0 = teclado do PC e pads).
constexpr int maxMidiInputs = 8;

// Mensagem MIDI curta (até 3 bytes) com o horário de chegada.
// timeSec usa a mesma base de juce::Time::getMillisecondCounterHiRes() * 0.001,
// que é a base dos timestamps de juce::MidiInput.
struct MidiEvent
{
    std::uint8_t data[3] {};
    std::uint8_t size = 0;
    double timeSec = 0.0;

    // Só na fila de monitoramento: nota/valor depois do mapeamento (-1 = descartado pelo perfil).
    std::int16_t mapped = -1;

    // Índice do dispositivo de origem: 0 = teclado do PC e pads; 1..maxMidiInputs = dispositivos abertos.
    std::uint8_t device = 0;

    // Nota de teste da janela de mapeamento ("testar"): vai só ao canal de instrumento em audição, sem mapeamento.
    bool audition = false;

    // Nota da tela Tocar/Praticar: vai só ao canal de instrumento indicado (-1 = não é endereçada), sem mapeamento.
    std::int8_t targetChannel = -1;
};

// Mensagem MIDI numa posição em amostras (gravação e reprodução de takes).
struct TimedMidi
{
    std::uint64_t samplePos = 0;
    std::uint8_t data[3] {};
    std::uint8_t size = 0;
    std::uint8_t slot = 0;   // faixa que grava o canal de instrumento que recebeu a mensagem (gravação)
};

} // namespace bb
