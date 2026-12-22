#include "LegacySourceHelpers.h"
#include "ui/ShellModel.h"
#include "ui/TimelineScroll.h"

#include "looper/LooperSession.h"
#include "ui/LooperModel.h"

#include "timeline/Project.h"

namespace bb
{

class ShellModelTests final : public juce::UnitTest
{
public:
    ShellModelTests() : juce::UnitTest ("ShellModel", "ui") {}

    void runTest() override
    {
        beginTest (L"modos e atalhos");
        expectEquals (modeId (Mode::gravar), juce::String ("gravar"));
        expect (modeFromId ("gravar") == Mode::gravar);
        expect (modeFromId ("tocar") == Mode::tocar);
        expect (modeFromId ("lixo") == Mode::instrumentos);
        expect (modeFromId ("bateria") == Mode::instrumentos, "configuração antiga");
        expect (modeFromId ("instrumentos") == Mode::instrumentos);
        expectEquals (modeLabel (Mode::instrumentos), juce::String ("Instrumentos"));
        expect (modeForShortcut ('2', true, false, false) == Mode::instrumentos);
        expect (modeFromId ("") == Mode::instrumentos);
        expect (modeForShortcut ('1', true, false, false) == Mode::tocar);
        expect (modeForShortcut ('3', true, false, false) == Mode::gravar);
        expect (modeForShortcut ('5', true, false, false) == Mode::praticar);
        expect (! modeForShortcut ('6', true, false, false).has_value());
        expect (! modeForShortcut ('2', false, false, false).has_value());
        expect (! modeForShortcut ('2', true, true, false).has_value());
        expect (! modeForShortcut (0x10000 | '1', true, false, false).has_value());

        beginTest (L"modo Praticar");
        expect (modeIsAvailable (Mode::praticar));
        expect (modeFromId ("praticar") == Mode::praticar);

        beginTest (L"modo Looper");
        expect (modeIsAvailable (Mode::looper));
        expect (modeFromId ("looper") == Mode::looper);
        expect (modeForShortcut ('4', true, false, false) == Mode::looper);

        beginTest (L"textos do looper");
        using looper::LoopState;
        expectEquals (lm::formatSeconds (1.234), juce::String (L"1,23 s"));
        expectEquals (lm::formatSeconds (-1.0), juce::String (L"0,00 s"));
        expectEquals (lm::loopSizeText (0, 48000.0, 120.0, 4), juce::String (L"Sem loop"));
        expectEquals (lm::loopSizeText (96000, 48000.0, 120.0, 4), juce::String (L"1 compasso · 2,00 s"));
        expectEquals (lm::loopSizeText (192000, 48000.0, 120.0, 4), juce::String (L"2 compassos · 4,00 s"));
        expectEquals (lm::loopSizeText (100000, 48000.0, 120.0, 4), juce::String (L"2,08 s"));
        expect (lm::isBusy (looper::LoopState::armed) && lm::isBusy (looper::LoopState::recording) && lm::isBusy (looper::LoopState::overdub));
        expect (! lm::isBusy (looper::LoopState::empty) && ! lm::isBusy (looper::LoopState::playing));
        expectEquals (lm::barsText (0), juce::String (L"Livre"));
        expectEquals (lm::barsText (1), juce::String (L"1 compasso"));
        expectEquals (lm::barsText (16), juce::String (L"16 compassos"));
        expectEquals (lm::layersText (0), juce::String());
        expectEquals (lm::layersText (1), juce::String (L"1 camada"));
        expectEquals (lm::layersText (2), juce::String (L"2 camadas"));
        expectEquals (lm::loopStateCaption (LoopState::recording, false, false, 1.234, 0), juce::String (L"Gravando · 1,23 s"));
        expectEquals (lm::loopStateCaption (LoopState::overdub, false, false, 0.8, 0), juce::String (L"Overdub · 0,80 s"));
        expectEquals (lm::loopStateCaption (LoopState::armed, true, false, 0.0, 0), juce::String (L"Esperando som… toque"));
        expectEquals (lm::loopStateCaption (LoopState::armed, false, true, 0.0, 3), juce::String (L"Contagem… 3"));
        expectEquals (lm::loopStateCaption (LoopState::armed, false, false, 0.0, 0), juce::String (L"Armado"));
        expectEquals (lm::loopStateCaption (LoopState::playing, false, false, 0.0, 0), juce::String());
        expectEquals (lm::loopStateCaption (LoopState::empty, false, false, 0.0, 0), juce::String());
        expectEquals (lm::trimText (24000, 48000.0), juce::String (L"Tamanho 0,50 s"));
        expectEquals (lm::multText (4), juce::String (L"4×"));
        expectEquals (lm::loopIndexForKey ('1'), 0);
        expectEquals (lm::loopIndexForKey ('9'), 8);
        expectEquals (lm::loopIndexForKey ('0'), -1);
        expectEquals (lm::loopIndexForKey (0x10000 | '1'), -1);


        beginTest (L"tela Instrumentos: legendas, nomes e uso");
        {
            const juce::StringArray names { "In 1", "In 2" };
            tl::InstrumentInput midi, pc, audio, pair, app;
            midi.kind = tl::InputKind::midi; midi.midiInput = "usb-1"; midi.midiInputName = "EDRUM";
            pc.kind = tl::InputKind::midi; pc.midiInput = "pc";
            audio.kind = tl::InputKind::audio; audio.left = 0;
            pair.kind = tl::InputKind::audio; pair.left = 0; pair.right = 1;
            app.kind = tl::InputKind::app; app.appExe = "chrome.exe";
            expectEquals (inputCaption (midi, names), juce::String ("EDRUM"));
            expectEquals (inputCaption (pc, names), juce::String (L"Teclado do PC"));
            expectEquals (inputCaption (tl::InstrumentInput { tl::InputKind::midi }, names), juce::String (L"Sem MIDI"));
            expectEquals (inputCaption (audio, names), juce::String (L"Entrada 1 · In 1"));
            expectEquals (inputCaption (pair, names), juce::String (L"Entrada 1+2 · In 1 / In 2"));
            expectEquals (inputCaption (app, names), juce::String ("chrome.exe"));
            expectEquals (inputCaption ({}, names), juce::String (L"Sem entrada"));

            tl::Project p;
            expectEquals (uniqueInstrumentName (p, "Teclado"), juce::String ("Teclado"));
            expectEquals (uniqueInstrumentName (p, "  "), juce::String ("Instrumento"));
            const auto a = tl::addInstrument (p, pc, "Teclado");
            tl::addInstrument (p, pc, "Teclado 2");
            expectEquals (uniqueInstrumentName (p, "teclado"), juce::String ("teclado 3"));
            expectEquals (uniqueInstrumentName (p, "Guitarra"), juce::String ("Guitarra"));

            expect (instrumentUsers (p, a).isEmpty());
            tl::addTrack (p, tl::Source{}, "T1");
            p.tracks.push_back ({});
            p.tracks[0].instrumentId = a;
            p.tracks[1].instrumentId = a;
            const auto users = instrumentUsers (p, a);
            expectEquals (users.joinIntoString ("|"), juce::String (L"T1|Faixa 2"));
            expect (instrumentUsers (p, {}).isEmpty());
            expect (removeInstrumentMessage ("Teclado", users).contains (juce::String ("T1, Faixa 2")));
            expect (! removeInstrumentMessage ("Teclado", {}).contains (juce::String ("usado")));
            expectEquals (instrumentUsers (p, a, { "Loop 1" }).joinIntoString ("|"), juce::String (L"T1|Faixa 2|Loop 1"));
            expect (removeInstrumentMessage ("Teclado", { "Loop 1" }).contains (juce::String ("Loop 1")));
            expectEquals (instrumentCountText (0), juce::String (L"Nenhum instrumento"));
            expectEquals (instrumentCountText (1), juce::String (L"1 instrumento"));
            expectEquals (instrumentCountText (3), juce::String (L"3 instrumentos"));
        }
        beginTest (L"rolagem da timeline");
        // Vista em 5000..6000, folga de 50 na direita.
        expect (! viewStartToShow (5000, 5000, 1000, 50).has_value());
        expect (! viewStartToShow (5950, 5000, 1000, 50).has_value());
        expect (viewStartToShow (0, 5000, 1000, 50) == std::optional<tl::SamplePos> (0));      // voltar ao início
        expect (viewStartToShow (3000, 5000, 1000, 50) == std::optional<tl::SamplePos> (2950)); // volta do loop
        expect (viewStartToShow (5951, 5000, 1000, 50) == std::optional<tl::SamplePos> (5901)); // vira a página
        expect (plainWheelScrollsTime (false, 92, 500));      // uma faixa só: a roda anda no tempo
        expect (! plainWheelScrollsTime (false, 920, 500));   // muitas faixas: rola as faixas
        expect (plainWheelScrollsTime (true, 920, 500));      // na régua, sempre no tempo

        beginTest (L"formatação de tempo");
        expectEquals (formatClock (0.0), juce::String ("00:00.0"));
        expectEquals (formatClock (42.34), juce::String ("00:42.3"));
        expectEquals (formatClock (3725.06), juce::String ("62:05.0"));
        expectEquals (formatClock (-1.0), juce::String ("00:00.0"));
        expectEquals (formatBarBeat (0.0, 120.0, 4), juce::String ("1.1"));
        expectEquals (formatBarBeat (2.5, 120.0, 4), juce::String ("2.2"));
        expectEquals (formatBarBeat (1.99, 120.0, 3), juce::String ("2.1"));
        beginTest (L"texto da origem da faixa");
        {
            const juce::StringArray names { "In 1", "In 2", "", "In 4" };   // canal 3 inativo
            expectEquals (sourceCaption (tl::instrumentSource ("usb-1", "EDRUM"), names, "SSD5"), juce::String (L"EDRUM · SSD5"));
            expectEquals (sourceCaption (tl::instrumentSource(), names, "SSD5"), juce::String (L"Sem MIDI · SSD5"));
            expectEquals (sourceCaption (tl::instrumentSource ("usb-1", "EDRUM"), names, {}), juce::String (L"EDRUM · sem instrumento"));
            expectEquals (sourceCaption (tl::instrumentSource ("pc"), names, "SSD5"), juce::String (L"Teclado do PC · SSD5"));
            expectEquals (sourceCaption (tl::inputSource (0, 1), names, {}), juce::String (L"Entrada 1+2 · In 1 / In 2"));
            expectEquals (sourceCaption (tl::inputSource (3), names, {}), juce::String (L"Entrada 4 · In 4"));
            expectEquals (sourceCaption (tl::appSource ("chrome.exe"), names, {}), juce::String ("chrome.exe"));
            expectEquals (sourceCaption (tl::Source{}, names, {}), juce::String (L"Sem origem"));
            expect (sourceCaption (tl::inputSource (2), names, {}).contains (juce::String (L"indisponível")));
            expect (sourceCaption (tl::inputSource (7), names, {}).contains (juce::String (L"indisponível")));
            expect (sourceCaption (tl::inputSource (1, 2), names, {}).contains (juce::String (L"indisponível")));

            expect (sourceAvailable (tl::inputSource (0, 1), names, false, true));
            expect (! sourceAvailable (tl::inputSource (2), names, true, true));
            expect (! sourceAvailable (tl::inputSource (9), names, true, true));
            expect (sourceAvailable (tl::appSource ("chrome.exe"), names, true, true));
            expect (! sourceAvailable (tl::appSource ("chrome.exe"), names, false, true));
            expect (sourceAvailable (tl::instrumentSource(), {}, false, true));
            expect (! sourceAvailable (tl::instrumentSource(), {}, false, false), L"instrumento sem plugin: indisponível");
            expect (sourceAvailable (tl::instrumentSource ("usb-1", "EDRUM"), {}, false, true, true));
            expect (! sourceAvailable (tl::instrumentSource ("usb-1", "EDRUM"), {}, false, true, false), L"dispositivo fechado");
            expect (! sourceAvailable (tl::instrumentSource ("usb-1", "EDRUM"), {}, false, false, true), L"plugin não carregado");
            expect (sourceAvailable (tl::instrumentSource ("pc"), {}, false, true, false), L"teclado do PC não depende de dispositivo");
            expect (sourceAvailable (tl::Source{}, {}, false, true));
        }

        beginTest (L"nome de arquivo da faixa");
        {
            expectEquals (uniqueFileStem (L"Voz: 1", {}), juce::String ("Voz 1"));
            expectEquals (uniqueFileStem ("Voz", { "Voz" }), juce::String ("Voz-2"));
            expectEquals (uniqueFileStem ("Voz", { "voz", "Voz-2" }), juce::String ("Voz-3"));
            expectEquals (uniqueFileStem ("", {}), juce::String ("faixa"));
            expectEquals (uniqueFileStem ("  ?*  ", {}), juce::String ("faixa"));
            expectEquals (uniqueFileStem ("", { "faixa" }), juce::String ("faixa-2"));
            expectEquals (uniqueFileStem (R"(a\b/c:d*e?f"g<h>i|j)", {}), juce::String ("a b c d e f g h i j"));
            expectEquals (uniqueFileStem ("tab\there\x01x", {}), juce::String ("tab here x"));
            expectEquals (uniqueFileStem ("  Guitarra   solo.. ", {}), juce::String ("Guitarra solo"));
            expectEquals (uniqueFileStem ("..", {}), juce::String ("faixa"));
            expectEquals (uniqueFileStem ("CON", {}), juce::String ("CON-faixa"));
            expectEquals (uniqueFileStem ("nul", {}), juce::String ("nul-faixa"));
            expectEquals (uniqueFileStem ("Com3", {}), juce::String ("Com3-faixa"));
            expectEquals (uniqueFileStem ("lpt9", {}), juce::String ("lpt9-faixa"));
            expectEquals (uniqueFileStem ("COM10", {}), juce::String ("COM10"));
            expectEquals (uniqueFileStem ("nul.mix", {}), juce::String ("nul-faixa.mix"));
            expectEquals (uniqueFileStem ("Aux.final.v2", {}), juce::String ("Aux-faixa.final.v2"));
            expectEquals (uniqueFileStem ("con .x", {}), juce::String ("con-faixa.x"));
            expectEquals (uniqueFileStem ("conserto.mix", {}), juce::String ("conserto.mix"));
            {
                const auto longName = juce::String::repeatedString ("a", 100);
                expectEquals (uniqueFileStem (longName, {}).length(), 80);
                const auto first = uniqueFileStem (longName, {});
                const auto second = uniqueFileStem (longName, { first });
                expectEquals (second.length(), 80);
                expect (second.endsWith ("-2"), second);
                expectEquals (uniqueFileStem (juce::String::repeatedString ("b", 79) + " c", {}),
                              juce::String::repeatedString ("b", 79));   // corte em espaço é aparado
            }
            expectEquals (uniqueFileStem ("console", {}), juce::String ("console"));
            expectEquals (uniqueFileStem (L"Ação", {}), juce::String (L"Ação"));
        }
    }
};

static ShellModelTests shellModelTests;

} // namespace bb
