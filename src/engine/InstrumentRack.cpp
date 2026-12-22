#include "engine/InstrumentRack.h"

#include "instruments/BuiltinEffects.h"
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
    return path == builtin::sons || path == builtin::bateria || inst::isBuiltinEffect (path);
}

juce::String builtinDisplayName (const juce::String& path)
{
    if (path == builtin::sons)
        return "Sons Backbeat";
    if (path == builtin::bateria)
        return "Bateria Backbeat";
    return inst::builtinEffectName (path);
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
    if (inst::isBuiltinEffect (path))
        return inst::createBuiltinEffect (path);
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
    std::array<Wanted, tl::maxInstruments> next;
    for (int c = 0; c < juce::jmin ((int) project.instruments.size(), tl::maxInstruments); ++c)
    {
        const auto& inst = project.instruments[(size_t) c];
        auto& w = next[(size_t) c];
        w.instrumentId = inst.id;
        w.name = inst.name;
        w.profile = tl::usesProfile (inst) ? inst.profile : juce::String();
        if (inst.input.kind == tl::InputKind::midi)   // plugin de instrumento só com entrada MIDI
            w.units[0] = { inst.plugin.path, inst.plugin.stateBase64, false };
        for (int i = 0; i < juce::jmin ((int) inst.effects.size(), tl::maxEffects); ++i)
        {
            const auto& fx = inst.effects[(size_t) i];
            w.units[(size_t) unitOfIndex (i)] = { fx.path, fx.stateBase64, fx.bypass };
        }
    }
    wanted = next;
    apply();
}

void InstrumentRack::apply()
{
    // Gravando: o instrumento e os efeitos de um instrumento que continua no mesmo canal ficam como estão (ver setChainLocked).
    auto target = wanted;
    if (frozen())
        for (int c = 0; c < tl::maxInstruments; ++c)
        {
            const auto& ch = channels[(size_t) c];
            if (ch.instrumentId.isEmpty() || ch.instrumentId != target[(size_t) c].instrumentId)
                continue;
            for (int u = 0; u < unitsPerChannel; ++u)
            {
                const auto& unit = ch.units[(size_t) u];
                target[(size_t) c].units[(size_t) u] = { unit.path, unit.projectState, unit.bypass };
            }
        }

    // 1. Tira dos canais todo plugin que não está mais no lugar certo (instrumento apagado, mudou de canal, efeito
    //    movido/removido ou caminho trocado). Os que só mudaram de lugar voltam no passo 2 sem recarregar.
    struct Held
    {
        juce::String instrumentId, path, projectState;
        int index;
        std::unique_ptr<juce::AudioPluginInstance> plugin;
    };
    std::vector<Held> held;
    bool changed = false;
    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        auto& ch = channels[(size_t) c];
        const auto& w = target[(size_t) c];
        const auto before = ch.units;
        // Efeito com o mesmo caminho em duas posições (dois EQs): fica no lugar só se o estado do projeto não diz
        // que o desta posição é o outro (mover um deles troca os estados das posições).
        const auto belongsElsewhere = [&before, &w] (int u)
        {
            const auto& wu = w.units[(size_t) u];
            if (u == 0 || before[(size_t) u].projectState == wu.state)
                return false;
            for (int o = 1; o < unitsPerChannel; ++o)
                if (o != u && before[(size_t) o].path == wu.path && before[(size_t) o].projectState == wu.state)
                    return true;
            return false;
        };
        for (int u = 0; u < unitsPerChannel; ++u)
        {
            auto& unit = ch.units[(size_t) u];
            if (ch.instrumentId == w.instrumentId && unit.path == w.units[(size_t) u].path && ! belongsElsewhere (u))
                continue;
            if (auto p = putPlugin (c, u, nullptr))
                held.push_back ({ ch.instrumentId, unit.path, unit.projectState, indexOfUnit (u), std::move (p) });
            changed = changed || unit.path.isNotEmpty();
            unit = {};
        }
        ch.instrumentId = w.instrumentId;
        ch.name = w.name;
        ch.profile = w.profile;
    }

    // 2. Cada plugin no lugar dele: o que já estava aberto (mesmo instrumento e caminho; entre dois iguais, o de
    //    mesmo estado no projeto e depois o de mesma posição) ou um pendente.
    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        const auto& w = target[(size_t) c];
        for (int u = 0; u < unitsPerChannel; ++u)
        {
            auto& unit = channels[(size_t) c].units[(size_t) u];
            const auto& wu = w.units[(size_t) u];
            if (u > 0)
            {
                unit.bypass = wu.bypass;
                engine.setInstrumentEffectBypass (c, indexOfUnit (u), wu.bypass);
            }
            if (unit.path.isNotEmpty() || wu.path.isEmpty())
            {
                unit.projectState = wu.state;
                continue;
            }

            unit.path = wu.path;
            unit.projectState = wu.state;
            changed = true;

            auto best = held.end();
            int bestScore = -1;
            for (auto it = held.begin(); it != held.end(); ++it)
            {
                if (it->instrumentId != w.instrumentId || it->path != wu.path || (it->index < 0) != (u == 0))
                    continue;
                const int score = (it->projectState == wu.state ? 2 : 0) + (it->index == indexOfUnit (u) ? 1 : 0);
                if (score > bestScore)
                {
                    best = it;
                    bestScore = score;
                }
            }
            if (best != held.end())
            {
                putPlugin (c, u, std::move (best->plugin));
                held.erase (best);
                continue;
            }

            // O estado do projeto pode ser de um instantâneo do desfazer; o último estado ao vivo vale mais.
            const auto live = liveStates.find (liveKey (w.instrumentId, indexOfUnit (u), wu.path));
            unit.state = live != liveStates.end() ? live->second : wu.state;
            unit.pending = true;
        }
    }

    // 3. O resto é destruído aqui (thread de mensagens), cada um depois da sua janela; o estado fica no cache.
    for (auto& h : held)
    {
        liveStates[liveKey (h.instrumentId, h.index, h.path)] = PluginHost::getStateBase64 (*h.plugin);
        destroyPlugin (std::move (h.plugin));
    }
    for (auto it = windows.begin(); it != windows.end();)
    {
        int c = -1, u = -1;
        if (! locate (it->first, c, u))
        {
            it = windows.erase (it);
            continue;
        }
        it->second->setName (windowTitle (c, u));   // título segue o nome do instrumento
        ++it;
    }

    startLoadingTimer();
    if (changed)
        notify();
}

