#include "ui/PlayModel.h"

#include <algorithm>
#include <cmath>

namespace bb::play
{

namespace
{
constexpr int majorScale[7] { 0, 2, 4, 5, 7, 9, 11 };
constexpr int minorScale[7] { 0, 2, 3, 5, 7, 8, 10 };

// Nota do grau d (passa de 6: sobe uma oitava por volta) relativa ao tom.
int degreeOffset (int degree, bool minor)
{
    const auto* scale = minor ? minorScale : majorScale;
    return scale[degree % 7] + 12 * (degree / 7);
}

const char* const noteNames[12] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };
} // namespace

PadMode initialPadMode (const tl::Instrument& instrument)
{
    return tl::isDrumInstrument (instrument) ? PadMode::bateria : PadMode::acordes;
}

std::array<int, 4> chordForPad (int pad, int key, bool minor)
{
    pad = juce::jlimit (0, numPads - 1, pad);
    key = juce::jlimit (0, 11, key);
    const int degree = pad % 7;
    const int up = pad == 7 ? 12 : 0;
    const int root = 60 + key + degreeOffset (degree, minor) + up;
    const int third = 60 + key + degreeOffset (degree + 2, minor) + up;
    const int fifth = 60 + key + degreeOffset (degree + 4, minor) + up;
    return { root - 12, root, third, fifth };
}

juce::String chordName (int pad, int key, bool minor)
{
    const auto c = chordForPad (pad, key, minor);
    const int third = c[2] - c[1], fifth = c[3] - c[1];
    juce::String quality;
    if (third == 3 && fifth == 6)
        quality = juce::String (juce::CharPointer_UTF16 (L"°"));
    else if (third == 3)
        quality = "m";
    else if (fifth == 8)
        quality = "+";
    return juce::String (noteNames[c[1] % 12]) + quality;
}

int chordVelocity (int velocity)
{
    return juce::jmin (105, velocity);
}

int pcKeyToSemitone (juce::juce_wchar key)
{
    if (key == 0x00e7 || key == 0x00c7)   // ç / Ç
        key = ';';
    switch (juce::CharacterFunctions::toLowerCase (key))
    {
        case 'a': return 0;
        case 'w': return 1;
        case 's': return 2;
        case 'e': return 3;
        case 'd': return 4;
        case 'f': return 5;
        case 't': return 6;
        case 'g': return 7;
        case 'y': return 8;
        case 'h': return 9;
        case 'u': return 10;
        case 'j': return 11;
        case 'k': return 12;
        case 'o': return 13;
        case 'l': return 14;
        case 'p': return 15;
        case ';': return 16;
        default:  return -1;
    }
}

int applyVelocityCurve (int velocity, int curve)
{
    if (velocity <= 0)
        return 0;
    if (curve == 3)
        return defaultVelocity;
    static constexpr double exponents[3] { 0.6, 1.0, 1.6 };
    const double e = exponents[juce::jlimit (0, 2, curve)];
    const double v = juce::jlimit (1, 127, velocity) / 127.0;
    return juce::jlimit (1, 127, juce::roundToInt (127.0 * std::pow (v, e)));
}

int playedNote (int base, int octave, int transpose)
{
    return juce::jlimit (0, 127, base + octave * 12 + transpose);
}

std::pair<int, int> keyboardRange (int numKeys, int octave)
{
    if (numKeys >= 88)
        return { 21, 108 };
    const int octaves = (numKeys - 1) / 12;
    const int lo = juce::jlimit (0, 127 - numKeys + 1, 60 - (octaves / 2) * 12 + octave * 12);
    return { lo, lo + numKeys - 1 };
}

juce::String noteName (int note)
{
    return juce::String (noteNames[note % 12]) + juce::String (note / 12 - 1);
}

int padForMidiNote (std::vector<int>& learned, int note)
{
    if (note < 0 || note > 127)
        return -1;
    for (size_t i = 0; i < learned.size(); ++i)
        if (learned[i] == note)
            return (int) i;
    if ((int) learned.size() >= numPads)
        return -1;
    learned.push_back (note);
    return (int) learned.size() - 1;
}

juce::String padsMidiToString (const std::vector<int>& learned)
{
    juce::StringArray parts;
    for (int n : learned)
        parts.add (juce::String (n));
    return parts.joinIntoString (",");
}

std::vector<int> padsMidiFromString (const juce::String& text)
{
    std::vector<int> learned;
    juce::StringArray parts;
    parts.addTokens (text, ",", "");
    for (const auto& part : parts)
    {
        const auto t = part.trim();
        if (t.isEmpty() || ! t.containsOnly ("0123456789"))
            continue;
        const int n = t.getIntValue();
        if (n <= 127 && std::find (learned.begin(), learned.end(), n) == learned.end() && (int) learned.size() < numPads)
            learned.push_back (n);
    }
    return learned;
}

} // namespace bb::play
