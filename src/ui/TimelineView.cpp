#include "ui/TimelineView.h"

#include "ui/Icons.h"
#include "ui/LevelMeter.h"
#include "ui/PanControl.h"
#include "timeline/ClipEnvelope.h"
#include "timeline/MidiClip.h"
#include "ui/Theme.h"
#include "ui/TimelineScroll.h"

#include <algorithm>
#include <cmath>
#include <limits>

namespace bb
{

namespace
{
    constexpr int clipInset = 8;          // margem do clipe dentro da linha (topo e base)
    constexpr int labelHeight = 16;

    // Cor da faixa = cor do tipo de entrada do instrumento dela (sem instrumento: a cor neutra de importados).
    juce::Colour colourOf (const tl::Instrument* i)
    {
        return juce::Colour (tl::sourceColour (i != nullptr ? tl::sourceOf (i->input).kind : tl::SourceKind::none));
    }

    void styleSmallButton (juce::TextButton& b, const juce::String& tip, juce::Colour on)
    {
        b.setClickingTogglesState (false);
        b.getProperties().set ("onColour", (juce::int64) on.getARGB());
        b.setTooltip (tip);
        b.setWantsKeyboardFocus (false);
    }
}

juce::String clipDisplayName (const tl::Clip& c)
{
    if (c.isMidi())
        return L"Notas";
    const auto folder = c.file.upToLastOccurrenceOf ("/", false, false);
    if (folder.startsWith ("take-"))
        return L"Take " + folder.fromFirstOccurrenceOf ("take-", false, false);
    const auto name = c.file.fromLastOccurrenceOf ("/", false, false);
    return name.upToLastOccurrenceOf (".", false, false).isNotEmpty() ? name.upToLastOccurrenceOf (".", false, false) : name;
}

// ---------------------------------------------------------------------------
// Cabeçalho de faixa (260 x 92): ponto + nome + ● M S ⋯, instrumento (origem), volume + medidor
// ---------------------------------------------------------------------------

class TimelineView::TrackHeader final : public juce::Component
{
public:
    explicit TrackHeader (TimelineView& o) : owner (o)
    {
        name.setFont (theme::font (13.0f, theme::Weight::semibold));
        name.setColour (juce::Label::textColourId, theme::text);
        name.setEditable (false, true, false);   // duplo clique renomeia
        name.setTooltip (L"Clique duas vezes para renomear");
        name.addMouseListener (this, false);
        name.onTextChange = [this] { owner.renameTrack (trackId, name.getText()); };

        arm.getProperties().set ("icon", "record");
        styleSmallButton (arm, L"Armar: grava esta faixa no próximo ● (o instrumento decide o que entra)", theme::danger);
        styleSmallButton (mute, L"Mudo", theme::warn);
        styleSmallButton (solo, L"Solo", theme::accent);
        more.getProperties().set ("icon", "more");
        more.getProperties().set ("variant", "ghost");
        more.setTooltip (L"Mais opções da faixa");
        more.setWantsKeyboardFocus (false);

        source.getProperties().set ("align", "left");
        source.setWantsKeyboardFocus (false);

        volume.setSliderStyle (juce::Slider::LinearHorizontal);
        volume.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
        volume.setRange (minDb, maxDb, 0.1);
        volume.setSkewFactorFromMidPoint (-12.0);
        volume.setDoubleClickReturnValue (true, 0.0);
        volume.setScrollWheelEnabled (false);    // a roda rola a timeline
        volume.setPopupDisplayEnabled (true, false, nullptr);
        volume.setTextValueSuffix (" dB");
        volume.textFromValueFunction = [] (double v)
        {
            return v <= minDb + 0.05 ? juce::String (L"-∞") : juce::String (v, 1);
        };
        volume.setTooltip (L"Volume da reprodução dos clipes desta faixa (duplo clique: 0 dB)");
        volume.setWantsKeyboardFocus (false);
        volume.onValueChange = [this]
        {
            if (owner.onGainPreview)
                owner.onGainPreview (owner.trackIndexOf (trackId), volume.getValue());
            if (! volume.isMouseButtonDown())   // duplo clique
                owner.setTrackGain (trackId, volume.getValue());
        };
        volume.onDragEnd = [this] { owner.setTrackGain (trackId, volume.getValue()); };

        pan.onPreview = [this] (float p)
        {
            if (owner.onPanPreview)
                owner.onPanPreview (owner.trackIndexOf (trackId), p);
        };
        pan.onCommit = [this] (float p) { owner.setTrackPan (trackId, p); };

        arm.onClick     = [this] { owner.toggleArm (trackId); };
        mute.onClick    = [this] { owner.toggleMute (trackId); };
        solo.onClick    = [this] { owner.toggleSolo (trackId); };
        more.onClick    = [this] { showMenu(); };
        source.onClick  = [this] { showInstrumentMenu(); };

        for (auto* c : std::initializer_list<juce::Component*> { &name, &arm, &mute, &solo, &more, &source,
                                                                 &volume, &pan, &meter })
            addAndMakeVisible (c);
    }

    void update (const tl::Project& project, const tl::Track& t, bool isSelected, bool locked)
    {
        trackId = t.id;
        const auto* instrument = tl::trackInstrument (project, t);
        colour = colourOf (instrument);
        selected = isSelected;
        if (! name.isBeingEdited())
            name.setText (t.name, juce::dontSendNotification);
        const bool canRecord = instrument != nullptr && instrument->input.kind != tl::InputKind::none;
        arm.setToggleState (t.armed, juce::dontSendNotification);
        arm.setEnabled (canRecord);
        arm.setTooltip (! canRecord ? juce::String (L"Sem instrumento: escolha um para gravar")
                                    : juce::String (L"Armar: grava esta faixa no próximo ●"));
        mute.setToggleState (t.mute, juce::dontSendNotification);
        solo.setToggleState (t.solo, juce::dontSendNotification);

        source.setButtonText (instrument != nullptr ? instrument->name : juce::String (L"Sem instrumento"));
        source.setEnabled (! locked);
        const auto problem = instrument != nullptr && owner.instrumentProblem ? owner.instrumentProblem (*instrument) : juce::String();
        if (problem.isNotEmpty())
            source.getProperties().set ("textColour", (juce::int64) theme::danger.getARGB());
        else
            source.getProperties().remove ("textColour");
        const auto note = instrument != nullptr && owner.instrumentNote ? owner.instrumentNote (*instrument) : juce::String();
        source.setTooltip (problem.isNotEmpty() ? problem
                         : note.isNotEmpty() ? note
                         : locked ? juce::String (L"Pare a reprodução ou a gravação para trocar o instrumento")
                                  : juce::String (L"Instrumento que esta faixa grava (a entrada e os plugins ficam na tela Instrumentos)"));
        editLocked = locked;

        if (! volume.isMouseButtonDown())
            volume.setValue (t.gainDb, juce::dontSendNotification);
        pan.setPan (t.pan);
        meter.setBarColour (colour);
        resized();
        repaint();
    }

