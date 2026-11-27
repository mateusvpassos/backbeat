#pragma once

#include <juce_core/juce_core.h>

#include <array>
#include <optional>

namespace bb
{

// Modelo da casca do Studio: modos do trilho, atalhos e formatação do transporte. Só juce_core.
enum class Mode { tocar, bateria, gravar, looper, praticar };

constexpr std::array<Mode, 5> allModes { Mode::tocar, Mode::bateria, Mode::gravar, Mode::looper, Mode::praticar };

juce::String modeId (Mode);
juce::String modeLabel (Mode);
bool modeIsAvailable (Mode);                         // nesta fase: só bateria e gravar
Mode modeFromId (const juce::String&);               // indisponível ou desconhecido -> bateria

// Ctrl (sem Shift/Alt) + '1'..'5'. Ignora teclas com o bit 0x10000 (F-keys/setas do JUCE).
std::optional<Mode> modeForShortcut (int keyCode, bool ctrl, bool shift, bool alt);

juce::String formatClock (double seconds);           // "mm:ss.d"
juce::String formatBarBeat (double seconds, double bpm, int beatsPerBar);   // "compasso.tempo", 1-based

} // namespace bb
