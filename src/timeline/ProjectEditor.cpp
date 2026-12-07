#include "timeline/ProjectEditor.h"

namespace bb::tl
{

namespace
{
    class SnapshotAction final : public juce::UndoableAction
    {
    public:
        SnapshotAction (Project& target, Project beforeState, Project afterState)
            : project (target), before (std::move (beforeState)), after (std::move (afterState)) {}

        bool perform() override { restore (after); return true; }
        bool undo() override    { restore (before); return true; }

    private:
        // Tempo, compasso, looper, perfil, bypass e estado dos plugins ficam fora do desfazer: o instantâneo não os traz de
        // volta (o estado só fica o atual se o plugin naquela posição for o mesmo; desfazer a troca de plugin volta o
        // antigo com o estado que ele tinha).
        void restore (const Project& state)
        {
            const Project previous = project;
            project = state;
            project.bpm = previous.bpm;
            project.beatsPerBar = previous.beatsPerBar;
            project.looper = previous.looper;
            for (auto& i : project.instruments)
                if (const auto* old = findInstrument (previous, i.id))
                {
                    i.profile = old->profile;
                    if (old->plugin.path == i.plugin.path)
                        i.plugin.stateBase64 = old->plugin.stateBase64;
                    for (size_t e = 0; e < i.effects.size() && e < old->effects.size(); ++e)
                        if (old->effects[e].path == i.effects[e].path)
                        {
                            i.effects[e].stateBase64 = old->effects[e].stateBase64;
                            i.effects[e].bypass = old->effects[e].bypass;   // ligar/desligar também fica fora do desfazer
                        }
                }
        }

        Project& project;
        Project before, after;
    };
}

void ProjectEditor::reset (Project p)
{
    history.clearUndoHistory();
    current = std::move (p);
    sendChangeMessage();
}

bool ProjectEditor::apply (const juce::String& actionName, std::function<bool (Project&)> edit)
{
    Project next = current;
    if (! edit (next))
        return false;

    history.beginNewTransaction (actionName);
    history.perform (new SnapshotAction (current, current, std::move (next)));
    sendChangeMessage();
    return true;
}

bool ProjectEditor::setMeta (double bpm, int beatsPerBar)
{
    if (current.bpm == bpm && current.beatsPerBar == beatsPerBar)
        return false;
    current.bpm = bpm;
    current.beatsPerBar = beatsPerBar;
    sendChangeMessage();
    return true;
}

bool ProjectEditor::setPluginState (const juce::String& instrumentId, int index, const juce::String& stateBase64)
{
    auto* i = findInstrument (current, instrumentId);
    if (i == nullptr || index < -1 || index >= (int) i->effects.size())
        return false;
    auto& plugin = index < 0 ? i->plugin : i->effects[(size_t) index];
    if (plugin.stateBase64 == stateBase64)
        return false;
    plugin.stateBase64 = stateBase64;
    return true;
}

bool ProjectEditor::setEffectBypass (const juce::String& instrumentId, int index, bool bypass)
{
    auto* i = findInstrument (current, instrumentId);
    if (i == nullptr || index < 0 || index >= (int) i->effects.size() || i->effects[(size_t) index].bypass == bypass)
        return false;
    i->effects[(size_t) index].bypass = bypass;
    sendChangeMessage();
    return true;
}

bool ProjectEditor::setInstrumentProfile (const juce::String& instrumentId, const juce::String& profile)
{
    auto* i = findInstrument (current, instrumentId);
    if (i == nullptr || i->profile == profile)
        return false;
    i->profile = profile;
    sendChangeMessage();
    return true;
}

bool ProjectEditor::renameInstrumentProfile (const juce::String& oldName, const juce::String& newName)
{
    if (oldName.isEmpty() || oldName == newName)
        return false;
    bool changed = false;
    for (auto& i : current.instruments)
        if (i.input.kind == InputKind::midi && i.profile == oldName)
        {
            i.profile = newName;
            changed = true;
        }
    if (changed)
        sendChangeMessage();
    return changed;
}

bool ProjectEditor::setMidiInputId (const juce::String& instrumentId, const juce::String& identifier)
{
    auto* i = findInstrument (current, instrumentId);
    if (i == nullptr || i->input.kind != InputKind::midi || i->input.midiInput == identifier)
        return false;
    i->input.midiInput = identifier;
    return true;
}

bool ProjectEditor::setTrackInstrumentState (const juce::String& trackId, const juce::String& stateBase64)
{
    const auto* t = findTrack (current, trackId);
    return t != nullptr && setPluginState (t->instrumentId, -1, stateBase64);
}

bool ProjectEditor::undo()
{
    if (! history.undo())
        return false;
    sendChangeMessage();
    return true;
}

bool ProjectEditor::redo()
{
    if (! history.redo())
        return false;
    sendChangeMessage();
    return true;
}

} // namespace bb::tl