    void setLevel (float peak, bool clipped)
    {
        meter.setPeak (peak);
        meter.setClipped (clipped || peak >= 1.0f);
    }

    void paint (juce::Graphics& g) override
    {
        g.fillAll (selected ? theme::panel2 : theme::panel);
        g.setColour (theme::border);
        g.fillRect (getWidth() - 1, 0, 1, getHeight());
        g.fillRect (0, getHeight() - 1, getWidth(), 1);
        if (selected)
        {
            g.setColour (theme::accent);
            g.fillRect (0, 0, 2, getHeight() - 1);
        }
        g.setColour (colour);
        g.fillEllipse (12.0f, 10.0f + 6.0f, 10.0f, 10.0f);
    }

    void resized() override
    {
        auto r = getLocalBounds().reduced (12, 10);
        auto top = r.removeFromTop (22);
        top.removeFromLeft (18);   // ponto
        more.setBounds (top.removeFromRight (24));
        top.removeFromRight (4);
        solo.setBounds (top.removeFromRight (24));
        top.removeFromRight (4);
        mute.setBounds (top.removeFromRight (24));
        top.removeFromRight (4);
        arm.setBounds (top.removeFromRight (24));
        top.removeFromRight (6);
        name.setBounds (top.withTrimmedLeft (-4));   // o Label tem 4px de borda interna

        r.removeFromTop (6);
        source.setBounds (r.removeFromTop (22));

        r.removeFromTop (6);
        auto row = r.removeFromTop (16);
        volume.setBounds (row.removeFromLeft (112));
        row.removeFromLeft (8);
        pan.setBounds (row.removeFromLeft (44));
        row.removeFromLeft (10);
        meter.setBounds (row.withSizeKeepingCentre (row.getWidth(), 6));
    }

    void mouseDown (const juce::MouseEvent&) override { owner.selectTrack (trackId); }

    juce::String trackId;

private:
    static constexpr double minDb = -60.0, maxDb = 6.0;

    void showMenu()
    {
        juce::PopupMenu menu;
        const auto& p = owner.editor.project();
        const auto* t = tl::findTrack (p, trackId);
        const auto* inst = t != nullptr ? tl::trackInstrument (p, *t) : nullptr;
        const bool midi = inst != nullptr && inst->input.kind == tl::InputKind::midi;
        menu.addItem (3, L"Novo clipe de notas no cursor", midi);
        menu.addItem (4, L"Gravar como notas (dá para editar depois)", midi && ! editLocked, midi && t->recordNotes);
        menu.addSeparator();
        menu.addItem (1, L"Renomear");
        menu.addItem (2, editLocked ? juce::String (L"Apagar faixa (pare antes)") : juce::String (L"Apagar faixa"),
                      ! editLocked);
        juce::Component::SafePointer<TrackHeader> safe (this);
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&more), [safe] (int id)
        {
            if (safe == nullptr)
                return;
            if (id == 1)
                safe->name.showEditor();
            else if (id == 2)
                safe->owner.deleteTrack (safe->trackId);
            else if (id == 3)
                safe->owner.createNotesClip (safe->trackId, safe->owner.getPlayhead ? safe->owner.getPlayhead() : 0);
            else if (id == 4)
                safe->owner.toggleRecordNotes (safe->trackId);
        });
    }

    // Menu: os instrumentos do projeto pelo nome (o da faixa marcado), "Nenhuma" e "Novo instrumento...".
    void showInstrumentMenu()
    {
        owner.selectTrack (trackId);
        if (editLocked)
            return;
        enum { none = 1000, create = 1001 };
        const auto& p = owner.editor.project();
        const auto* track = tl::findTrack (p, trackId);
        const auto current = track != nullptr ? track->instrumentId : juce::String();
        juce::PopupMenu menu;
        std::vector<juce::String> ids;
        for (const auto& inst : p.instruments)
        {
            ids.push_back (inst.id);
            menu.addItem ((int) ids.size(), inst.name, true, inst.id == current);
        }
        if (! ids.empty())
            menu.addSeparator();
        menu.addItem (none, L"Sem instrumento", true, current.isEmpty());
        menu.addItem (create, L"Novo instrumento...");

        juce::Component::SafePointer<TimelineView> view (&owner);
        const auto id = trackId;
        menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&source),
                            [view, id, ids = std::move (ids)] (int choice)
        {
            if (view == nullptr || choice <= 0)
                return;
            if (choice == create)
            {
                if (view->onNewInstrument)
                    view->onNewInstrument (id);
            }
            else
            {
                view->changeTrackInstrument (id, choice == none ? juce::String() : ids[(size_t) choice - 1]);
            }
        });
    }

    TimelineView& owner;
    juce::Colour colour { theme::muted };
    bool selected = false, editLocked = false;
    juce::Label name;
    juce::TextButton arm, mute { "M" }, solo { "S" }, more, source;
    juce::Slider volume;
    PanControl pan;
    LevelMeter meter;
};

// ---------------------------------------------------------------------------
// Vista
// ---------------------------------------------------------------------------