void InstrumentRack::startLoadingTimer()
{
    // Um por volta do laço de mensagens (o SSD5 leva segundos). Sem MessageManager (testes): loadAllPending().
    if (isLoading() && ! frozen() && juce::MessageManager::getInstanceWithoutCreating() != nullptr && ! isTimerRunning())
        startTimer (200);   // dá tempo de a janela (e o texto "Carregando...") aparecer
}

void InstrumentRack::setChainLocked (bool locked)
{
    if (chainLocked == locked)
        return;
    chainLocked = locked;
    if (locked)
        stopTimer();
    else if (! frozen())
        apply();   // o que mudou durante a gravação
}

bool InstrumentRack::loadNext()
{
    if (frozen())
        return false;

    for (int c = 0; c < tl::maxInstruments; ++c)
        for (int u = 0; u < unitsPerChannel; ++u)
        {
            auto& unit = channels[(size_t) c].units[(size_t) u];
            if (! unit.pending)
                continue;

            unit.pending = false;
            juce::String error;
            auto plugin = isBuiltinPath (unit.path) ? createBuiltin (unit.path, error)
                          : factory != nullptr ? factory (juce::File (unit.path), u == 0, error) : nullptr;
            if (plugin == nullptr)
            {
                unit.error = error.isNotEmpty() ? error : L"Falha ao abrir " + juce::File (unit.path).getFileName();
            }
            else
            {
                juce::PluginDescription d;
                plugin->fillInPluginDescription (d);
                kinds[unit.path] = d.isInstrument ? PluginKind::instrument : PluginKind::effect;
                PluginHost::setStateBase64 (*plugin, unit.state);   // kit, mixer interno, ajustes do efeito
                if (auto old = putPlugin (c, u, std::move (plugin)))
                    destroyPlugin (std::move (old));
            }
            notify();
            return true;
        }
    return false;
}

bool InstrumentRack::setPendingState (const juce::String& instrumentId, const juce::String& stateBase64)
{
    const int c = channelOf (instrumentId);
    if (c < 0 || ! channels[(size_t) c].units[0].pending)
        return false;
    channels[(size_t) c].units[0].state = stateBase64;
    return true;
}

void InstrumentRack::loadAllPending()
{
    while (loadNext()) {}
}

void InstrumentRack::timerCallback()
{
    loadNext();
    if (isLoading() && ! frozen())
        startTimer (50);
    else
        stopTimer();
}

bool InstrumentRack::isLoading() const
{
    for (const auto& ch : channels)
        for (const auto& unit : ch.units)
            if (unit.pending)
                return true;
    return false;
}

juce::String InstrumentRack::loadingName() const
{
    for (const auto& ch : channels)
        for (const auto& unit : ch.units)
            if (unit.pending)
                return pluginDisplayName (unit.path);
    return {};
}

