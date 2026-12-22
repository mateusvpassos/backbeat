#include "ui/TimelineView.h"

#include "ui/Icons.h"
#include "ui/LevelMeter.h"
#include "ui/PanControl.h"
#include "timeline/ClipEnvelope.h"
#include "ui/Theme.h"
#include "ui/TimelineScroll.h"

#include <cmath>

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
    selectedClipId = {};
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
    if (selectedClipId.isNotEmpty() && tl::findClip (p, selectedClipId) == nullptr)
        selectedClipId = {};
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
        selectedClipId = {};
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
        return false;
    }

    if (selectedClipId.isEmpty() || mods.isCommandDown() || mods.isAltDown())
        return false;

    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
    {
        const auto id = selectedClipId;
        if (editor.apply (L"Apagar clipe", [&] (tl::Project& p) { return tl::deleteClip (p, id); }))
            selectedClipId = {};
        return true;
    }

    if (! fKey && juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) code) == 's')
    {
        const auto id = selectedClipId;
        const auto at = getPlayhead ? getPlayhead() : 0;
        if (! editor.apply (L"Dividir clipe", [&] (tl::Project& p) { return tl::splitClip (p, id, at); }) && onStatus)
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

    const bool dragging = drag == Drag::move || drag == Drag::trimStart || drag == Drag::trimEnd;
    for (int i = 0; i < (int) p.tracks.size(); ++i)
    {
        const int top = rowTop (i);
        if (top > lane.getBottom() || top + rowHeight < lane.getY())
            continue;
        const auto& t = p.tracks[(size_t) i];
        for (const auto& c : t.clips)
        {
            if (dragging && c.id == dragClipId)
                continue;
            const auto r = clipBounds (c, i);
            if (r.getRight() < (float) lane.getX() || r.getX() > (float) lane.getRight())
                continue;
            paintClip (g, c, colourOf (tl::trackInstrument (p, t)), r, c.id == selectedClipId);
        }
    }

    // Clipe sendo arrastado ou aparado, já na posição nova.
    if (dragging && juce::isPositiveAndBelow (dragToTrack, (int) p.tracks.size()))
    {
        auto c = dragOriginal;
        if (drag == Drag::move)
        {
            c.start = previewStart;
        }
        else if (drag == Drag::trimStart)
        {
            c.offset = dragOriginal.offset + (previewStart - dragOriginal.start);
            c.start = previewStart;
            c.length = dragOriginal.start + dragOriginal.length - previewStart;
        }
        else
        {
            c.length = previewEnd - dragOriginal.start;
        }
        paintClip (g, c, colourOf (tl::trackInstrument (p, p.tracks[(size_t) dragToTrack])), clipBounds (c, dragToTrack), true);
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
    paintWaveform (g, c, colour, wave);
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