TimelineView::TimelineView (tl::ProjectEditor& e, tl::PeakCache& p) : editor (e), peaks (p)
{
    setWantsKeyboardFocus (true);
    setOpaque (true);

    headerStrip.setInterceptsMouseClicks (false, true);
    addAndMakeVisible (headerStrip);

    snapButton.setButtonText (L"Encaixe");
    snapButton.setClickingTogglesState (true);
    snapButton.setToggleState (true, juce::dontSendNotification);
    snapButton.getProperties().set ("onColour", (juce::int64) theme::accent.getARGB());
    snapButton.setTooltip (L"Encaixe na batida ao mover, aparar e marcar o loop (segure Alt para soltar)");
    snapButton.setWantsKeyboardFocus (false);
    addAndMakeVisible (snapButton);

    editor.addChangeListener (this);
    syncHeaders();
}

TimelineView::~TimelineView()
{
    editor.removeChangeListener (this);
}

void TimelineView::setAudioDir (const juce::File& dir)
{
    if (dir == audioDir)
        return;
    audioDir = dir;
    selectOnly ({});
    clipboard.clear();   // caminhos de outro projeto
    selectedTrackId = {};
    syncHeaders();
    dirty = true;
}

void TimelineView::setTrackLevel (int trackIndex, float linearPeak, bool clipped)
{
    if (juce::isPositiveAndBelow (trackIndex, (int) headers.size()))
        headers[(size_t) trackIndex]->setLevel (linearPeak, clipped);
}

void TimelineView::setEditLocked (bool locked)
{
    if (locked == editLocked)
        return;
    editLocked = locked;
    syncHeaders();
}

void TimelineView::changeListenerCallback (juce::ChangeBroadcaster*)
{
    // A seleção some junto com o que foi apagado (ou desfeito).
    const auto& p = editor.project();
    auto kept = selection;
    kept.erase (std::remove_if (kept.begin(), kept.end(), [&p] (const juce::String& id) { return tl::findClip (p, id) == nullptr; }), kept.end());
    if (kept.size() != selection.size())
        setSelection (std::move (kept));
    if (selectedTrackId.isNotEmpty() && tl::findTrack (p, selectedTrackId) == nullptr)
        selectedTrackId = {};
    syncHeaders();
    clampView();
    dirty = true;
}

void TimelineView::syncHeaders()
{
    const auto& p = editor.project();
    const auto n = audioDir == juce::File() ? (size_t) 0 : p.tracks.size();

    while (headers.size() > n)
        headers.pop_back();
    while (headers.size() < n)
    {
        headers.push_back (std::make_unique<TrackHeader> (*this));
        headerStrip.addAndMakeVisible (*headers.back());
    }

    for (size_t i = 0; i < n; ++i)
    {
        const auto& t = p.tracks[i];
        headers[i]->update (p, t, t.id == selectedTrackId, editLocked);
    }
    layoutHeaders();
}

void TimelineView::layoutHeaders()
{
    for (size_t i = 0; i < headers.size(); ++i)
        headers[i]->setBounds (0, (int) i * rowHeight - scrollY, headerWidth, rowHeight);
}

void TimelineView::selectTrack (const juce::String& trackId)
{
    if (selectedTrackId != trackId)
    {
        selectedTrackId = trackId;
        selectOnly ({});
        syncHeaders();
        dirty = true;
    }
    grabKeyboardFocus();
}

void TimelineView::resized()
{
    headerStrip.setBounds (0, rulerHeight, headerWidth, juce::jmax (0, getHeight() - rulerHeight));
    snapButton.setBounds (headerWidth - 12 - 78, (rulerHeight - 20) / 2, 78, 20);
    layoutHeaders();
    if (needsFit && getWidth() > headerWidth + 50)
        zoomToFit();
    clampView();
}

void TimelineView::zoomToFit()
{
    const auto& p = editor.project();
    const double barSamples = 60.0 / juce::jmax (1.0, p.bpm) * p.sampleRate * juce::jmax (1, p.beatsPerBar);
    const double span = juce::jmax ((double) tl::projectEnd (p) * 1.08, barSamples * 16.0);
    const int width = laneArea().getWidth();
    if (width <= 50)
    {
        needsFit = true;
        return;
    }
    samplesPerPixel = span / width;
    viewStart = 0;
    scrollY = 0;
    needsFit = false;
    layoutHeaders();
    dirty = true;
}

void TimelineView::tick()
{
    const auto now = getPlayhead ? getPlayhead() : 0;
    if (now != lastPlayhead)
    {
        followPlayhead (now);
        lastPlayhead = now;
        dirty = true;
    }
    if (dirty)
    {
        dirty = false;
        repaint (headerWidth, 0, juce::jmax (0, getWidth() - headerWidth), getHeight());
    }
}

void TimelineView::followPlayhead (tl::SamplePos now)
{
    // O cursor andou: tocando, a vista vira a página perto da borda; voltando (início, loop), vai até ele.
    if (drag == Drag::none && lastPlayhead >= 0 && now != lastPlayhead)
        showPosition (now);
}

void TimelineView::revealPlayhead()
{
    // Também quando o cursor já estava lá e só a vista foi rolada para longe.
    showPosition (getPlayhead ? getPlayhead() : 0);
}

void TimelineView::showPosition (tl::SamplePos pos)
{
    const auto visible = (tl::SamplePos) (laneArea().getWidth() * samplesPerPixel);
    if (const auto start = viewStartToShow (pos, viewStart, visible, (tl::SamplePos) (24.0 * samplesPerPixel)))
    {
        viewStart = *start;
        clampView();
        dirty = true;
    }
}

// ---------------------------------------------------------------------------
// Edições dos cabeçalhos (sempre por ProjectEditor::apply)
// ---------------------------------------------------------------------------

void TimelineView::toggleArm (const juce::String& trackId)
{
    int index = -1;
    editor.apply (L"Armar faixa", [&] (tl::Project& p)
    {
        auto* t = tl::findTrack (p, trackId);
        const auto* instrument = t != nullptr ? tl::trackInstrument (p, *t) : nullptr;
        if (instrument == nullptr || instrument->input.kind == tl::InputKind::none)
            return false;
        t->armed = ! t->armed;
        index = (int) (t - p.tracks.data());
        return true;
    });
    if (index >= 0 && onArmChanged)
        onArmChanged (index);
}