bool InstrumentRack::borrow (const juce::String& instrumentId, bool withInstrument, Borrowed& out, juce::String& error)
{
    const int c = channelOf (instrumentId);
    if (c < 0 || chainLocked)
    {
        error = L"Instrumento indisponível agora.";
        return false;
    }
    auto& ch = channels[(size_t) c];
    std::vector<int> wantedUnits;
    for (int u = withInstrument ? 0 : 1; u < unitsPerChannel; ++u)
    {
        const auto& unit = ch.units[(size_t) u];
        if (unit.path.isEmpty() || unit.bypass)
            continue;
        if (pluginAt (c, u) == nullptr)
        {
            error = unit.error.isNotEmpty() ? unit.error : pluginDisplayName (unit.path) + L" ainda está carregando. Tente de novo em instantes.";
            return false;
        }
        wantedUnits.push_back (u);
    }
    if (wantedUnits.empty() || (withInstrument && wantedUnits.front() != 0))
    {
        error = withInstrument ? L"O instrumento " + ch.name + L" está sem plugin." : L"O instrumento " + ch.name + L" não tem efeito ligado.";
        return false;
    }
    out.instrumentId = instrumentId;
    out.items.clear();
    for (const int u : wantedUnits)
    {
        windows.erase (pluginAt (c, u));
        out.items.push_back ({ indexOfUnit (u), ch.units[(size_t) u].path, putPlugin (c, u, nullptr) });
    }
    ++lent;
    stopTimer();
    return true;
}

void InstrumentRack::giveBack (Borrowed b)
{
    const int c = channelOf (b.instrumentId);
    for (auto& item : b.items)
    {
        if (item.plugin == nullptr)
            continue;
        item.plugin->reset();
        const int u = unitOfIndex (item.index);
        if (c >= 0 && channels[(size_t) c].units[(size_t) u].path == item.path && pluginAt (c, u) == nullptr)
        {
            channels[(size_t) c].units[(size_t) u].pending = false;
            putPlugin (c, u, std::move (item.plugin));
        }
        else   // o instrumento saiu enquanto isso: o estado fica para o desfazer
        {
            liveStates[liveKey (b.instrumentId, item.index, item.path)] = PluginHost::getStateBase64 (*item.plugin);
            destroyPlugin (std::move (item.plugin));
        }
    }
    lent = juce::jmax (0, lent - 1);
    if (! frozen())
        apply();   // o que mudou durante o empréstimo
    notify();
}

juce::AudioPluginInstance* InstrumentRack::pluginAt (int c, int unit) const
{
    return unit == 0 ? engine.getInstrumentPlugin (c) : engine.getInstrumentEffect (c, indexOfUnit (unit));
}

std::unique_ptr<juce::AudioPluginInstance> InstrumentRack::putPlugin (int c, int unit, std::unique_ptr<juce::AudioPluginInstance> p)
{
    return unit == 0 ? engine.setInstrumentPlugin (c, std::move (p)) : engine.setInstrumentEffect (c, indexOfUnit (unit), std::move (p));
}

void InstrumentRack::destroyPlugin (std::unique_ptr<juce::AudioPluginInstance> p)
{
    windows.erase (p.get());   // editor antes do plugin
    p.reset();
}

int InstrumentRack::channelOf (const juce::String& instrumentId) const
{
    for (int c = 0; c < tl::maxInstruments; ++c)
        if (instrumentId.isNotEmpty() && channels[(size_t) c].instrumentId == instrumentId)
            return c;
    return -1;
}

const InstrumentRack::Unit* InstrumentRack::unitOf (const juce::String& instrumentId, int index) const
{
    const int c = channelOf (instrumentId);
    if (c < 0 || index < -1 || index >= tl::maxEffects)
        return nullptr;
    return &channels[(size_t) c].units[(size_t) unitOfIndex (index)];
}

bool InstrumentRack::locate (const juce::AudioPluginInstance* p, int& c, int& unit) const
{
    if (p == nullptr)
        return false;
    for (int ch = 0; ch < tl::maxInstruments; ++ch)
        for (int u = 0; u < unitsPerChannel; ++u)
            if (pluginAt (ch, u) == p)
            {
                c = ch;
                unit = u;
                return true;
            }
    return false;
}

juce::String InstrumentRack::captureState (const juce::String& instrumentId, int index)
{
    const int c = channelOf (instrumentId);
    auto* p = c >= 0 && index >= -1 && index < tl::maxEffects ? pluginAt (c, unitOfIndex (index)) : nullptr;
    return p != nullptr ? PluginHost::getStateBase64 (*p) : juce::String();
}

void InstrumentRack::captureStateOf (tl::ProjectEditor& editor, const juce::String& instrumentId)
{
    const int c = channelOf (instrumentId);
    const auto* inst = tl::findInstrument (editor.project(), instrumentId);
    if (c < 0 || inst == nullptr)
        return;
    for (int u = 0; u < unitsPerChannel; ++u)
    {
        auto& unit = channels[(size_t) c].units[(size_t) u];
        auto* p = pluginAt (c, u);
        const int index = indexOfUnit (u);
        // Só se o projeto tem esse plugin nessa posição (cadeia travada: o projeto pode já estar à frente do rack).
        const auto& projectPath = index < 0 ? inst->plugin.path
                                  : index < (int) inst->effects.size() ? inst->effects[(size_t) index].path : juce::String();
        if (p == nullptr || projectPath != unit.path)
            continue;
        unit.projectState = PluginHost::getStateBase64 (*p);
        editor.setPluginState (instrumentId, index, unit.projectState);
    }
}

