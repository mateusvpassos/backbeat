#include "ui/NoteEditor.h"

#include "ui/Theme.h"
#include "ui/WindowChrome.h"

#include <juce_audio_basics/juce_audio_basics.h>

#include <algorithm>
#include <cmath>

namespace bb
{

namespace
{
    struct GridChoice { const wchar_t* name; double division; };
    constexpr GridChoice gridChoices[] = { { L"1/4", 1.0 }, { L"1/8", 2.0 }, { L"1/8 tercina", 3.0 }, { L"1/16", 4.0 },
                                           { L"1/16 tercina", 6.0 }, { L"1/32", 8.0 }, { L"Livre", 0.0 } };
    bool isBlackKey (int note) { return juce::MidiMessage::isMidiNoteBlack (note); }
}

NoteEditor::NoteEditor (tl::ProjectEditor& e, const juce::String& id, std::vector<std::pair<int, juce::String>> drumPieces)
    : editor (e), clipId (id), pieces (std::move (drumPieces)), drums (! pieces.empty())
{
    setWantsKeyboardFocus (true);
    setOpaque (true);

    theme::lbl (gridLabel, L"Grade");
    for (int i = 0; i < (int) std::size (gridChoices); ++i)
        gridCombo.addItem (gridChoices[i].name, i + 1);
    gridCombo.setSelectedId (4, juce::dontSendNotification);
    gridCombo.setTooltip (L"Encaixe ao criar e mover notas, e a grade do Quantizar (Alt solta)");
    gridCombo.onChange = [this]
    {
        quantizeButton.setEnabled (division() > 0.0);
        softButton.setEnabled (division() > 0.0);
        repaint();
    };
    quantizeButton.getProperties().set ("variant", "primary");
    quantizeButton.setTooltip (L"Leva as notas selecionadas (ou todas) para a grade");
    quantizeButton.onClick = [this] { quantize (1.0f); };
    softButton.setTooltip (L"Anda metade do caminho até a grade: aperta o ritmo sem ficar robótico");
    softButton.onClick = [this] { quantize (0.5f); };
    theme::caption (info, {});
    info.setJustificationType (juce::Justification::centredRight);
    for (auto* c : std::initializer_list<juce::Component*> { &gridLabel, &gridCombo, &quantizeButton, &softButton, &info })
    {
        c->setWantsKeyboardFocus (false);
        addAndMakeVisible (c);
    }

    editor.addChangeListener (this);
    reload();
    setSize (1100, 620);
    startTimerHz (30);
}

NoteEditor::~NoteEditor()
{
    stopAudition();
    editor.removeChangeListener (this);
}

// ---------------------------------------------------------------------------
// Modelo
// ---------------------------------------------------------------------------

void NoteEditor::changeListenerCallback (juce::ChangeBroadcaster*)
{
    if (drag == Drag::none || drag == Drag::key)
        reload();
}

void NoteEditor::reload()
{
    const auto* c = clip();
    if (c == nullptr || ! c->isMidi())
    {
        gone = true;
        notes = {};
        picked.clear();
        repaint();
        if (onClipGone)
            onClipGone();
        return;
    }
    // A seleção segue as notas (a ordem muda ao salvar).
    std::vector<tl::MidiNote> chosen;
    for (int i = 0; i < (int) notes.notes.size(); ++i)
        if (isPicked (i))
            chosen.push_back (notes.notes[(size_t) i]);
    notes = *c->notes;
    shift = c->start - c->offset;
    clipFrom = c->start;
    clipTo = c->start + c->length;
    picked.assign (notes.notes.size(), false);
    for (size_t i = 0; i < notes.notes.size(); ++i)
        picked[i] = std::find (chosen.begin(), chosen.end(), notes.notes[i]) != chosen.end();
    rebuildRows();
    updateInfo();
    repaint();
}

void NoteEditor::rebuildRows()
{
    rows.clear();
    if (! drums)
    {
        for (int n = 127; n >= 0; --n)
            rows.push_back (n);
        return;
    }
    for (const auto& [note, name] : pieces)
        rows.push_back (note);
    for (const auto& n : notes.notes)   // nota fora do kit também aparece
        rows.push_back (n.note);
    std::sort (rows.begin(), rows.end(), std::greater<>());
    rows.erase (std::unique (rows.begin(), rows.end()), rows.end());
}

void NoteEditor::commit (const juce::String& action)
{
    editor.apply (action, [&] (tl::Project& p) { return tl::setClipNotes (p, clipId, notes); });
    reload();
}

void NoteEditor::quantize (float strength)
{
    std::vector<int> only;
    for (int i = 0; i < (int) notes.notes.size(); ++i)
        if (isPicked (i))
            only.push_back (i);
    editor.apply (L"Quantizar", [&] (tl::Project& p) { return tl::quantizeClip (p, clipId, division(), strength, only); });
    if (! only.empty())
        picked.assign (picked.size(), false);
    reload();
}

void NoteEditor::duplicateSelected()
{
    tl::SamplePos from = tl::midiClipMaxLength, to = 0;
    for (int i = 0; i < (int) notes.notes.size(); ++i)
        if (isPicked (i))
        {
            from = juce::jmin (from, notes.notes[(size_t) i].start);
            to = juce::jmax (to, notes.notes[(size_t) i].start + notes.notes[(size_t) i].length);
        }
    if (to <= from)
        return;
    const double step = (double) gridStep();
    const auto span = (tl::SamplePos) std::llround (std::ceil ((double) (to - from) / step - 0.02) * step);
    const auto n = (int) notes.notes.size();
    for (int i = 0; i < n; ++i)
        if (isPicked (i))
        {
            auto copy = notes.notes[(size_t) i];
            copy.start += span;
            picked[(size_t) i] = false;
            if (copy.start + shift >= clipTo)
                continue;
            notes.notes.push_back (copy);
            picked.push_back (true);
        }
    commit (L"Duplicar notas");
}

void NoteEditor::deleteSelected()
{
    std::vector<tl::MidiNote> kept;
    for (int i = 0; i < (int) notes.notes.size(); ++i)
        if (! isPicked (i))
            kept.push_back (notes.notes[(size_t) i]);
    notes.notes = std::move (kept);
    picked.assign (notes.notes.size(), false);
    commit (L"Apagar notas");
}

void NoteEditor::nudge (int rowsUp, int gridSteps)
{
    for (int i = 0; i < (int) notes.notes.size(); ++i)
    {
        if (! isPicked (i))
            continue;
        auto& n = notes.notes[(size_t) i];
        n.note = (std::uint8_t) rows[(size_t) juce::jlimit (0, (int) rows.size() - 1, rowOf (n.note) - rowsUp)];
        n.start = juce::jlimit (clipFrom - shift, clipTo - shift - 1, n.start + gridSteps * gridStep());
    }
    commit (L"Mover notas");
}

void NoteEditor::pickOnly (int i)
{
    picked.assign (notes.notes.size(), false);
    if (juce::isPositiveAndBelow (i, (int) picked.size()))
        picked[(size_t) i] = true;
    updateInfo();
}

bool NoteEditor::anyPicked() const { return std::find (picked.begin(), picked.end(), true) != picked.end(); }

void NoteEditor::audition (int note, int velocity)
{
    if (note == soundingNote)
        return;
    stopAudition();
    soundingNote = note;
    if (onAudition && note >= 0)
        onAudition (note, velocity, true);
}

void NoteEditor::stopAudition()
{
    if (soundingNote >= 0 && onAudition)
        onAudition (soundingNote, 0, false);
    soundingNote = -1;
}

void NoteEditor::updateInfo()
{
    const auto chosen = (int) std::count (picked.begin(), picked.end(), true);
    juce::String text;
    if (gone)
        text = L"O clipe foi apagado.";
    else if (chosen == 1)
    {
        const auto& n = notes.notes[(size_t) std::distance (picked.begin(), std::find (picked.begin(), picked.end(), true))];
        text = rowName (n.note) + L" · força " + juce::String ((int) n.velocity);
    }
    else if (chosen > 1)
        text = juce::String (chosen) + L" notas selecionadas";
    else
        text = L"Arraste no vazio para criar · Ctrl+arrastar seleciona · botão direito apaga";
    info.setText (text, juce::dontSendNotification);
}

// ---------------------------------------------------------------------------
// Geometria
// ---------------------------------------------------------------------------

double NoteEditor::division() const { return gridChoices[juce::jlimit (0, (int) std::size (gridChoices) - 1, gridCombo.getSelectedId() - 1)].division; }

tl::SamplePos NoteEditor::gridStep() const
{
    const auto& p = editor.project();
    const double d = division() > 0.0 ? division() : 4.0;
    return juce::jmax<tl::SamplePos> (1, (tl::SamplePos) std::llround (p.sampleRate * 60.0 / juce::jmax (1.0, p.bpm) / d));
}

tl::SamplePos NoteEditor::snapNear (tl::SamplePos pos) const
{
    const auto& p = editor.project();
    return tl::snapToGrid (pos, division(), p.bpm, p.sampleRate);
}

tl::SamplePos NoteEditor::snapDown (tl::SamplePos pos) const
{
    if (division() <= 0.0)
        return pos;
    const auto near = snapNear (pos);
    return near > pos ? snapNear (pos - gridStep() / 2) : near;
}

juce::Rectangle<int> NoteEditor::grid() const
{
    return getLocalBounds().withTrimmedTop (toolbarHeight + rulerHeight).withTrimmedBottom (laneHeight).withTrimmedLeft (keysWidth());
}

juce::Rectangle<int> NoteEditor::velocityLane() const
{
    return getLocalBounds().removeFromBottom (laneHeight).withTrimmedLeft (keysWidth());
}

float NoteEditor::xOf (tl::SamplePos pos) const { return (float) (keysWidth() + ((double) pos - viewStart) / samplesPerPixel); }
tl::SamplePos NoteEditor::posAt (float x) const { return (tl::SamplePos) std::llround (viewStart + ((double) x - keysWidth()) * samplesPerPixel); }
float NoteEditor::yOf (int row) const { return (float) (grid().getY() + row * rowHeight - scrollY); }

int NoteEditor::rowOf (int note) const
{
    const auto it = std::lower_bound (rows.begin(), rows.end(), note, std::greater<>());
    return it != rows.end() && *it == note ? (int) (it - rows.begin()) : -1;
}

int NoteEditor::noteAt (float y) const
{
    const int row = (int) std::floor ((y - (float) grid().getY() + (float) scrollY) / rowHeight);
    return juce::isPositiveAndBelow (row, (int) rows.size()) ? rows[(size_t) row] : -1;
}

juce::Rectangle<float> NoteEditor::boundsOf (const tl::MidiNote& n) const
{
    const float x = xOf (n.start + shift);
    return { x, yOf (rowOf (n.note)) + 1.0f, juce::jmax (4.0f, xOf (n.start + n.length + shift) - x), (float) rowHeight - 2.0f };
}

NoteEditor::Hit NoteEditor::hitNote (juce::Point<float> pos, int& index) const
{
    for (int i = (int) notes.notes.size(); --i >= 0;)
    {
        const auto r = boundsOf (notes.notes[(size_t) i]);
        if (! r.expanded (1.0f, 1.0f).contains (pos))
            continue;
        index = i;
        return r.getWidth() >= 12.0f && pos.x > r.getRight() - 5.0f ? Hit::end : Hit::body;
    }
    index = -1;
    return Hit::none;
}

juce::String NoteEditor::rowName (int note) const
{
    for (const auto& [n, name] : pieces)
        if (n == note)
            return name;
    return drums ? L"nota " + juce::String (note) : juce::MidiMessage::getMidiNoteName (note, true, true, 3);
}

void NoteEditor::fitView()
{
    const auto area = grid();
    samplesPerPixel = juce::jmax (1.0, (double) (clipTo - clipFrom) * 1.04 / juce::jmax (1, area.getWidth()));
    // Take comprido: abre perto, no começo.
    const auto& p = editor.project();
    samplesPerPixel = juce::jmin (samplesPerPixel, p.sampleRate * 60.0 / juce::jmax (1.0, p.bpm) / 24.0);
    viewStart = (double) clipFrom - 8.0 * samplesPerPixel;
    int top = (int) rows.size(), bottom = 0;
    for (const auto& n : notes.notes)
    {
        top = juce::jmin (top, rowOf (n.note));
        bottom = juce::jmax (bottom, rowOf (n.note));
    }
    const int middle = notes.notes.empty() ? (drums ? 0 : rowOf (60)) : (top + bottom) / 2;
    scrollY = middle * rowHeight - area.getHeight() / 2;
    clampView();
}

void NoteEditor::clampView()
{
    scrollY = juce::jlimit (0, juce::jmax (0, (int) rows.size() * rowHeight - grid().getHeight()), scrollY);
    const double margin = 60.0 * samplesPerPixel;
    viewStart = juce::jlimit ((double) clipFrom - margin, juce::jmax ((double) clipFrom - margin, (double) clipTo - margin), viewStart);
}

void NoteEditor::resized()
{
    auto bar = getLocalBounds().removeFromTop (toolbarHeight).reduced (12, 9);
    gridLabel.setBounds (bar.removeFromLeft (52));
    gridCombo.setBounds (bar.removeFromLeft (130));
    bar.removeFromLeft (10);
    quantizeButton.setBounds (bar.removeFromLeft (100));
    bar.removeFromLeft (8);
    softButton.setBounds (bar.removeFromLeft (126));
    bar.removeFromLeft (12);
    info.setBounds (bar);
    if (! fitted && getWidth() > 0)
    {
        fitted = true;
        fitView();
    }
    clampView();
}

void NoteEditor::timerCallback()
{
    const auto now = getPlayhead ? getPlayhead() : 0;
    if (now == lastPlayhead)
        return;
    // Tocando, a vista vira a página.
    if (lastPlayhead >= 0 && drag == Drag::none && now >= clipFrom && now < clipTo)
    {
        const float x = xOf (now);
        if (x > (float) getWidth() - 20.0f || x < (float) keysWidth())
        {
            viewStart = (double) now - 30.0 * samplesPerPixel;
            clampView();
        }
    }
    lastPlayhead = now;
    repaint();
}

// ---------------------------------------------------------------------------
// Pintura
// ---------------------------------------------------------------------------

void NoteEditor::paint (juce::Graphics& g)
{
    g.fillAll (theme::bg);
    const auto area = grid(), lane = velocityLane();
    const auto& p = editor.project();
    const auto colour = theme::trackDrums;

    // Linhas.
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (area);
        for (int row = 0; row < (int) rows.size(); ++row)
        {
            const float y = yOf (row);
            if (y > (float) area.getBottom() || y + rowHeight < (float) area.getY())
                continue;
            const bool dark = drums ? row % 2 == 1 : isBlackKey (rows[(size_t) row]);
            g.setColour (dark ? theme::bg : theme::panel);
            g.fillRect (juce::Rectangle<float> ((float) area.getX(), y, (float) area.getWidth(), (float) rowHeight));
            if (! drums && rows[(size_t) row] % 12 == 0)
            {
                g.setColour (theme::border2);
                g.fillRect (juce::Rectangle<float> ((float) area.getX(), y + rowHeight - 1.0f, (float) area.getWidth(), 1.0f));
            }
        }
    }