void TimelineView::toggleMute (const juce::String& trackId)
{
    editor.apply (L"Mudo", [&] (tl::Project& p)
    {
        auto* t = tl::findTrack (p, trackId);
        return t != nullptr && (t->mute = ! t->mute, true);
    });
}

void TimelineView::toggleSolo (const juce::String& trackId)
{
    editor.apply (L"Solo", [&] (tl::Project& p)
    {
        auto* t = tl::findTrack (p, trackId);
        return t != nullptr && (t->solo = ! t->solo, true);
    });
}

void TimelineView::renameTrack (const juce::String& trackId, const juce::String& newName)
{
    const auto clean = newName.trim();
    const bool changed = editor.apply (L"Renomear faixa", [&] (tl::Project& p)
    {
        auto* t = tl::findTrack (p, trackId);
        if (t == nullptr || clean.isEmpty() || t->name == clean)
            return false;
        t->name = clean;
        return true;
    });
    if (! changed)
        syncHeaders();   // nome vazio: volta o anterior
}

void TimelineView::deleteTrack (const juce::String& trackId)
{
    if (editLocked)   // apagar desloca os slots das faixas seguintes
        return;
    editor.apply (L"Apagar faixa", [&] (tl::Project& p) { return tl::removeTrack (p, trackId); });
}

void TimelineView::setTrackGain (const juce::String& trackId, double gainDb)
{
    const auto db = (float) gainDb;
    editor.apply (L"Volume da faixa", [&] (tl::Project& p)
    {
        auto* t = tl::findTrack (p, trackId);
        if (t == nullptr || std::abs (t->gainDb - db) < 0.01f)
            return false;
        t->gainDb = db;
        return true;
    });
}

void TimelineView::setTrackPan (const juce::String& trackId, float pan)
{
    editor.apply (L"Pan da faixa", [&] (tl::Project& p)
    {
        auto* t = tl::findTrack (p, trackId);
        return t != nullptr && t->pan != pan && (t->pan = pan, true);
    });
}

void TimelineView::toggleRecordNotes (const juce::String& trackId)
{
    bool on = false;
    editor.apply (L"Gravar como notas", [&] (tl::Project& p)
    {
        auto* t = tl::findTrack (p, trackId);
        return t != nullptr && (t->recordNotes = on = ! t->recordNotes, true);
    });
    if (onStatus)
        onStatus (on ? L"Os próximos takes desta faixa viram clipes de notas." : L"Os próximos takes desta faixa voltam a ser áudio.");
}

void TimelineView::createNotesClip (const juce::String& trackId, tl::SamplePos at)
{
    const auto& p = editor.project();
    const auto* t = tl::findTrack (p, trackId);
    if (t == nullptr)
        return;
    // 4 compassos a partir do começo do compasso, sem cobrir nenhum clipe.
    const double bar = 60.0 / juce::jmax (1.0, p.bpm) * p.sampleRate * juce::jmax (1, p.beatsPerBar);
    auto from = (tl::SamplePos) std::llround (std::floor ((double) at / bar + 0.001) * bar);
    auto to = from + (tl::SamplePos) std::llround (4.0 * bar);
    for (const auto& c : t->clips)
    {
        if (c.start <= at && c.start + c.length > at)
        {
            if (onStatus)
                onStatus (L"Já existe um clipe aí: leve o cursor para um espaço vazio da faixa.");
            return;
        }
        if (c.start + c.length <= at)
            from = juce::jmax (from, c.start + c.length);
        else if (c.start > at)
            to = juce::jmin (to, c.start);
    }
    auto clip = tl::makeMidiClip (tl::makeNotes ({}), from, to - from);
    const auto id = clip.id;
    if (! editor.apply (L"Novo clipe de notas", [&] (tl::Project& proj) { return tl::placeClip (proj, trackId, clip); }))
        return;
    selectOnly (id);
    if (onEditNotes)
        onEditNotes (id);
}

void TimelineView::convertToNotes (const std::vector<juce::String>& ids)
{
    int converted = 0;
    editor.apply (L"Transformar em notas", [&] (tl::Project& p)
    {
        for (const auto& id : ids)
            if (auto* c = tl::findClip (p, id); c != nullptr && tl::audioClipToNotes (*c, audioDir, p.sampleRate))
                ++converted;
        return converted > 0;
    });
    if (onStatus)
        onStatus (converted > 0 ? L"Agora são notas: duplo clique edita. Ctrl+Z volta o áudio." : L"Este take não tem notas gravadas.");
}

void TimelineView::changeTrackInstrument (const juce::String& trackId, const juce::String& instrumentId)
{
    if (editLocked)
        return;
    editor.apply (L"Trocar instrumento", [&] (tl::Project& p) { return tl::setTrackInstrument (p, trackId, instrumentId); });
}

int TimelineView::trackIndexOf (const juce::String& trackId) const
{
    const auto& tracks = editor.project().tracks;
    for (size_t i = 0; i < tracks.size(); ++i)
        if (tracks[i].id == trackId)
            return (int) i;
    return -1;
}

// ---------------------------------------------------------------------------
// Seleção e área de transferência
// ---------------------------------------------------------------------------

void TimelineView::setSelection (std::vector<juce::String> ids)
{
    selection = std::move (ids);
    if (! isSelected (selectedClipId))
        selectedClipId = selection.empty() ? juce::String() : selection.back();
    dirty = true;
}

void TimelineView::selectOnly (const juce::String& clipId)
{
    selectedClipId = clipId;
    setSelection (clipId.isEmpty() ? std::vector<juce::String>() : std::vector<juce::String> { clipId });
}

void TimelineView::toggleSelected (const juce::String& clipId)
{
    auto ids = selection;
    if (const auto it = std::find (ids.begin(), ids.end(), clipId); it != ids.end())
        ids.erase (it);
    else
    {
        ids.push_back (clipId);
        selectedClipId = clipId;
    }
    setSelection (std::move (ids));
}

void TimelineView::copySelection()
{
    if (selection.empty())
        return;
    clipboard = tl::copyClips (editor.project(), selection);
    if (onStatus)
        onStatus (clipboard.size() == 1 ? juce::String (L"Clipe copiado. Ctrl+V cola no cursor, na faixa selecionada.")
                                        : juce::String ((int) clipboard.size()) + L" clipes copiados. Ctrl+V cola no cursor.");
}