void InstrumentRack::captureStates (tl::ProjectEditor& editor)
{
    for (const auto& ch : channels)
        if (ch.instrumentId.isNotEmpty())
            captureStateOf (editor, ch.instrumentId);
}

bool InstrumentRack::isLoaded (const juce::String& instrumentId, int index) const
{
    const int c = channelOf (instrumentId);
    return c >= 0 && index >= -1 && index < tl::maxEffects && pluginAt (c, unitOfIndex (index)) != nullptr;
}

juce::String InstrumentRack::loadError (const juce::String& instrumentId, int index) const
{
    const auto* unit = unitOf (instrumentId, index);
    return unit != nullptr ? unit->error : juce::String();
}

juce::String InstrumentRack::pluginName (const juce::String& instrumentId, int index) const
{
    const int c = channelOf (instrumentId);
    if (c >= 0 && index >= -1 && index < tl::maxEffects)
        if (auto* p = pluginAt (c, unitOfIndex (index)))
            return p->getName();
    const auto* unit = unitOf (instrumentId, index);
    return unit != nullptr && unit->path.isNotEmpty() ? pluginDisplayName (unit->path) : juce::String();
}

void InstrumentRack::openWindow (const juce::String& instrumentId, int index)
{
    const int c = channelOf (instrumentId);
    auto* p = c >= 0 && index >= -1 && index < tl::maxEffects ? pluginAt (c, unitOfIndex (index)) : nullptr;
    if (p == nullptr)
        return;

    if (auto it = windows.find (p); it != windows.end())
    {
        it->second->toFront (true);
        return;
    }

    auto window = std::make_unique<PluginWindow> (*p, windowTitle (c, unitOfIndex (index)));
    juce::WeakReference<InstrumentRack> weak (this);
    const auto* windowPtr = window.get();
    window->onClose = [weak, p, windowPtr]
    {
        // Fora do callback da própria janela, que vai ser destruída. O plugin pode ter mudado de lugar (ou saído).
        juce::MessageManager::callAsync ([weak, p, windowPtr]
        {
            if (weak == nullptr)
                return;
            const auto it = weak->windows.find (p);
            if (it == weak->windows.end() || it->second.get() != windowPtr)
                return;
            int ch = -1, u = -1;
            if (weak->onWindowClosed && weak->locate (p, ch, u))
                weak->onWindowClosed (weak->channels[(size_t) ch].instrumentId, indexOfUnit (u));
            weak->windows.erase (p);
        });
    };
    windows[p] = std::move (window);
}

juce::String InstrumentRack::windowTitle (int c, int unit) const
{
    auto* p = pluginAt (c, unit);
    if (p == nullptr)
        return {};
    const auto& name = channels[(size_t) c].name;
    return name.isNotEmpty() ? p->getName() + L" · " + name : p->getName();
}

void InstrumentRack::closeAllWindows()
{
    windows.clear();
}

InstrumentRack::PluginKind InstrumentRack::kindOf (const juce::String& pluginPath) const
{
    if (isBuiltinPath (pluginPath))
        return inst::isBuiltinEffect (pluginPath) ? PluginKind::effect : PluginKind::instrument;
    const auto it = kinds.find (pluginPath);
    return it != kinds.end() ? it->second : PluginKind::unknown;
}

DrumCatalog InstrumentRack::catalogFor (const juce::String& pluginPath) const
{
    if (pluginPath == builtin::bateria)
        return DrumCatalog::builtInBateriaBackbeat();
    const bool ssd5 = pluginPath.isNotEmpty() && ! isBuiltinPath (pluginPath) && PluginHost::isSsd5 (juce::File (pluginPath));
    return ssd5 ? ssd5Catalog : DrumCatalog::builtInGm();
}

MappingTable InstrumentRack::mappingFor (const juce::String& instrumentId) const
{
    const int c = channelOf (instrumentId);
    const auto profile = c >= 0 ? channels[(size_t) c].profile : juce::String();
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
    for (int c = 0; c < tl::maxInstruments; ++c)
    {
        for (int u = 0; u < unitsPerChannel; ++u)
            putPlugin (c, u, nullptr);   // destruído aqui (thread de mensagens), fora do áudio, depois das janelas
        channels[(size_t) c] = {};
        wanted[(size_t) c] = {};
    }
}

} // namespace bb
