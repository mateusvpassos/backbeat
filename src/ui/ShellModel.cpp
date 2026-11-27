#include "ShellModel.h"

#include <cmath>

namespace bb
{

juce::String modeId (Mode m)
{
    switch (m)
    {
        case Mode::tocar:    return "tocar";
        case Mode::bateria:  return "bateria";
        case Mode::gravar:   return "gravar";
        case Mode::looper:   return "looper";
        case Mode::praticar: return "praticar";
    }
    return "bateria";
}

juce::String modeLabel (Mode m)
{
    switch (m)
    {
        case Mode::tocar:    return "Tocar";
        case Mode::bateria:  return "Bateria";
        case Mode::gravar:   return "Gravar";
        case Mode::looper:   return "Looper";
        case Mode::praticar: return "Praticar";
    }
    return "Bateria";
}

bool modeIsAvailable (Mode m) { return m == Mode::bateria || m == Mode::gravar; }

Mode modeFromId (const juce::String& id)
{
    for (auto m : allModes)
        if (modeIsAvailable (m) && modeId (m) == id)
            return m;
    return Mode::bateria;
}

std::optional<Mode> modeForShortcut (int keyCode, bool ctrl, bool shift, bool alt)
{
    if (! ctrl || shift || alt || (keyCode & 0x10000) != 0)
        return std::nullopt;
    if (keyCode < '1' || keyCode > '5')
        return std::nullopt;
    return allModes[(size_t) (keyCode - '1')];
}

juce::String formatClock (double seconds)
{
    const auto tenths = seconds > 0.0 ? (juce::int64) std::floor (seconds * 10.0) : 0;
    const auto total = tenths / 10;
    return juce::String::formatted ("%02lld:%02lld.%lld", total / 60, total % 60, tenths % 10);
}

juce::String formatBarBeat (double seconds, double bpm, int beatsPerBar)
{
    const auto perBar = (juce::int64) juce::jmax (1, beatsPerBar);
    const auto beats = seconds > 0.0 ? (juce::int64) std::floor (seconds * bpm / 60.0) : 0;
    return juce::String (beats / perBar + 1) + "." + juce::String (beats % perBar + 1);
}

} // namespace bb
