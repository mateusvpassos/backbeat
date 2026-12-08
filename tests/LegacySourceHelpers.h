#pragma once

// Só para testes: o modelo antigo "uma origem por faixa" em cima de instrumentos (um instrumento por faixa criada
// por aqui). O produto fala em instrumentos (addTrack por id, setTrackInstrument); vários testes antigos montam
// projetos pela origem, e estes atalhos os mantêm legíveis.

#include "timeline/Project.h"
#include "timeline/ProjectEditor.h"

#include <algorithm>
#include <optional>

namespace bb::tl
{

inline Source trackSource (const Project& p, const Track& t)
{
    const auto* i = trackInstrument (p, t);
    return i != nullptr ? sourceOf (i->input) : Source{};
}

inline bool trackMonitor (const Project& p, const Track& t)
{
    const auto* i = trackInstrument (p, t);
    return i != nullptr && i->monitor;
}

inline juce::String trackPluginPath (const Project& p, const Track& t)
{
    const auto* i = trackInstrument (p, t);
    return i != nullptr && i->input.kind == InputKind::midi ? i->plugin.path : juce::String();
}

// Faixa nova com um instrumento novo para a origem (Source{} = sem instrumento). "" se já há maxTracks ou
// maxInstruments (projeto intacto).
inline juce::String addTrack (Project& p, const Source& source, const juce::String& name)
{
    if ((int) p.tracks.size() >= maxTracks)
        return {};
    juce::String instrumentId;
    if (source.kind != SourceKind::none)
    {
        instrumentId = addInstrument (p, inputOf (source), name);
        if (instrumentId.isEmpty())
            return {};
    }
    return addTrack (p, instrumentId, name);
}

inline bool setTrackMonitor (Project& p, const juce::String& trackId, bool on)
{
    const auto* t = findTrack (p, trackId);
    auto* i = t != nullptr ? trackInstrument (p, *t) : nullptr;
    if (i == nullptr || ! sourceOf (i->input).canMonitor() || i->monitor == on)
        return false;
    i->monitor = on;
    return true;
}

// Troca a origem: mexe no instrumento da faixa se só ela o usa (o plugin fica se continuar MIDI), senão cria outro
// copiando efeitos e volume (e plugin e perfil, se MIDI); ouvir desliga; Source{} solta o instrumento e desarma.
inline bool setTrackSource (Project& p, const juce::String& trackId, const Source& source)
{
    auto* t = findTrack (p, trackId);
    if (t == nullptr)
        return false;

    if (source.kind == SourceKind::none)
    {
        t->instrumentId = {};
        t->armed = false;
        return true;
    }

    const auto users = std::count_if (p.tracks.begin(), p.tracks.end(),
                                      [&] (const Track& o) { return o.instrumentId.isNotEmpty() && o.instrumentId == t->instrumentId; });
    if (auto* i = trackInstrument (p, *t); i != nullptr && users == 1)
    {
        const auto input = inputOf (source);
        if (input.kind != InputKind::midi)
        {
            i->plugin = {};
            i->profile = {};
        }
        i->input = input;
        i->monitor = false;
        return true;
    }

    if ((int) p.instruments.size() >= maxInstruments)
        return false;
    const auto trackName = t->name;
    const auto* shared = trackInstrument (p, *t);
    const auto old = shared != nullptr ? std::optional<Instrument> (*shared) : std::nullopt;
    const auto id = addInstrument (p, inputOf (source), trackName);
    auto* added = findInstrument (p, id);
    if (added == nullptr)
        return false;
    if (old.has_value())
    {
        added->effects = old->effects;
        added->gainDb = old->gainDb;
        if (added->input.kind == InputKind::midi)
        {
            added->plugin = old->plugin;
            added->profile = old->profile;
        }
    }
    findTrack (p, trackId)->instrumentId = id;
    return true;
}

// Estado do plugin do instrumento da faixa (sem desfazer).
inline bool setTrackInstrumentState (ProjectEditor& ed, const juce::String& trackId, const juce::String& stateBase64)
{
    const auto* t = findTrack (ed.project(), trackId);
    return t != nullptr && ed.setPluginState (t->instrumentId, -1, stateBase64);
}

} // namespace bb::tl
