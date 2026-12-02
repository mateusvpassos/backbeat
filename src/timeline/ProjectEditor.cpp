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
        // Tempo, compasso, looper, perfil e estado do plugin ficam fora do desfazer: o instantâneo não os traz de volta
        // (o estado só fica o atual se o plugin da faixa for o mesmo; desfazer a troca de plugin volta o antigo
        // com o estado que ele tinha).
        void restore (const Project& state)
        {
            const Project previous = project;
            project = state;
            project.bpm = previous.bpm;
            project.beatsPerBar = previous.beatsPerBar;
            project.looper = previous.looper;
            for (auto& t : project.tracks)
                if (const auto* old = findTrack (previous, t.id))
                {
                    t.instrument.profile = old->instrument.profile;
                    if (old->instrument.pluginPath == t.instrument.pluginPath)
                        t.instrument.stateBase64 = old->instrument.stateBase64;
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

bool ProjectEditor::setInstrumentState (const juce::String& trackId, const juce::String& stateBase64)
{
    auto* t = findTrack (current, trackId);
    if (t == nullptr || t->instrument.stateBase64 == stateBase64)
        return false;
    t->instrument.stateBase64 = stateBase64;
    return true;
}

bool ProjectEditor::setInstrumentProfile (const juce::String& trackId, const juce::String& profile)
{
    auto* t = findTrack (current, trackId);
    if (t == nullptr || t->instrument.profile == profile)
        return false;
    t->instrument.profile = profile;
    sendChangeMessage();
    return true;
}

bool ProjectEditor::renameInstrumentProfile (const juce::String& oldName, const juce::String& newName)
{
    if (oldName.isEmpty() || oldName == newName)
        return false;
    bool changed = false;
    for (auto& t : current.tracks)
        if (t.source.kind == SourceKind::instrument && t.instrument.profile == oldName)
        {
            t.instrument.profile = newName;
            changed = true;
        }
    if (changed)
        sendChangeMessage();
    return changed;
}

bool ProjectEditor::setMidiInputId (const juce::String& trackId, const juce::String& identifier)
{
    auto* t = findTrack (current, trackId);
    if (t == nullptr || t->source.kind != SourceKind::instrument || t->source.midiInput == identifier)
        return false;
    t->source.midiInput = identifier;
    return true;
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
