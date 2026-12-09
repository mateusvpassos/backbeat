#include <juce_core/juce_core.h>

#include "ui/PlayModel.h"

namespace bb::testing
{

class PlayModelTests final : public juce::UnitTest
{
public:
    PlayModelTests() : juce::UnitTest ("PlayModel", "Backbeat") {}

    void runTest() override
    {
        using namespace bb::play;
        using Chord = std::array<int, 4>;
        const auto dim = juce::String (juce::CharPointer_UTF16 (L"°"));

        beginTest (L"acordes diatônicos");
        expect (chordForPad (0, 0, false) == Chord { 48, 60, 64, 67 });
        expect (chordForPad (1, 0, false) == Chord { 50, 62, 65, 69 });
        expect (chordForPad (6, 0, false) == Chord { 59, 71, 74, 77 });
        expect (chordForPad (7, 0, false) == Chord { 60, 72, 76, 79 });
        expect (chordForPad (0, 9, true) == Chord { 57, 69, 72, 76 });
        expect (chordForPad (4, 2, false) == Chord { 57, 69, 73, 76 });   // V de ré maior (lá maior)
        expectEquals (chordVelocity (127), 105);
        expectEquals (chordVelocity (80), 80);

        beginTest (L"nomes dos acordes");
        expectEquals (chordName (0, 0, false), juce::String ("C"));
        expectEquals (chordName (1, 0, false), juce::String ("Dm"));
        expectEquals (chordName (6, 0, false), "B" + dim);
        expectEquals (chordName (7, 0, false), juce::String ("C"));
        expectEquals (chordName (0, 9, true), juce::String ("Am"));
        expectEquals (chordName (1, 9, true), "B" + dim);
        expectEquals (chordName (2, 9, true), juce::String ("C"));
        expectEquals (chordName (0, 1, false), juce::String ("C#"));

        beginTest (L"teclado do PC");
        expectEquals (pcKeyToSemitone ('a'), 0);
        expectEquals (pcKeyToSemitone ('w'), 1);
        expectEquals (pcKeyToSemitone ('A'), 0);
        expectEquals (pcKeyToSemitone (';'), 16);
        expectEquals (pcKeyToSemitone ((juce::juce_wchar) 0xe7), 16);
        expectEquals (pcKeyToSemitone ('z'), -1);
        expectEquals (pcKeyToSemitone ('1'), -1);
        expectEquals (pcKeyToSemitone ('k'), 12);
        expectEquals (pcKeyToSemitone ('p'), 15);

        beginTest (L"curva de força");
        expectEquals (applyVelocityCurve (64, 0), 84);
        expectEquals (applyVelocityCurve (64, 1), 64);
        expectEquals (applyVelocityCurve (64, 2), 42);
        expectEquals (applyVelocityCurve (64, 3), 100);
        expectEquals (applyVelocityCurve (127, 2), 127);
        expectEquals (applyVelocityCurve (1, 2), 1);
        expectEquals (applyVelocityCurve (0, 0), 0);

        beginTest (L"nota tocada e teclado na tela");
        expectEquals (playedNote (60, 1, -2), 70);
        expectEquals (playedNote (120, 3, 11), 127);
        expectEquals (playedNote (5, -3, -11), 0);
        expect (keyboardRange (25, 0) == std::make_pair (48, 72));
        expect (keyboardRange (25, 1) == std::make_pair (60, 84));
        expect (keyboardRange (49, 0) == std::make_pair (36, 84));
        expect (keyboardRange (88, 2) == std::make_pair (21, 108));
        expect (keyboardRange (61, 3).second <= 127);
        expectEquals (noteName (60), juce::String ("C4"));

        beginTest (L"modo inicial dos pads: Bateria para instrumento de bateria, senão Acordes");
        {
            tl::Instrument keys, drums, mapped, sons, other;
            keys.input.kind = tl::InputKind::midi;
            expect (initialPadMode (keys) == PadMode::acordes, "sem plugin: Acordes");
            sons = keys;
            sons.plugin.path = "builtin:sons";
            expect (initialPadMode (sons) == PadMode::acordes, "Sons Backbeat: Acordes");
            drums = keys;
            drums.plugin.path = "builtin:bateria";
            expect (initialPadMode (drums) == PadMode::bateria, "Bateria Backbeat: Bateria");
            mapped = sons;
            mapped.profile = "EDRUM";
            expect (initialPadMode (mapped) == PadMode::acordes, "Sons Backbeat ignora perfil: Acordes");
            mapped.plugin.path = "C:/VST3/Drums.vst3";
            expect (initialPadMode (mapped) == PadMode::bateria, "VST3 com perfil de mapeamento: Bateria");
            other = keys;
            other.plugin.path = "C:/Plugins/Serum.vst3";
            expect (initialPadMode (other) == PadMode::acordes, "VST3 qualquer: Acordes");
        }

        beginTest (L"pads do teclado MIDI: primeira batida liga ao próximo pad livre");
        {
            std::vector<int> learned;
            expectEquals (padForMidiNote (learned, 36), 0);
            expectEquals (padForMidiNote (learned, 38), 1);
            expectEquals (padForMidiNote (learned, 36), 0, L"nota já ligada: o mesmo pad");
            for (int n = 40; n < 46; ++n)
                expectEquals (padForMidiNote (learned, n), n - 38);
            expectEquals ((int) learned.size(), 8);
            expectEquals (padForMidiNote (learned, 50), -1, L"9ª nota: ignorada");
            expectEquals ((int) learned.size(), 8);
            expectEquals (padForMidiNote (learned, 200), -1);
            expectEquals (padsMidiToString (learned), juce::String ("36,38,40,41,42,43,44,45"));
            expect (padsMidiFromString ("36,38,40,41,42,43,44,45") == learned);
            expect (padsMidiFromString (" 36, x,36,300,-1, 37 ") == std::vector<int> { 36, 37 });
            expect (padsMidiFromString ("1,2,3,4,5,6,7,8,9").size() == 8);
            expect (padsMidiFromString ({}).empty());
        }
    }
};

static PlayModelTests playModelTests;

} // namespace bb::testing