    // Grade: passo, tempo e compasso (o passo some quando fica apertado).
    const double beat = p.sampleRate * 60.0 / juce::jmax (1.0, p.bpm);
    const double step = division() > 0.0 ? beat / division() : beat;
    const auto ruler = juce::Rectangle<int> (area.getX(), toolbarHeight, area.getWidth(), rulerHeight);
    g.setColour (theme::panel);
    g.fillRect (0, 0, getWidth(), toolbarHeight + rulerHeight);
    g.fillRect (0, lane.getY(), getWidth(), lane.getHeight());
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (area.getX(), ruler.getY(), area.getWidth(), getHeight() - ruler.getY());
        const auto lines = [&] (double size, juce::Colour c)
        {
            if (size / samplesPerPixel < 6.0)
                return;
            g.setColour (c);
            for (auto n = (std::int64_t) std::floor (viewStart / size);; ++n)
            {
                const float x = xOf ((tl::SamplePos) std::llround ((double) n * size));
                if (x > (float) getWidth())
                    break;
                g.fillRect (juce::Rectangle<float> (x, (float) area.getY(), 1.0f, (float) (getHeight() - area.getY())));
            }
        };
        lines (step, theme::border.withAlpha (0.7f));
        lines (beat, theme::border2.withAlpha (0.8f));
        lines (beat * juce::jmax (1, p.beatsPerBar), theme::dim.withAlpha (0.8f));

