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

bool modeIsAvailable (Mode m) { return m == Mode::tocar || m == Mode::bateria || m == Mode::gravar || m == Mode::looper; }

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

namespace
{
    juce::String channelName (const juce::StringArray& names, int channel)
    {
        return juce::isPositiveAndBelow (channel, names.size()) ? names[channel].trim() : juce::String();
    }
}

juce::String midiInputCaption (const tl::Source& s)
{
    if (s.midiInput.isEmpty())
        return L"Sem MIDI";
    if (s.midiInput == "pc")
        return L"Teclado do PC";
    return s.midiInputName.isNotEmpty() ? s.midiInputName : s.midiInput;
}

juce::String sourceCaption (const tl::Source& s, const juce::StringArray& inputNames, const juce::String& pluginName)
{
    switch (s.kind)
    {
        case tl::SourceKind::instrument:
            return midiInputCaption (s) + L" · " + (pluginName.isNotEmpty() ? pluginName : juce::String (L"sem instrumento"));
        case tl::SourceKind::app:
            return s.appExe;
        case tl::SourceKind::input:
        {
            const auto label = tl::sourceDefaultName (s);
            if (! sourceAvailable (s, inputNames, false, true))
                return label + L" · indisponível";
            auto text = label + L" · " + channelName (inputNames, s.inputLeft);
            if (s.inputRight >= 0)
                text << " / " << channelName (inputNames, s.inputRight);
            return text;
        }
        case tl::SourceKind::none: break;
    }
    return L"Sem origem";
}

bool sourceAvailable (const tl::Source& s, const juce::StringArray& inputNames, bool appCapturing, bool hasPlugin,
                      bool midiOpen)
{
    switch (s.kind)
    {
        case tl::SourceKind::input:
            return channelName (inputNames, s.inputLeft).isNotEmpty()
                && (s.inputRight < 0 || channelName (inputNames, s.inputRight).isNotEmpty());
        case tl::SourceKind::app:
            return appCapturing;
        case tl::SourceKind::instrument:
            return hasPlugin && (s.midiInput.isEmpty() || s.midiInput == "pc" || midiOpen);
        case tl::SourceKind::none: break;

    }
    return true;
}

juce::String uniqueFileStem (const juce::String& trackName, const juce::StringArray& taken)
{
    juce::String clean;
    bool lastWasSpace = true;   // também apara o começo
    for (auto p = trackName.getCharPointer(); ! p.isEmpty(); ++p)
    {
        auto c = *p;
        if (c < 32 || c == 127 || juce::String (R"(\/:*?"<>|)").containsChar (c) || juce::CharacterFunctions::isWhitespace (c))
            c = ' ';
        if (c == ' ' && lastWasSpace)
            continue;
        clean += juce::String::charToString (c);
        lastWasSpace = c == ' ';
    }
    constexpr int maxLength = 80;
    const auto trimEnd = [] (juce::String s)
    {
        while (s.endsWithChar (' ') || s.endsWithChar ('.'))
            s = s.dropLastCharacters (1);
        return s;
    };
    clean = trimEnd (clean.substring (0, maxLength));
    if (clean.isEmpty())
        clean = "faixa";

    // O Windows reserva o nome antes do primeiro ponto ("nul.mix" também é o dispositivo NUL).
    static const juce::StringArray reserved { "CON", "PRN", "AUX", "NUL",
                                              "COM1", "COM2", "COM3", "COM4", "COM5", "COM6", "COM7", "COM8", "COM9",
                                              "LPT1", "LPT2", "LPT3", "LPT4", "LPT5", "LPT6", "LPT7", "LPT8", "LPT9" };
    const auto base = clean.upToFirstOccurrenceOf (".", false, false);
    if (reserved.contains (base.trimEnd(), true))
        clean = trimEnd ((base.trimEnd() + "-faixa" + clean.substring (base.length())).substring (0, maxLength));

    const auto isTaken = [&taken] (const juce::String& name) { return taken.contains (name, true); };
    if (! isTaken (clean))
        return clean;
    for (int n = 2;; ++n)
    {
        const auto suffix = "-" + juce::String (n);
        if (const auto candidate = trimEnd (clean.substring (0, maxLength - suffix.length())) + suffix; ! isTaken (candidate))
            return candidate;
    }
}

} // namespace bb
