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
    struct Wanted { juce::String trackId, trackName, path, state; };
    std::array<Wanted, tl::maxTracks> wanted;
    for (int i = 0; i < juce::jmin ((int) project.tracks.size(), tl::maxTracks); ++i)
    {
        const auto& t = project.tracks[(size_t) i];
        const auto* inst = tl::trackInstrument (project, t);   // provisório: um slot por faixa (Task 3 troca)
        if (inst != nullptr && inst->input.kind == tl::InputKind::midi)
            wanted[(size_t) i] = { t.id, t.name, inst->plugin.path, inst->plugin.stateBase64 };
    }

    // 1. Tira dos slots o que não está mais na faixa certa (apagada, mudou de lugar ou trocou de plugin).
    struct Held { juce::String trackId, path; std::unique_ptr<juce::AudioPluginInstance> plugin; };
    std::vector<Held> held;
    bool changed = false;
    for (int i = 0; i < tl::maxTracks; ++i)
    {
        auto& s = slots[(size_t) i];
        const auto& w = wanted[(size_t) i];
        s.trackName = w.trackName;
        if (s.trackId == w.trackId && s.path == w.path)
            continue;
        if (auto p = engine.setTrackInstrument (i, nullptr))
        {
            // O estado ao vivo fica guardado: desfazer o apagar (ou refazer a troca) volta com ele.
            liveStates[s.trackId + "|" + s.path] = PluginHost::getStateBase64 (*p);
            held.push_back ({ s.trackId, s.path, std::move (p) });
        }
        changed = changed || s.trackId.isNotEmpty();
        s = {};
        s.trackName = w.trackName;
    }

    // 2. Põe cada faixa no slot dela: o plugin que já estava aberto (mesma faixa e caminho) ou um pendente.
    for (int i = 0; i < tl::maxTracks; ++i)
    {
        auto& s = slots[(size_t) i];
        const auto& w = wanted[(size_t) i];
        if (w.trackId.isEmpty() || s.trackId == w.trackId)
            continue;

        s.trackId = w.trackId;
        s.path = w.path;
        // O estado do projeto pode ser de um instantâneo do desfazer; o último estado ao vivo vale mais.
        const auto live = liveStates.find (w.trackId + "|" + w.path);
        s.state = live != liveStates.end() ? live->second : w.state;
        changed = true;
        auto it = std::find_if (held.begin(), held.end(),
                                [&w] (const Held& h) { return h.trackId == w.trackId && h.path == w.path; });
        if (it != held.end())
        {
            engine.setTrackInstrument (i, std::move (it->plugin));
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
        windows.erase (h.trackId);
        h.plugin.reset();
    }
    for (auto it = windows.begin(); it != windows.end();)
        it = slotOf (it->first) < 0 || ! isLoaded (slotOf (it->first)) ? windows.erase (it) : std::next (it);
    for (auto& [trackId, window] : windows)   // título segue o nome da faixa
        window->setName (windowTitle (slotOf (trackId)));

    // Um por volta do laço de mensagens (o SSD5 leva segundos). Sem MessageManager (testes): loadAllPending().
    if (isLoading() && juce::MessageManager::getInstanceWithoutCreating() != nullptr && ! isTimerRunning())
        startTimer (200);   // dá tempo de a janela (e o texto "Carregando...") aparecer
    if (changed)
        notify();
}

bool InstrumentRack::loadNext()
{
    for (int i = 0; i < tl::maxTracks; ++i)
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
            engine.setTrackInstrument (i, std::move (plugin));
        }
        notify();
        return true;
    }
    return false;
}

bool InstrumentRack::setPendingState (const juce::String& trackId, const juce::String& stateBase64)
{
    const int slot = slotOf (trackId);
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
    auto* p = engine.getTrackInstrument (slot);
    return p != nullptr ? PluginHost::getStateBase64 (*p) : juce::String();
}

void InstrumentRack::captureStateOf (tl::ProjectEditor& editor, int slot)
{
    if (juce::isPositiveAndBelow (slot, tl::maxTracks) && isLoaded (slot))
        editor.setTrackInstrumentState (slots[(size_t) slot].trackId, captureState (slot));
}

void InstrumentRack::captureStates (tl::ProjectEditor& editor)
{
    for (int i = 0; i < tl::maxTracks; ++i)
        if (isLoaded (i))
            editor.setTrackInstrumentState (slots[(size_t) i].trackId, captureState (i));
}

bool InstrumentRack::isLoaded (int slot) const
{
    return engine.getTrackInstrument (slot) != nullptr;
}

juce::String InstrumentRack::loadError (int slot) const
{
    return juce::isPositiveAndBelow (slot, tl::maxTracks) ? slots[(size_t) slot].error : juce::String();
}

juce::String InstrumentRack::pluginName (int slot) const
{
    if (auto* p = engine.getTrackInstrument (slot))
        return p->getName();
    if (juce::isPositiveAndBelow (slot, tl::maxTracks) && slots[(size_t) slot].path.isNotEmpty())
        return pluginDisplayName (slots[(size_t) slot].path);
    return {};
}

int InstrumentRack::slotOf (const juce::String& trackId) const
{
    for (int i = 0; i < tl::maxTracks; ++i)
        if (trackId.isNotEmpty() && slots[(size_t) i].trackId == trackId)
            return i;
    return -1;
}

void InstrumentRack::openWindow (int slot)
{
    auto* p = engine.getTrackInstrument (slot);
    if (p == nullptr)
        return;

    const auto trackId = slots[(size_t) slot].trackId;
    if (auto it = windows.find (trackId); it != windows.end())
    {
        it->second->toFront (true);
        return;
    }

    auto window = std::make_unique<PluginWindow> (*p, windowTitle (slot));
    juce::WeakReference<InstrumentRack> weak (this);
    window->onClose = [weak, trackId]
    {
        // Fora do callback da própria janela, que vai ser destruída.
        juce::MessageManager::callAsync ([weak, trackId]
        {
            if (weak == nullptr)
                return;
            if (weak->onWindowClosed)
                weak->onWindowClosed (weak->slotOf (trackId));
            weak->windows.erase (trackId);
        });
    };
    windows[trackId] = std::move (window);
}

juce::String InstrumentRack::windowTitle (int slot) const
{
    auto* p = engine.getTrackInstrument (slot);
    if (p == nullptr)
        return {};
    const auto& name = slots[(size_t) slot].trackName;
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
    for (int i = 0; i < tl::maxTracks; ++i)
    {
        engine.setTrackInstrument (i, nullptr);   // destruído aqui, fora do áudio
        slots[(size_t) i] = {};
    }
}

} // namespace bb