void TimelineView::pasteAt (tl::SamplePos at, int trackIndex, const juce::String& actionName)
{
    if (clipboard.empty())
        return;
    std::vector<juce::String> ids;
    editor.apply (actionName, [&] (tl::Project& p)
    {
        ids = tl::pasteClips (p, clipboard, at, trackIndex);
        return ! ids.empty();
    });
    if (! ids.empty())
        setSelection (std::move (ids));
    else if (onStatus)
        onStatus (L"Faltam faixas abaixo da selecionada para colar todos os clipes.");
}

void TimelineView::duplicateSelection()
{
    const auto& p = editor.project();
    const int row = tl::firstTrackOf (p, selection);
    if (row < 0)
        return;
    auto start = std::numeric_limits<tl::SamplePos>::max();
    for (const auto& id : selection)
        if (const auto* c = tl::findClip (p, id))
            start = juce::jmin (start, c->start);
    const auto kept = std::move (clipboard);   // duplicar não mexe no que foi copiado
    clipboard = tl::copyClips (p, selection);
    pasteAt (start + tl::clipboardLength (clipboard), row, L"Duplicar");
    clipboard = kept;
}

void TimelineView::deleteSelection()
{
    const auto ids = selection;
    if (editor.apply (ids.size() > 1 ? L"Apagar clipes" : L"Apagar clipe", [&] (tl::Project& p) { return tl::deleteClips (p, ids); }))
        selectOnly ({});
}

// ---------------------------------------------------------------------------
// Teclado
// ---------------------------------------------------------------------------

bool TimelineView::handleShortcut (const juce::KeyPress& key)
{
    if (audioDir == juce::File())
        return false;
    if (dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;

    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    const bool fKey = (code & 0x10000) != 0;   // F-keys e setas (bit do JUCE no Windows)

    if (code == juce::KeyPress::homeKey && ! mods.isAnyModifierKeyDown())
    {
        if (onSeek)
            onSeek (0);
        revealPlayhead();
        return true;
    }

    if (mods.isCommandDown() && ! mods.isAltDown() && ! fKey)
    {
        const auto c = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) code);
        if (editLocked && (c == 'z' || c == 'y'))
        {
            // Desfazer pode recriar/apagar faixas ou trocar origens: tocando ou gravando, não.
            if (onStatus)
                onStatus (L"Pare a reprodução ou a gravação para desfazer ou refazer.");

            return true;
        }
        if (c == 'z' && ! mods.isShiftDown())
        {
            if (! editor.undo() && onStatus)
                onStatus (L"Nada para desfazer.");
            return true;
        }
        if (c == 'y' || (c == 'z' && mods.isShiftDown()))
        {
            if (! editor.redo() && onStatus)
                onStatus (L"Nada para refazer.");
            return true;
        }
        switch ((char) c)
        {
            case 'a':
            {
                std::vector<juce::String> all;
                for (const auto& t : editor.project().tracks)
                    for (const auto& clip : t.clips)
                        all.push_back (clip.id);
                setSelection (std::move (all));
                return true;
            }
            case 'c':
                copySelection();
                return true;
            case 'x':
                copySelection();
                deleteSelection();
                return true;
            case 'd':
                duplicateSelection();
                return true;
            case 'v':
            {
                const int selected = trackIndexOf (selectedTrackId);
                pasteAt (getPlayhead ? getPlayhead() : 0, selected >= 0 ? selected : 0, L"Colar");
                return true;
            }
            default: break;
        }
        return false;
    }

    if (selection.empty() || mods.isCommandDown() || mods.isAltDown())
        return false;

    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
    {
        deleteSelection();
        return true;
    }

    if (! fKey && juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) code) == 's')
    {
        const auto ids = selection;
        const auto at = getPlayhead ? getPlayhead() : 0;
        const auto splitAll = [&] (tl::Project& p)
        {
            bool any = false;
            for (const auto& id : ids)
                any = tl::splitClip (p, id, at) || any;
            return any;
        };
        if (! editor.apply (L"Dividir clipe", splitAll) && onStatus)
            onStatus (L"Para dividir, ponha o cursor dentro do clipe selecionado.");
        return true;
    }
    return false;
}

// ---------------------------------------------------------------------------
// Geometria
// ---------------------------------------------------------------------------

juce::Rectangle<int> TimelineView::laneArea() const
{
    return { headerWidth, rulerHeight, juce::jmax (0, getWidth() - headerWidth), juce::jmax (0, getHeight() - rulerHeight) };
}

juce::Rectangle<int> TimelineView::rulerArea() const
{
    return { headerWidth, 0, juce::jmax (0, getWidth() - headerWidth), rulerHeight };
}

float TimelineView::sampleToX (tl::SamplePos s) const
{
    return (float) headerWidth + (float) ((double) (s - viewStart) / samplesPerPixel);
}

tl::SamplePos TimelineView::xToSample (float x) const
{
    return viewStart + (tl::SamplePos) std::llround ((x - (float) headerWidth) * samplesPerPixel);
}

int TimelineView::rowTop (int trackIndex) const
{
    return rulerHeight + trackIndex * rowHeight - scrollY;
}

int TimelineView::trackIndexAt (int y) const
{
    if (y < rulerHeight)
        return -1;
    const int index = (y - rulerHeight + scrollY) / rowHeight;
    return index < visibleTrackCount() ? index : -1;
}

juce::Rectangle<float> TimelineView::clipBounds (const tl::Clip& c, int trackIndex) const
{
    const float x0 = sampleToX (c.start), x1 = sampleToX (c.start + c.length);
    const int top = rowTop (trackIndex) + clipInset;
    return { x0, (float) top, juce::jmax (2.0f, x1 - x0), (float) (rowHeight - 2 * clipInset) };
}

tl::SamplePos TimelineView::snap (tl::SamplePos s, const juce::ModifierKeys& mods) const
{
    if (! snapButton.getToggleState() || mods.isAltDown())
        return s;
    const auto& p = editor.project();
    return tl::snapToBeat (s, p.bpm, p.sampleRate);
}

