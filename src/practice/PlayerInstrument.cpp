#include "practice/PlayerInstrument.h"

namespace bb::practice
{

namespace
{
    const tl::Instrument* midiInstrument (const tl::Project& p, const juce::String& id)
    {
        const auto* i = tl::findInstrument (p, id);
        return i != nullptr && i->input.kind == tl::InputKind::midi ? i : nullptr;
    }
}

juce::String resolvePlayerInstrument (const tl::Project& p, const juce::String& chosenId)
{
    if (midiInstrument (p, chosenId) != nullptr)
        return chosenId;
    for (const auto& i : p.instruments)
        if (i.input.kind == tl::InputKind::midi)
            return i.id;
    return {};
}

juce::String playerInstrumentProblem (const tl::Project& p, const juce::String& id, bool pluginLoaded)
{
    const auto* i = tl::findInstrument (p, id);
    if (i == nullptr)
        return L"O instrumento do jogador foi apagado. Volte à biblioteca e escolha outro.";
    if (i->input.kind != tl::InputKind::midi)
        return L"O instrumento do jogador não é mais MIDI.";
    if (i->plugin.path.isEmpty())
        return L"O instrumento do jogador está sem plugin: escolha um na tela Instrumentos para o jogo captar as notas.";
    if (! pluginLoaded)
        return L"O plugin do instrumento do jogador ainda não carregou.";
    return {};
}

juce::String playerHearHint (const tl::Project& p, const juce::String& id)
{
    const auto* i = midiInstrument (p, id);
    return i != nullptr && ! i->monitor ? juce::String (L"Para ouvir o seu som enquanto joga, ligue \"ouvir\" nesse instrumento.")
                                        : juce::String();
}

} // namespace bb::practice
