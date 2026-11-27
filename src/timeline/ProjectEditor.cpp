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

        bool perform() override { project = after; return true; }
        bool undo() override    { project = before; return true; }

    private:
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