void TimelineView::clampView()
{
    viewStart = juce::jmax ((tl::SamplePos) 0, viewStart);
    const int content = (int) headers.size() * rowHeight;
    scrollY = juce::jlimit (0, juce::jmax (0, content - laneArea().getHeight()), scrollY);
    layoutHeaders();
}

void TimelineView::scrollTracksBy (int pixels)
{
    scrollY += pixels;
    clampView();
    dirty = true;
}

// ---------------------------------------------------------------------------
// Pintura
// ---------------------------------------------------------------------------

void TimelineView::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
    paintLanes (g);
    paintRuler (g);
    paintPlayhead (g);
}

void TimelineView::paintRuler (juce::Graphics& g)
{
    g.setColour (theme::panel);
    g.fillRect (0, 0, getWidth(), rulerHeight);
    g.setColour (theme::border);
    g.fillRect (0, rulerHeight - 1, getWidth(), 1);
    g.fillRect (headerWidth - 1, 0, 1, rulerHeight);

    if (audioDir == juce::File())
        return;

    const auto r = rulerArea();
    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (r);

    // Região do loop (accent-soft; mais forte com o loop ligado).
    const auto& p = editor.project();
    tl::SamplePos a = p.loopStart, b = p.loopEnd;
    bool on = p.loopOn;
    if (drag == Drag::loop)
    {
        a = juce::jmin (previewStart, previewEnd);
        b = juce::jmax (previewStart, previewEnd);
        on = true;
    }
    if (b > a)
    {
        const float x0 = sampleToX (a), x1 = sampleToX (b);
        g.setColour (on ? theme::accent.withAlpha (0.24f) : theme::accentSoft());
        g.fillRect (juce::Rectangle<float> (x0, 0.0f, x1 - x0, (float) rulerHeight - 1.0f));
        g.setColour (on ? theme::accentLine() : theme::accent.withAlpha (0.25f));
        g.fillRect (juce::Rectangle<float> (x0, 0.0f, 1.0f, (float) rulerHeight - 1.0f));
        g.fillRect (juce::Rectangle<float> (x1 - 1.0f, 0.0f, 1.0f, (float) rulerHeight - 1.0f));
    }

    // Compassos: número a cada 1, 2, 4... compassos para não encavalar; marcas dos tempos se couberem.
    const double beat = 60.0 / juce::jmax (1.0, p.bpm) * p.sampleRate;
    const int bpb = juce::jmax (1, p.beatsPerBar);
    const double bar = beat * bpb;
    const double barPx = bar / samplesPerPixel;
    int step = 1;
    while (barPx * step < 44.0 && step < (1 << 20))
        step *= 2;

    g.setFont (theme::mono (10.5f));
    const auto firstBar = (std::int64_t) std::floor ((double) viewStart / bar);
    for (auto n = firstBar;; ++n)
    {
        const float x = sampleToX ((tl::SamplePos) std::llround ((double) n * bar));
        if (x > (float) r.getRight())
            break;
        if (n % step == 0)
        {
            g.setColour (theme::border2);
            g.fillRect (juce::Rectangle<float> (x, 0.0f, 1.0f, (float) rulerHeight - 1.0f));
            g.setColour (theme::dim);
            g.drawText (juce::String (n + 1), juce::Rectangle<float> (x + 4.0f, 0.0f, 60.0f, (float) rulerHeight - 1.0f),
                        juce::Justification::centredLeft, false);
        }
        else if (barPx >= 6.0)
        {
            g.setColour (theme::border);
            g.fillRect (juce::Rectangle<float> (x, (float) rulerHeight - 9.0f, 1.0f, 8.0f));
        }
        if (beat / samplesPerPixel >= 10.0)
            for (int k = 1; k < bpb; ++k)
            {
                const float bx = x + (float) (k * beat / samplesPerPixel);
                g.setColour (theme::border);
                g.fillRect (juce::Rectangle<float> (bx, (float) rulerHeight - 5.0f, 1.0f, 4.0f));
            }
    }
}