        g.setFont (theme::font (11.0f, theme::Weight::medium));
        g.setColour (theme::muted);
        const double bar = beat * juce::jmax (1, p.beatsPerBar);
        const int every = juce::jmax (1, (int) std::ceil (34.0 * samplesPerPixel / bar));
        for (auto n = (std::int64_t) std::floor (viewStart / bar);; ++n)
        {
            const float x = xOf ((tl::SamplePos) std::llround ((double) n * bar));
            if (x > (float) getWidth())
                break;
            if (n >= 0 && n % every == 0)
                g.drawText (juce::String (n + 1), juce::Rectangle<float> (x + 4.0f, (float) ruler.getY(), 60.0f, (float) rulerHeight), juce::Justification::centredLeft);
        }

        // Fora do clipe: escurecido (não toca).
        g.setColour (theme::bg.withAlpha (0.65f));
        const float x0 = xOf (clipFrom), x1 = xOf (clipTo);
        const auto below = juce::Rectangle<int> (area.getX(), area.getY(), area.getWidth(), getHeight() - area.getY()).toFloat();
        if (x0 > below.getX())
            g.fillRect (below.withRight (x0));
        if (x1 < below.getRight())
            g.fillRect (below.withLeft (juce::jmax (below.getX(), x1)));
    }

    // Notas e forças.
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (area);
        for (int i = 0; i < (int) notes.notes.size(); ++i)
        {
            const auto& n = notes.notes[(size_t) i];
            const auto r = boundsOf (n);
            if (r.getRight() < (float) area.getX() || r.getX() > (float) area.getRight() || rowOf (n.note) < 0)
                continue;
            const bool audible = n.start + shift >= clipFrom && n.start + shift < clipTo;
            const auto base = isPicked (i) ? theme::accentText : colour;
            g.setColour (base.withAlpha (audible ? 0.35f + 0.65f * (float) n.velocity / 127.0f : 0.15f));
            g.fillRoundedRectangle (r, 3.0f);
            g.setColour (isPicked (i) ? theme::text : base.withAlpha (audible ? 0.9f : 0.3f));
            g.drawRoundedRectangle (r.reduced (0.5f), 3.0f, 1.0f);
        }
        if (drag == Drag::marquee)
        {
            const auto m = juce::Rectangle<float> (dragStart, dragNow);
            g.setColour (theme::accent.withAlpha (0.12f));
            g.fillRect (m);
            g.setColour (theme::accentLine());
            g.drawRect (m, 1.0f);
        }
    }
    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (lane);
        const float base = (float) lane.getBottom() - 6.0f, height = (float) lane.getHeight() - 16.0f;
        for (int i = 0; i < (int) notes.notes.size(); ++i)
        {
            const auto& n = notes.notes[(size_t) i];
            const float x = xOf (n.start + shift), y = base - height * (float) n.velocity / 127.0f;
            if (x < (float) lane.getX() - 4.0f || x > (float) lane.getRight() + 4.0f)
                continue;
            g.setColour (isPicked (i) ? theme::accentText : colour);
            g.fillRect (juce::Rectangle<float> (x, y, 2.0f, base - y));
            g.fillEllipse (juce::Rectangle<float> (7.0f, 7.0f).withCentre ({ x + 1.0f, y }));
        }
    }

    // Teclas ou peças.
    {
        juce::Graphics::ScopedSaveState save (g);
        const auto keys = juce::Rectangle<int> (0, area.getY(), keysWidth(), area.getHeight());
        g.reduceClipRegion (keys);
        g.setColour (theme::panel2);
        g.fillRect (keys);
        for (int row = 0; row < (int) rows.size(); ++row)
        {
            const float y = yOf (row);
            if (y > (float) keys.getBottom() || y + rowHeight < (float) keys.getY())
                continue;
            const int note = rows[(size_t) row];
            const auto r = juce::Rectangle<float> (0.0f, y, (float) keysWidth(), (float) rowHeight);
            const bool sounding = note == soundingNote;
            if (drums)
            {
                g.setColour (sounding ? theme::accentSoft() : theme::panel2);
                g.fillRect (r);
                g.setColour (sounding ? theme::text : theme::muted);
                g.setFont (theme::font (11.0f));
                g.drawText (rowName (note), r.withTrimmedLeft (8.0f).withTrimmedRight (6.0f), juce::Justification::centredLeft, true);
            }
            else
            {
                g.setColour (sounding ? theme::accent : isBlackKey (note) ? theme::field : juce::Colour (0xffd6d9e4));
                g.fillRect (r.withTrimmedRight (isBlackKey (note) ? 22.0f : 0.0f).withTrimmedBottom (1.0f));
                if (note % 12 == 0)
                {
                    g.setColour (theme::bg);
                    g.setFont (theme::font (10.0f, theme::Weight::semibold));
                    g.drawText (rowName (note), r.withTrimmedRight (5.0f), juce::Justification::centredRight);
                }
            }
        }
    }
    g.setColour (theme::muted);
    g.setFont (theme::font (11.0f, theme::Weight::semibold));
    g.drawText (theme::upper (L"Força"), juce::Rectangle<int> (12, lane.getY(), keysWidth() - 16, lane.getHeight()), juce::Justification::centredLeft);

    g.setColour (theme::border2);
    g.fillRect (0, area.getY() - 1, getWidth(), 1);
    g.fillRect (0, lane.getY(), getWidth(), 1);
    g.fillRect (area.getX() - 1, ruler.getY(), 1, getHeight() - ruler.getY());

    const float x = xOf (getPlayhead ? getPlayhead() : 0);
    if (x >= (float) area.getX())
    {
        g.setColour (theme::accent);
        g.fillRect (juce::Rectangle<float> (x, (float) ruler.getY(), 1.5f, (float) (getHeight() - ruler.getY())));
    }
}

