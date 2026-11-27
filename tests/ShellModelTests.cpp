#include "ui/ShellModel.h"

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
    }
};

static ShellModelTests shellModelTests;

} // namespace bb