void TimelineView::paintLanes (juce::Graphics& g)
{
    const auto lane = laneArea();
    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (lane);

    if (audioDir == juce::File() || headers.empty())
    {
        g.setColour (theme::muted);
        g.setFont (theme::font (13.0f));
        g.drawFittedText (audioDir == juce::File()
                              ? juce::String (L"Nenhum projeto aberto. Crie uma faixa em Faixa (com um instrumento da tela Instrumentos), importe áudio ou use Projeto › Novo.")
                              : juce::String (L"Projeto sem faixas: crie uma em Faixa (com um instrumento da tela Instrumentos) ou importe áudio."),
                          lane.reduced (24), juce::Justification::centred, 2);
        return;
    }

    const auto& p = editor.project();

    // Linhas das faixas e grade dos compassos (bem fraca).
    g.setColour (theme::border);
    for (int i = 0; i < (int) p.tracks.size(); ++i)
        g.fillRect (lane.getX(), rowTop (i) + rowHeight - 1, lane.getWidth(), 1);

    const double bar = 60.0 / juce::jmax (1.0, p.bpm) * p.sampleRate * juce::jmax (1, p.beatsPerBar);
    if (bar / samplesPerPixel >= 12.0)
    {
        const int bottom = juce::jmin (lane.getBottom(), rowTop ((int) p.tracks.size()));
        g.setColour (theme::border.withAlpha (0.45f));
        for (auto n = (std::int64_t) std::floor ((double) viewStart / bar);; ++n)
        {
            const float x = sampleToX ((tl::SamplePos) std::llround ((double) n * bar));
            if (x > (float) lane.getRight())
                break;
            g.fillRect (juce::Rectangle<float> (x, (float) lane.getY(), 1.0f, (float) (bottom - lane.getY())));
        }
    }

    if (p.loopOn && p.loopEnd > p.loopStart && drag != Drag::loop)
    {
        const float x0 = sampleToX (p.loopStart), x1 = sampleToX (p.loopEnd);
        g.setColour (theme::accent.withAlpha (0.05f));
        g.fillRect (juce::Rectangle<float> (x0, (float) lane.getY(), x1 - x0, (float) lane.getHeight()));
    }

    const bool dragging = drag == Drag::move || drag == Drag::trimStart || drag == Drag::trimEnd || drag == Drag::fadeIn || drag == Drag::fadeOut;
    const auto isDragged = [&] (const juce::String& id) { return dragging && (drag == Drag::move ? isSelected (id) : id == dragClipId); };
    for (int i = 0; i < (int) p.tracks.size(); ++i)
    {
        const int top = rowTop (i);
        if (top > lane.getBottom() || top + rowHeight < lane.getY())
            continue;
        const auto& t = p.tracks[(size_t) i];
        for (const auto& c : t.clips)
        {
            if (isDragged (c.id))
                continue;
            const auto r = clipBounds (c, i);
            if (r.getRight() < (float) lane.getX() || r.getX() > (float) lane.getRight())
                continue;
            paintClip (g, c, colourOf (tl::trackInstrument (p, t)), r, isSelected (c.id));
        }
    }

    // Clipes arrastados (a seleção toda) ou o que está sendo aparado, já na posição nova.
    if (drag == Drag::move)
    {
        const auto delta = previewStart - dragOriginal.start;
        const int down = dragToTrack - dragFromTrack;
        for (int i = 0; i < (int) p.tracks.size(); ++i)
            for (auto c : p.tracks[(size_t) i].clips)
                if (isSelected (c.id) && juce::isPositiveAndBelow (i + down, (int) p.tracks.size()))
                {
                    c.start += delta;
                    paintClip (g, c, colourOf (tl::trackInstrument (p, p.tracks[(size_t) (i + down)])), clipBounds (c, i + down), true);
                }
    }
    else if (dragging)
    {
        auto c = dragOriginal;
        if (drag == Drag::trimStart)
        {
            c.offset = dragOriginal.offset + (previewStart - dragOriginal.start);
            c.start = previewStart;
            c.length = dragOriginal.start + dragOriginal.length - previewStart;
        }
        else if (drag == Drag::trimEnd)
            c.length = previewEnd - dragOriginal.start;
        else if (drag == Drag::fadeIn)
            c.fadeIn = previewStart - dragOriginal.start;
        else
            c.fadeOut = dragOriginal.start + dragOriginal.length - previewEnd;
        paintClip (g, c, colourOf (tl::trackInstrument (p, p.tracks[(size_t) dragFromTrack])), clipBounds (c, dragFromTrack), true);
    }

    if (drag == Drag::marquee)
    {
        g.setColour (theme::accent.withAlpha (0.12f));
        g.fillRect (marqueeArea());
        g.setColour (theme::accentLine());
        g.drawRect (marqueeArea(), 1);
    }
}

void TimelineView::paintClip (juce::Graphics& g, const tl::Clip& c, juce::Colour trackColour, juce::Rectangle<float> r,
                              bool selected)
{
    const auto colour = c.missing ? theme::danger : trackColour;
    g.setColour (colour.withAlpha (c.missing ? 0.06f : 0.12f));
    g.fillRoundedRectangle (r, 6.0f);
    g.setColour (selected ? theme::text : colour.withAlpha (c.missing ? 0.55f : 1.0f));
    g.drawRoundedRectangle (r.reduced (selected ? 1.0f : 0.5f), 6.0f, selected ? 2.0f : 1.0f);

    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (r.reduced (1.0f).toNearestInt());

    // Nome grudado na borda esquerda visível.
    const float textX = juce::jmax (r.getX(), (float) headerWidth) + 6.0f;
    const auto label = juce::Rectangle<float> (textX, r.getY() + 2.0f, juce::jmax (0.0f, r.getRight() - textX - 4.0f),
                                               (float) labelHeight - 2.0f);
    g.setFont (theme::font (10.5f, theme::Weight::medium));
    g.setColour (c.missing ? theme::danger.brighter (0.3f) : colour.brighter (0.15f));
    auto title = clipDisplayName (c);
    if (std::abs (c.gainDb) >= 0.05f)
        title << L"  " << (c.gainDb > 0 ? "+" : "") << juce::String (c.gainDb, 1).replaceCharacter ('.', ',') << " dB";
    g.drawText (title, label, juce::Justification::centredLeft, true);

    const auto wave = r.withTrimmedTop ((float) labelHeight).reduced (4.0f, 4.0f);
    if (c.missing)
    {
        // Riscado, com o aviso no meio (toca silêncio). O risco vem por último: aparece até em clipe estreito.
        const auto strike = [&]
        {
            g.setColour (theme::danger.withAlpha (0.45f));
            g.drawLine (r.getX() + 4.0f, wave.getCentreY(), r.getRight() - 4.0f, wave.getCentreY(), 1.0f);
        };
        const auto text = juce::String (L"arquivo ausente");
        g.setFont (theme::font (11.0f, theme::Weight::medium));
        const float tw = juce::GlyphArrangement::getStringWidth (g.getCurrentFont(), text) + 12.0f;
        if (tw > wave.getWidth())
        {
            // Clipe estreito: o aviso cortado com reticências, sem a caixa.
            g.setColour (theme::danger.brighter (0.3f));
            g.drawText (text, wave.withSizeKeepingCentre (wave.getWidth(), 16.0f), juce::Justification::centredLeft, true);
            strike();
            return;
        }
        strike();
        const auto box = juce::Rectangle<float> (tw, 18.0f).withCentre (wave.getCentre());
        g.setColour (theme::bg);
        g.fillRoundedRectangle (box, 4.0f);
        g.setColour (theme::danger.brighter (0.3f));
        g.drawText (text, box, juce::Justification::centred, true);
        return;
    }
    if (c.isMidi())
    {
        paintNotes (g, c, colour, wave);
        return;
    }
    paintWaveform (g, c, colour, wave);

    // Fades: a rampa e, no clipe selecionado, a alça que arrasta (canto de cima).
    const auto envelope = tl::envelopeOf (c);
    const auto ramp = [&] (tl::SamplePos fade, bool out)
    {
        if (fade <= 0)
            return;
        const float w = (float) ((double) fade / samplesPerPixel), corner = out ? r.getRight() : r.getX(), inner = out ? corner - w : corner + w;
        juce::Path shade;
        shade.addTriangle (corner, r.getY(), inner, r.getY(), corner, r.getBottom());
        g.setColour (theme::bg.withAlpha (0.45f));
        g.fillPath (shade);
        g.setColour (theme::text.withAlpha (0.6f));
        g.drawLine (corner, r.getBottom(), inner, r.getY(), 1.0f);
    };
    ramp (envelope.fadeIn, false);
    ramp (envelope.fadeOut, true);
    if (selected && r.getWidth() >= 60.0f)
        for (const bool out : { false, true })
        {
            g.setColour (theme::text);
            g.fillEllipse (juce::Rectangle<float> (8.0f, 8.0f).withCentre ({ fadeHandleX (c, r, out), r.getY() + 7.0f }));
        }
}