// ---------------------------------------------------------------------------
// Mouse e teclado
// ---------------------------------------------------------------------------

void NoteEditor::mouseMove (const juce::MouseEvent& e)
{
    int i = -1;
    const auto hit = grid().contains (e.getPosition()) ? hitNote (e.position, i) : Hit::none;
    setMouseCursor (hit == Hit::end ? juce::MouseCursor::LeftRightResizeCursor
                  : hit == Hit::body ? juce::MouseCursor::DraggingHandCursor : juce::MouseCursor::NormalCursor);
}

void NoteEditor::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    drag = Drag::none;
    dragStart = dragNow = e.position;
    if (gone)
        return;
    const auto area = grid();
    if (velocityLane().contains (e.getPosition()))
    {
        drag = Drag::velocity;
        mouseDrag (e);
        return;
    }
    if (e.x < area.getX() && area.withX (0).contains (0, e.y))
    {
        drag = Drag::key;
        audition (noteAt (e.position.y), 100);
        repaint();
        return;
    }
    if (! area.contains (e.getPosition()))
        return;

    int i = -1;
    const auto hit = hitNote (e.position, i);
    if (e.mods.isPopupMenu())
    {
        if (hit == Hit::none)
            return;
        if (! isPicked (i))
            pickOnly (i);
        deleteSelected();
        return;
    }
    if (hit != Hit::none)
    {
        if (e.mods.isCommandDown())
        {
            picked[(size_t) i] = ! picked[(size_t) i];
            updateInfo();
            repaint();
            return;
        }
        if (! isPicked (i))
            pickOnly (i);
        lastVelocity = notes.notes[(size_t) i].velocity;
        dragBase = notes;
        dragIndex = i;
        drag = hit == Hit::end ? Drag::stretch : Drag::move;
        if (drag == Drag::move)
            audition (notes.notes[(size_t) i].note, lastVelocity);
        repaint();
        return;
    }
    if (e.mods.isCommandDown() || e.mods.isShiftDown())
    {
        marqueeBase = picked;
        drag = Drag::marquee;
        return;
    }
    const auto raw = posAt (e.position.x);
    const int note = noteAt (e.position.y);
    if (note < 0 || raw < clipFrom || raw >= clipTo)
    {
        pickOnly (-1);
        repaint();
        return;
    }
    tl::MidiNote n;
    n.start = juce::jmax (clipFrom, e.mods.isAltDown() ? raw : snapDown (raw)) - shift;
    n.length = juce::jmin (gridStep(), clipTo - shift - n.start);
    n.note = (std::uint8_t) note;
    n.velocity = (std::uint8_t) lastVelocity;
    n.channel = notes.notes.empty() ? (std::uint8_t) (drums ? 9 : 0) : notes.notes.front().channel;
    notes.notes.push_back (n);
    pickOnly ((int) notes.notes.size() - 1);
    dragBase = notes;
    dragIndex = (int) notes.notes.size() - 1;
    drag = Drag::create;
    audition (note, lastVelocity);
    repaint();
}

