#include "ui/ShellModel.h"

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
        expect (modeFromId ("tocar") == Mode::bateria);   // indisponível nesta fase
        expect (modeFromId ("lixo") == Mode::bateria);
        expect (modeFromId ("") == Mode::bateria);
        expect (modeForShortcut ('1', true, false, false) == Mode::tocar);
        expect (modeForShortcut ('3', true, false, false) == Mode::gravar);
        expect (modeForShortcut ('5', true, false, false) == Mode::praticar);
        expect (! modeForShortcut ('6', true, false, false).has_value());
        expect (! modeForShortcut ('2', false, false, false).has_value());
        expect (! modeForShortcut ('2', true, true, false).has_value());
        expect (! modeForShortcut (0x10000 | '1', true, false, false).has_value());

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