float TimelineView::fadeHandleX (const tl::Clip& c, juce::Rectangle<float> r, bool fadeOut) const
{
    // Nunca em cima da borda, que apara o clipe.
    const float w = juce::jmax (14.0f, (float) ((double) (fadeOut ? c.fadeOut : c.fadeIn) / samplesPerPixel));
    return fadeOut ? juce::jmax (r.getX() + 14.0f, r.getRight() - w) : juce::jmin (r.getRight() - 14.0f, r.getX() + w);
}

void TimelineView::paintNotes (juce::Graphics& g, const tl::Clip& c, juce::Colour colour, juce::Rectangle<float> area)
{
    if (area.getHeight() < 4.0f || c.notes->notes.empty())
        return;
    int low = 127, high = 0;
    for (const auto& n : c.notes->notes)
    {
        low = juce::jmin (low, (int) n.note);
        high = juce::jmax (high, (int) n.note);
    }
    const float span = (float) juce::jmax (12, high - low + 1), step = area.getHeight() / span;
    const float top = area.getCentreY() - step * 0.5f * (float) (high - low + 1);
    const auto lane = laneArea();
    for (const auto& n : c.notes->notes)
    {
        if (n.start < c.offset || n.start >= c.offset + c.length)
            continue;
        const float x = sampleToX (c.start + n.start - c.offset);
        const float right = juce::jmin (area.getRight(), sampleToX (c.start + n.start + n.length - c.offset));
        if (right < (float) lane.getX() || x > (float) lane.getRight())
            continue;
        g.setColour (colour.withAlpha (0.4f + 0.6f * (float) n.velocity / 127.0f));
        g.fillRect (juce::Rectangle<float> (x, top + step * (float) (high - n.note), juce::jmax (2.0f, right - x), juce::jmax (1.5f, step - 0.5f)));
    }
}

void TimelineView::paintWaveform (juce::Graphics& g, const tl::Clip& c, juce::Colour colour, juce::Rectangle<float> area)
{
    if (audioDir == juce::File() || area.getHeight() < 4.0f)
        return;
    const auto* pk = peaks.get (audioDir.getChildFile (c.file));
    g.setColour (colour.withAlpha (0.85f));
    const auto envelope = tl::envelopeOf (c);
    const float cy = area.getCentreY(), half = area.getHeight() * 0.5f;
    if (pk == nullptr || pk->max.empty())
    {
        g.fillRect (juce::Rectangle<float> (area.getX(), cy, area.getWidth(), 1.0f));   // calculando: linha do zero
        return;
    }

    const auto lane = laneArea();
    const int x0 = juce::jmax ((int) std::floor (area.getX()), lane.getX());
    const int x1 = juce::jmin ((int) std::ceil (area.getRight()), lane.getRight());
    const auto count = (std::int64_t) pk->max.size();
    for (int x = x0; x < x1; ++x)
    {
        const auto s0 = xToSample ((float) x) - c.start + c.offset;
        const auto s1 = xToSample ((float) (x + 1)) - c.start + c.offset;
        auto i0 = juce::jlimit<std::int64_t> (0, count - 1, s0 / tl::samplesPerPeak);
        auto i1 = juce::jlimit<std::int64_t> (i0 + 1, count, s1 / tl::samplesPerPeak + 1);
        if (s0 >= c.offset + c.length || s1 <= c.offset)
            continue;
        float lo = 0.0f, hi = 0.0f;
        for (auto i = i0; i < i1; ++i)
        {
            lo = juce::jmin (lo, pk->min[(size_t) i]);
            hi = juce::jmax (hi, pk->max[(size_t) i]);
        }
        const float gain = envelope.at (juce::jlimit<tl::SamplePos> (0, c.length - 1, (s0 + s1) / 2 - c.offset), c.length);
        const float top = cy - juce::jlimit (0.0f, 1.0f, hi * gain) * half;
        const float bottom = cy - juce::jlimit (-1.0f, 0.0f, lo * gain) * half;
        g.fillRect (juce::Rectangle<float> ((float) x, top, 1.0f, juce::jmax (1.0f, bottom - top)));
    }
}

void TimelineView::paintPlayhead (juce::Graphics& g)
{
    if (audioDir == juce::File())
        return;
    const float x = sampleToX (lastPlayhead < 0 ? 0 : lastPlayhead);
    if (x < (float) headerWidth - 1.0f || x > (float) getWidth())
        return;

    juce::Graphics::ScopedSaveState save (g);
    g.reduceClipRegion (headerWidth, 0, getWidth() - headerWidth, getHeight());
    g.setColour (theme::accent.withAlpha (0.18f));
    g.fillRect (juce::Rectangle<float> (x - 4.0f, (float) rulerHeight, 8.0f, (float) (getHeight() - rulerHeight)));
    g.setColour (theme::accent);
    g.fillRect (juce::Rectangle<float> (x - 1.0f, (float) rulerHeight - 6.0f, 2.0f, (float) (getHeight() - rulerHeight + 6)));
    juce::Path tri;
    tri.addTriangle (x - 5.0f, (float) rulerHeight - 9.0f, x + 5.0f, (float) rulerHeight - 9.0f, x, (float) rulerHeight - 2.0f);
    g.fillPath (tri);
}

} // namespace bb