void NoteEditor::mouseDrag (const juce::MouseEvent& e)
{
    dragNow = e.position;
    const bool free = e.mods.isAltDown() || division() <= 0.0;
    switch (drag)
    {
        case Drag::none: return;
        case Drag::key:
            audition (noteAt (e.position.y), 100);
            break;

        case Drag::create:
        case Drag::stretch:
        {
            if (drag == Drag::stretch && ! e.mouseWasDraggedSinceMouseDown())
                return;
            const auto& base = dragBase.notes[(size_t) dragIndex];
            auto end = posAt (e.position.x);
            if (! free)
                end = drag == Drag::create ? snapDown (end) + gridStep() : snapNear (end);
            const auto delta = juce::jmax (end, base.start + shift + (free ? 1 : gridStep() / 4)) - (base.start + base.length + shift);
            for (int i = 0; i < (int) notes.notes.size(); ++i)
                if (isPicked (i))
                    notes.notes[(size_t) i].length = juce::jmax<tl::SamplePos> (gridStep() / 8 + 1, dragBase.notes[(size_t) i].length + delta);
            break;
        }

        case Drag::move:
        {
            if (! e.mouseWasDraggedSinceMouseDown())
                return;
            const auto& base = dragBase.notes[(size_t) dragIndex];
            auto to = base.start + shift + posAt (e.position.x) - posAt (dragStart.x);
            if (! free)
                to = snapNear (to);
            auto delta = to - (base.start + shift);
            const int target = noteAt (juce::jlimit ((float) grid().getY(), (float) grid().getBottom() - 1.0f, e.position.y));
            int down = target >= 0 ? rowOf (target) - rowOf (base.note) : 0;
            for (int i = 0; i < (int) notes.notes.size(); ++i)   // o grupo para na borda do clipe e das notas
                if (isPicked (i))
                {
                    const auto& n = dragBase.notes[(size_t) i];
                    delta = juce::jlimit (juce::jmin<tl::SamplePos> (0, clipFrom - shift - n.start), juce::jmax<tl::SamplePos> (0, clipTo - shift - 1 - n.start), delta);
                    down = juce::jlimit (-rowOf (n.note), (int) rows.size() - 1 - rowOf (n.note), down);
                }
            for (int i = 0; i < (int) notes.notes.size(); ++i)
                if (isPicked (i))
                {
                    const auto& n = dragBase.notes[(size_t) i];
                    notes.notes[(size_t) i].start = n.start + delta;
                    notes.notes[(size_t) i].note = (std::uint8_t) rows[(size_t) (rowOf (n.note) + down)];
                }
            audition (notes.notes[(size_t) dragIndex].note, lastVelocity);
            break;
        }

        case Drag::marquee:
        {
            const auto m = juce::Rectangle<float> (dragStart, dragNow);
            picked = marqueeBase;
            for (int i = 0; i < (int) notes.notes.size(); ++i)
                if (boundsOf (notes.notes[(size_t) i]).intersects (m))
                    picked[(size_t) i] = true;
            break;
        }

        case Drag::velocity:
        {
            const auto lane = velocityLane();
            const float base = (float) lane.getBottom() - 6.0f, height = (float) lane.getHeight() - 16.0f;
            const int velocity = juce::jlimit (1, 127, juce::roundToInt ((base - e.position.y) / height * 127.0f));
            const bool some = anyPicked();
            for (int i = 0; i < (int) notes.notes.size(); ++i)
                if ((! some || isPicked (i)) && std::abs (xOf (notes.notes[(size_t) i].start + shift) - e.position.x) <= 5.0f)
                {
                    notes.notes[(size_t) i].velocity = (std::uint8_t) velocity;
                    lastVelocity = velocity;
                }
            break;
        }
    }
    updateInfo();
    repaint();
}

