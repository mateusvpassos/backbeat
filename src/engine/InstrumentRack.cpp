#include "engine/InstrumentRack.h"

#include "instruments/DrumKitInstrument.h"
#include "instruments/SonsInstrument.h"
#include "ui/PluginWindow.h"
#include "util/BuiltinIds.h"

#include <algorithm>
#include <vector>

namespace bb
{

bool isBuiltinPath (const juce::String& path)
{
    return path == builtin::sons || path == builtin::bateria;
}

juce::String builtinDisplayName (const juce::String& path)
{
    if (path == builtin::sons)
        return "Sons Backbeat";
    if (path == builtin::bateria)
        return "Bateria Backbeat";
    return {};
}

juce::String pluginDisplayName (const juce::String& path)
{
    return isBuiltinPath (path) ? builtinDisplayName (path) : juce::File (path).getFileNameWithoutExtension();
}

std::unique_ptr<juce::AudioPluginInstance> createBuiltin (const juce::String& path, juce::String& error)
{
    if (path == builtin::sons)
        return std::make_unique<inst::SonsInstrument>();
    if (path == builtin::bateria)
        return std::make_unique<inst::DrumKitInstrument>();
    error = L"Instrumento embutido desconhecido: " + path;
    return nullptr;
}

InstrumentRack::InstrumentRack (AudioEngine& e, ProfileManager& p, Factory f)
    : engine (e), profiles (p), factory (std::move (f))
{
}

InstrumentRack::~InstrumentRack()
{
    stopTimer();
    unloadAll();
}

void InstrumentRack::sync (const tl::Project& project)
{
    struct Wanted { juce::String instrumentId, name, path, state; };
    std::array<Wanted, tl::maxInstruments> wanted;
    for (int i = 0; i < juce::jmin ((int) project.instruments.size(), tl::maxInstruments); ++i)
    {
        const auto& inst = project.instruments[(size_t) i];
        if (inst.input.kind == tl::InputKind::midi)   // provisório: só o plugin de instrumento (Task 3: efeitos)
            wanted[(size_t) i] = { inst.id, inst.name, inst.plugin.path, inst.plugin.stateBase64 };
    }

    // 1. Tira dos canais o que não está mais no instrumento certo (apagado, mudou de lugar ou trocou de plugin).
    struct Held { juce::String instrumentId, path; std::unique_ptr<juce::AudioPluginInstance> plugin; };
    std::vector<Held> held;
    bool changed = false;
    for (int i = 0; i < tl::maxInstruments; ++i)
    {
        auto& s = slots[(size_t) i];
        const auto& w = wanted[(size_t) i];
        s.name = w.name;
        if (s.instrumentId == w.instrumentId && s.path == w.path)
            continue;
        if (auto p = engine.setInstrumentPlugin (i, nullptr))
        {
            // O estado ao vivo fica guardado: desfazer o apagar (ou refazer a troca) volta com ele.
            liveStates[s.instrumentId + "|" + s.path] = PluginHost::getStateBase64 (*p);
            held.push_back ({ s.instrumentId, s.path, std::move (p) });
        }
        changed = changed || s.instrumentId.isNotEmpty();
        s = {};
        s.name = w.name;
    }

    // 2. Põe cada instrumento no canal dele: o plugin que já estava aberto (mesmo instrumento e caminho) ou um pendente.
    for (int i = 0; i < tl::maxInstruments; ++i)
    {
        auto& s = slots[(size_t) i];
        const auto& w = wanted[(size_t) i];
        if (w.instrumentId.isEmpty() || s.instrumentId == w.instrumentId)
            continue;

        s.instrumentId = w.instrumentId;
        s.path = w.path;
        // O estado do projeto pode ser de um instantâneo do desfazer; o último estado ao vivo vale mais.
        const auto live = liveStates.find (w.instrumentId + "|" + w.path);
        s.state = live != liveStates.end() ? live->second : w.state;
        changed = true;
        auto it = std::find_if (held.begin(), held.end(),
                                [&w] (const Held& h) { return h.instrumentId == w.instrumentId && h.path == w.path; });
        if (it != held.end())
        {
            engine.setInstrumentPlugin (i, std::move (it->plugin));
            held.erase (it);
        }
        else
        {
            s.pending = w.path.isNotEmpty();
        }
    }

    // 3. O resto é destruído aqui (thread de mensagens), cada um depois da sua janela.
    for (auto& h : held)
    {
        windows.erase (h.instrumentId);
        h.plugin.reset();
    }
    for (auto it = windows.begin(); it != windows.end();)
        it = slotOf (it->first) < 0 || ! isLoaded (slotOf (it->first)) ? windows.erase (it) : std::next (it);
    for (auto& [instrumentId, window] : windows)   // título segue o nome do instrumento
        window->setName (windowTitle (slotOf (instrumentId)));

    // Um por volta do laço de mensagens (o SSD5 leva segundos). Sem MessageManager (testes): loadAllPending().
    if (isLoading() && juce::MessageManager::getInstanceWithoutCreating() != nullptr && ! isTimerRunning())
        startTimer (200);   // dá tempo de a janela (e o texto "Carregando...") aparecer
    if (changed)
        notify();
}

bool InstrumentRack::loadNext()
{
    for (int i = 0; i < tl::maxInstruments; ++i)
    {
        auto& s = slots[(size_t) i];
        if (! s.pending)
            continue;

        s.pending = false;
        juce::String error;
        auto plugin = isBuiltinPath (s.path) ? createBuiltin (s.path, error)
                      : factory != nullptr ? factory (juce::File (s.path), error) : nullptr;
        if (plugin == nullptr)
        {
            s.error = error.isNotEmpty() ? error : L"Falha ao abrir " + juce::File (s.path).getFileName();
        }
        else
        {
            PluginHost::setStateBase64 (*plugin, s.state);   // kit e mixer interno salvos no projeto
            engine.setInstrumentPlugin (i, std::move (plugin));
        }
        notify();
        return true;
    }
    return false;
}

bool InstrumentRack::setPendingState (const juce::String& instrumentId, const juce::String& stateBase64)
{
    const int slot = slotOf (instrumentId);
    if (slot < 0 || ! slots[(size_t) slot].pending)
        return false;
    slots[(size_t) slot].state = stateBase64;
    return true;
}

void InstrumentRack::loadAllPending()
{
    while (loadNext()) {}
}

void InstrumentRack::timerCallback()
{
    loadNext();
    if (isLoading())
        startTimer (50);
    else
        stopTimer();
}

bool InstrumentRack::isLoading() const
{
    return std::any_of (slots.begin(), slots.end(), [] (const Slot& s) { return s.pending; });
}

juce::String InstrumentRack::loadingName() const
{
    for (const auto& s : slots)
        if (s.pending)
            return pluginDisplayName (s.path);
    return {};
}

juce::String InstrumentRack::captureState (int slot)
{
    auto* p = engine.getInstrumentPlugin (slot);
    return p != nullptr ? PluginHost::getStateBase64 (*p) : juce::String();
}

void InstrumentRack::captureStateOf (tl::ProjectEditor& editor, int slot)
{
    if (juce::isPositiveAndBelow (slot, tl::maxInstruments) && isLoaded (slot))
        editor.setPluginState (slots[(size_t) slot].instrumentId, -1, captureState (slot));
}

void InstrumentRack::captureStates (tl::ProjectEditor& editor)
{
    for (int i = 0; i < tl::maxInstruments; ++i)
        if (isLoaded (i))
            editor.setPluginState (slots[(size_t) i].instrumentId, -1, captureState (i));
}

bool InstrumentRack::isLoaded (int slot) const
{
    return engine.getInstrumentPlugin (slot) != nullptr;
}

juce::String InstrumentRack::loadError (int slot) const
{
    return juce::isPositiveAndBelow (slot, tl::maxInstruments) ? slots[(size_t) slot].error : juce::String();
}

juce::String InstrumentRack::pluginName (int slot) const
{
    if (auto* p = engine.getInstrumentPlugin (slot))
        return p->getName();
    if (juce::isPositiveAndBelow (slot, tl::maxInstruments) && slots[(size_t) slot].path.isNotEmpty())
        return pluginDisplayName (slots[(size_t) slot].path);
    return {};
}

int InstrumentRack::slotOf (const juce::String& instrumentId) const
{
    for (int i = 0; i < tl::maxInstruments; ++i)
        if (instrumentId.isNotEmpty() && slots[(size_t) i].instrumentId == instrumentId)
            return i;
    return -1;
}

void InstrumentRack::openWindow (int slot)
{
    auto* p = engine.getInstrumentPlugin (slot);
    if (p == nullptr)
        return;

    const auto instrumentId = slots[(size_t) slot].instrumentId;
    if (auto it = windows.find (instrumentId); it != windows.end())
    {
        it->second->toFront (true);
        return;
    }

    auto window = std::make_unique<PluginWindow> (*p, windowTitle (slot));
    juce::WeakReference<InstrumentRack> weak (this);
    window->onClose = [weak, instrumentId]
    {
        // Fora do callback da própria janela, que vai ser destruída.
        juce::MessageManager::callAsync ([weak, instrumentId]
        {
            if (weak == nullptr)
                return;
            if (weak->onWindowClosed)
                weak->onWindowClosed (weak->slotOf (instrumentId));
            weak->windows.erase (instrumentId);
        });
    };
    windows[instrumentId] = std::move (window);
}

juce::String InstrumentRack::windowTitle (int slot) const
{
    auto* p = engine.getInstrumentPlugin (slot);
    if (p == nullptr)
        return {};
    const auto& name = slots[(size_t) slot].name;
    return name.isNotEmpty() ? p->getName() + L" · " + name : p->getName();
}

void InstrumentRack::closeAllWindows()
{
    windows.clear();
}

DrumCatalog InstrumentRack::catalogFor (const juce::String& pluginPath) const
{
    if (pluginPath == builtin::bateria)
        return DrumCatalog::builtInBateriaBackbeat();
    const bool ssd5 = pluginPath.isNotEmpty() && ! isBuiltinPath (pluginPath) && PluginHost::isSsd5 (juce::File (pluginPath));
    return ssd5 ? ssd5Catalog : DrumCatalog::builtInGm();
}

MappingTable InstrumentRack::mappingFor (int, const juce::String& profile) const
{
    if (profile.isEmpty())
        return MappingTable::identity();
    if (auto it = tableCache.find (profile); it != tableCache.end())
        return it->second;

    MappingTable table = MappingTable::identity();
    if (profiles.current().name == profile)
        table = profiles.current().compile();
    else if (const auto found = profiles.find (profile))
        table = found->compile();
    tableCache[profile] = table;
    return table;
}

void InstrumentRack::unloadAll()
{
    stopTimer();
    closeAllWindows();
    liveStates.clear();
    for (int i = 0; i < tl::maxInstruments; ++i)
    {
        engine.setInstrumentPlugin (i, nullptr);   // destruído aqui, fora do áudio
        slots[(size_t) i] = {};
    }
}

} // namespace bb
