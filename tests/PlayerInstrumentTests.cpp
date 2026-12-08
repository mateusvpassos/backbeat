#include <juce_core/juce_core.h>

#include "practice/PlayerInstrument.h"

namespace bb::testing
{

class PlayerInstrumentTests final : public juce::UnitTest
{
public:
    PlayerInstrumentTests() : juce::UnitTest ("PlayerInstrument", "Backbeat") {}

    void runTest() override
    {
        using namespace practice;

        tl::InstrumentInput midi, audio;
        midi.kind = tl::InputKind::midi;
        audio.kind = tl::InputKind::audio;
        audio.left = 0;

        beginTest (L"praticar recusa sem instrumento MIDI");
        {
            tl::Project p;
            expect (resolvePlayerInstrument (p, {}).isEmpty(), "projeto vazio");
            const auto a = tl::addInstrument (p, audio, "Guitarra");
            expect (resolvePlayerInstrument (p, a).isEmpty(), "só instrumento de áudio: não vale");
            expect (resolvePlayerInstrument (p, "sumiu").isEmpty());
            expect (playerInstrumentProblem (p, a, true).isNotEmpty(), "instrumento de áudio não capta notas");
            expect (playerInstrumentProblem (p, {}, true).isNotEmpty());
        }

        beginTest (L"jogador: escolhido se for MIDI, senão o primeiro MIDI");
        {
            tl::Project p;
            const auto a = tl::addInstrument (p, audio, "Guitarra");
            const auto k1 = tl::addInstrument (p, midi, "Teclado");
            const auto k2 = tl::addInstrument (p, midi, "Piano");
            expectEquals (resolvePlayerInstrument (p, k2), k2);
            expectEquals (resolvePlayerInstrument (p, a), k1);
            expectEquals (resolvePlayerInstrument (p, "apagado"), k1);
            tl::removeInstrument (p, k1);
            expectEquals (resolvePlayerInstrument (p, "apagado"), k2);
        }

        beginTest (L"problemas: sem plugin e carregando bloqueiam; ouvir desligado só dá uma dica");
        {
            tl::Project p;
            const auto k = tl::addInstrument (p, midi, "Teclado");
            expect (playerInstrumentProblem (p, k, true).contains (juce::String (L"sem plugin")));
            tl::findInstrument (p, k)->plugin.path = "builtin:sons";
            expect (playerInstrumentProblem (p, k, false).contains (juce::String (L"carregou")));
            expect (playerInstrumentProblem (p, k, true).isEmpty(), "sem ouvir: pode jogar");
            expect (playerHearHint (p, k).isNotEmpty(), "ouvir desligado: dica");
            tl::findInstrument (p, k)->monitor = true;
            expect (playerHearHint (p, k).isEmpty());
            expect (playerInstrumentProblem (p, k, true).isEmpty());
        }
    }
};

static PlayerInstrumentTests playerInstrumentTests;

} // namespace bb::testing