void NoteEditor::mouseUp (const juce::MouseEvent&)
{
    stopAudition();
    const auto finished = std::exchange (drag, Drag::none);
    switch (finished)
    {
        case Drag::create:   commit (L"Nova nota"); break;
        case Drag::move:     commit (L"Mover notas"); break;
        case Drag::stretch:  commit (L"Duração das notas"); break;
        case Drag::velocity: commit (L"Força das notas"); break;
        case Drag::key:
        case Drag::marquee:
        case Drag::none:     repaint(); break;
    }
}

void NoteEditor::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (e.mods.isCommandDown())
    {
        const auto anchor = (double) posAt (e.position.x);
        samplesPerPixel = juce::jlimit (2.0, 20000.0, samplesPerPixel * std::pow (0.5, (double) w.deltaY * 1.5));
        viewStart = anchor - ((double) e.position.x - keysWidth()) * samplesPerPixel;
    }
    else if (e.mods.isShiftDown() || std::abs (w.deltaX) > std::abs (w.deltaY))
        viewStart -= (double) (std::abs (w.deltaX) > std::abs (w.deltaY) ? w.deltaX : w.deltaY) * 400.0 * samplesPerPixel;
    else
        scrollY -= juce::roundToInt (w.deltaY * 200.0f);
    clampView();
    repaint();
}

