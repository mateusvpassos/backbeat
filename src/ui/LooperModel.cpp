#include "ui/LooperModel.h"

#include "looper/LooperSession.h"

#include <cmath>

namespace bb::lm
{

juce::String formatSeconds (double seconds)
{
    return juce::String (juce::jmax (0.0, seconds), 2).replaceCharacter ('.', ',') + " s";
}

juce::String loopSizeText (looper::Pos master, double sampleRate, double bpm, int beatsPerBar)
{
    if (master <= 0 || sampleRate <= 0.0)
        return L"Sem loop";
    const double secs = (double) master / sampleRate;
    const double barSecs = 60.0 / juce::jmax (1.0, bpm) * juce::jmax (1, beatsPerBar);
    const double bars = secs / barSecs;
    const double rounded = std::round (bars);
    if (rounded >= 1.0 && std::abs (bars - rounded) < 0.01)
        return barsText ((int) rounded) + L" · " + formatSeconds (secs);
    return formatSeconds (secs);
}

juce::String barsText (int bars)
{
    if (bars <= 0)
        return L"Livre";
    return juce::String (bars) + (bars == 1 ? L" compasso" : L" compassos");
}

juce::String layersText (int layers)
{
    if (layers <= 0)
        return {};
    return juce::String (layers) + (layers == 1 ? L" camada" : L" camadas");
}

juce::String loopStateCaption (looper::LoopState state, bool waitingForSound, bool countingIn, double elapsedSeconds, int countBeats)
{
    switch (state)
    {
        case looper::LoopState::recording: return L"Gravando · " + formatSeconds (elapsedSeconds);
        case looper::LoopState::overdub:   return L"Overdub · " + formatSeconds (elapsedSeconds);
        case looper::LoopState::armed:
            if (waitingForSound)
                return L"Esperando som… toque";
            if (countingIn)
                return L"Contagem… " + juce::String (juce::jmax (1, countBeats));
            return L"Armado";
        case looper::LoopState::empty:
        case looper::LoopState::playing:
            break;
    }
    return {};
}

juce::String trimText (looper::Pos length, double sampleRate)
{
    return L"Tamanho " + formatSeconds (sampleRate > 0.0 ? (double) length / sampleRate : 0.0);
}

int loopIndexForKey (int keyCode)
{
    if ((keyCode & 0x10000) != 0 || keyCode < '1' || keyCode > '9')
        return -1;
    return keyCode - '1';
}

bool isBusy (looper::LoopState s)
{
    return s == looper::LoopState::armed || s == looper::LoopState::recording || s == looper::LoopState::overdub;
}

juce::String multText (int mult)
{
    return juce::String (mult) + juce::String (juce::CharPointer_UTF8 ("\xc3\x97"));
}

} // namespace bb::lm