bool NoteEditor::keyPressed (const juce::KeyPress& key)
{
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    if (drag != Drag::none)
        return true;
    if (code == juce::KeyPress::deleteKey || code == juce::KeyPress::backspaceKey)
    {
        if (anyPicked())
            deleteSelected();
        return true;
    }
    if (mods.isCommandDown() && ! mods.isShiftDown() && (code == 'A' || code == 'a'))
    {
        picked.assign (notes.notes.size(), true);
        updateInfo();
        repaint();
        return true;
    }
    if (mods.isCommandDown() && (code == 'D' || code == 'd'))
    {
        duplicateSelected();
        return true;
    }
    if (anyPicked())
    {
        const int rowsStep = mods.isShiftDown() && ! drums ? 12 : 1;
        if (code == juce::KeyPress::upKey)    { nudge (rowsStep, 0);  return true; }
        if (code == juce::KeyPress::downKey)  { nudge (-rowsStep, 0); return true; }
        if (code == juce::KeyPress::leftKey)  { nudge (0, -1); return true; }
        if (code == juce::KeyPress::rightKey) { nudge (0, 1);  return true; }
    }
    return onOtherKey != nullptr && onOtherKey (key);
}

// ---------------------------------------------------------------------------

NoteEditorWindow::NoteEditorWindow (std::unique_ptr<NoteEditor> content, const juce::String& title)
    : juce::DocumentWindow (title, theme::bg, juce::DocumentWindow::closeButton | juce::DocumentWindow::maximiseButton)
{
    setUsingNativeTitleBar (true);
    setContentOwned (content.release(), true);
    setResizable (true, false);
    setResizeLimits (720, 360, 10000, 10000);
    centreWithSize (getWidth(), getHeight());
    setVisible (true);
    darkTitleBar (*this);
    getContentComponent()->grabKeyboardFocus();
}

} // namespace bb
