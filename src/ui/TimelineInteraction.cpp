// Mouse, roda e arquivos soltos da TimelineView (a pintura e o modelo ficam em TimelineView.cpp).
#include "ui/TimelineView.h"
#include "timeline/ClipEnvelope.h"
#include "ui/TimelineScroll.h"

#include <algorithm>
#include <cmath>

namespace bb
{

namespace
{
    constexpr int dragThreshold = 3;
    constexpr int minLoopDrag = 12;   // na régua: menos que isto é clique com a mão tremida, não um loop
    constexpr float edgeWidth = 8.0f;
}

TimelineView::Hit TimelineView::hitClip (juce::Point<int> pos, juce::String& clipId, int& trackIndex) const
{
    trackIndex = trackIndexAt (pos.y);
    if (trackIndex < 0 || pos.x < headerWidth)
        return Hit::none;

    // De trás para a frente: o último pintado (o de cima) ganha.
    const auto& clips = editor.project().tracks[(size_t) trackIndex].clips;
    for (auto it = clips.rbegin(); it != clips.rend(); ++it)
    {
        const auto& c = *it;
        const auto r = clipBounds (c, trackIndex);
        if (! r.contains (pos.toFloat()))
            continue;
        clipId = c.id;
        const float edge = juce::jmin (edgeWidth, r.getWidth() / 3.0f);
        if ((float) pos.x - r.getX() < edge)
            return Hit::startEdge;
        if (r.getRight() - (float) pos.x < edge)
            return Hit::endEdge;
        return Hit::body;
    }
    return Hit::none;
}

void TimelineView::mouseMove (const juce::MouseEvent& e)
{
    juce::String id;
    int ti = -1;
    auto wanted = juce::MouseCursor::NormalCursor;
    if (audioDir != juce::File() && e.y >= rulerHeight)
    {
        const auto hit = hitClip (e.getPosition(), id, ti);
        if (hit == Hit::startEdge || hit == Hit::endEdge)
            wanted = juce::MouseCursor::LeftRightResizeCursor;
        else if (hit == Hit::body)
            wanted = juce::MouseCursor::DraggingHandCursor;
    }
    if (juce::MouseCursor (wanted) != currentCursor)
    {
        currentCursor = wanted;
        setMouseCursor (currentCursor);
    }
}

void TimelineView::mouseDown (const juce::MouseEvent& e)
{
    grabKeyboardFocus();
    drag = Drag::none;
    if (audioDir != juce::File() && e.mods.isPopupMenu() && e.x >= headerWidth && e.y < rulerHeight)
    {
        showRulerMenu();
        return;
    }
    if (audioDir != juce::File() && e.mods.isPopupMenu() && e.x >= headerWidth)
    {
        juce::String clicked;
        int row = -1;
        if (hitClip (e.getPosition(), clicked, row) != Hit::none)
        {
            selectedClipId = clicked;
            selectedTrackId = editor.project().tracks[(size_t) row].id;
            syncHeaders();
            dirty = true;
            showClipMenu (clicked);
        }
        return;
    }
    if (audioDir == juce::File() || e.x < headerWidth || e.mods.isPopupMenu())
        return;

    dragOrigin = e.getPosition();
    if (e.y < rulerHeight)
    {
        drag = Drag::pendingRuler;
        return;
    }

    const auto& p = editor.project();
    juce::String id;
    int ti = -1;
    const auto hit = hitClip (e.getPosition(), id, ti);
    if (hit == Hit::none)
    {
        // Lugar vazio: tira a seleção do clipe, seleciona a faixa e põe o cursor ali.
        selectedClipId = {};
        selectedTrackId = ti >= 0 ? p.tracks[(size_t) ti].id : juce::String();
        syncHeaders();
        dirty = true;
        if (onSeek)
            onSeek (juce::jmax ((tl::SamplePos) 0, xToSample ((float) e.x)));
        return;
    }

    const auto& clip = *std::find_if (p.tracks[(size_t) ti].clips.begin(), p.tracks[(size_t) ti].clips.end(),
                                      [&id] (const tl::Clip& c) { return c.id == id; });
    selectedClipId = id;
    selectedTrackId = p.tracks[(size_t) ti].id;
    syncHeaders();

    dragClipId = id;
    dragOriginal = clip;
    dragFromTrack = dragToTrack = ti;
    dragSampleOrigin = xToSample ((float) e.x);
    previewStart = clip.start;
    previewEnd = clip.start + clip.length;
    drag = hit == Hit::startEdge ? Drag::trimStart : hit == Hit::endEdge ? Drag::trimEnd : Drag::pendingClip;
    dirty = true;
}

void TimelineView::showRulerMenu()
{
    const auto& p = editor.project();
    juce::PopupMenu menu;
    menu.addItem (1, L"Remover loop", p.loopEnd > p.loopStart);
    juce::Component::SafePointer<TimelineView> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options(), [safe] (int result)
    {
        if (safe == nullptr || result != 1)
            return;
        safe->editor.apply (L"Remover loop", [] (tl::Project& proj)
        {
            proj.loopStart = proj.loopEnd = 0;
            proj.loopOn = false;
            return true;
        });
    });
}

void TimelineView::normalizeClip (const juce::String& clipId)
{
    const auto* c = tl::findClip (editor.project(), clipId);
    const auto* pk = c != nullptr && ! c->missing ? peaks.get (audioDir.getChildFile (c->file)) : nullptr;
    if (pk == nullptr || pk->max.empty())
    {
        if (onStatus)
            onStatus (L"Ainda lendo o áudio deste clipe. Tente de novo em instantes.");
        return;
    }
    const float peak = tl::peakInRange (*pk, c->offset, c->length);
    if (peak < 1.0e-5f)
    {
        if (onStatus)
            onStatus (L"Este clipe está em silêncio.");
        return;
    }
    const float db = -1.0f - juce::Decibels::gainToDecibels (peak);
    editor.apply (L"Normalizar", [&] (tl::Project& p) { return tl::setClipGain (p, clipId, db); });
}

void TimelineView::showClipMenu (const juce::String& clipId)
{
    const auto& p = editor.project();
    const auto* c = tl::findClip (p, clipId);
    if (c == nullptr)
        return;
    enum { normalize = 1, louder, quieter, resetGain, split, remove, effectsBase = 100 };
    juce::PopupMenu menu;
    menu.addItem (normalize, L"Normalizar volume (pico em -1 dB)", ! c->missing);
    menu.addItem (louder, L"Aumentar 3 dB");
    menu.addItem (quieter, L"Abaixar 3 dB");
    menu.addItem (resetGain, L"Volume original", c->gainDb != 0.0f);
    menu.addSeparator();
    juce::PopupMenu effects;
    juce::StringArray ids;
    for (const auto& inst : p.instruments)
        if (std::any_of (inst.effects.begin(), inst.effects.end(), [] (const tl::PluginRef& fx) { return ! fx.bypass && fx.path.isNotEmpty(); }))
        {
            effects.addItem (effectsBase + ids.size(), inst.name);
            ids.add (inst.id);
        }
    if (ids.isEmpty())
        effects.addItem (-1, L"Nenhum instrumento com efeito (tela Instrumentos)", false);
    menu.addSubMenu (L"Aplicar efeitos de", effects, ! c->missing && ! editLocked);
    menu.addSeparator();
    menu.addItem (split, L"Dividir no cursor (S)");
    menu.addItem (remove, L"Apagar (Delete)");

    juce::Component::SafePointer<TimelineView> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options(), [safe, clipId, ids] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        auto& ed = safe->editor;
        const auto* clip = tl::findClip (ed.project(), clipId);
        if (clip == nullptr)
            return;
        const float gain = clip->gainDb;
        const auto setGain = [&] (float db) { ed.apply (L"Volume do clipe", [&] (tl::Project& proj) { return tl::setClipGain (proj, clipId, db); }); };
        switch (result)
        {
            case normalize: safe->normalizeClip (clipId); break;
            case louder:    setGain (gain + 3.0f); break;
            case quieter:   setGain (gain - 3.0f); break;
            case resetGain: setGain (0.0f); break;
            case split:     safe->handleShortcut (juce::KeyPress ('s')); break;
            case remove:    safe->handleShortcut (juce::KeyPress (juce::KeyPress::deleteKey)); break;
            default:
                if (juce::isPositiveAndBelow (result - effectsBase, ids.size()) && safe->onApplyEffects)
                    safe->onApplyEffects (clipId, ids[result - effectsBase]);
        }
    });
}

void TimelineView::mouseDrag (const juce::MouseEvent& e)
{
    const bool moved = e.getPosition().getDistanceFrom (dragOrigin) > dragThreshold;
    const auto delta = xToSample ((float) e.x) - dragSampleOrigin;

    switch (drag)
    {
        case Drag::none:
            return;

        case Drag::pendingRuler:
            if (std::abs (e.x - dragOrigin.x) < minLoopDrag)
                return;
            drag = Drag::loop;
            previewStart = snap (juce::jmax ((tl::SamplePos) 0, xToSample ((float) dragOrigin.x)), e.mods);
            [[fallthrough]];
        case Drag::loop:
            previewEnd = snap (juce::jmax ((tl::SamplePos) 0, xToSample ((float) e.x)), e.mods);
            break;

        case Drag::pendingClip:
            if (! moved)
                return;
            drag = Drag::move;
            [[fallthrough]];
        case Drag::move:
        {
            previewStart = snap (juce::jmax ((tl::SamplePos) 0, dragOriginal.start + delta), e.mods);
            const int n = (int) editor.project().tracks.size();
            dragToTrack = juce::jlimit (0, juce::jmax (0, n - 1), (e.y - rulerHeight + scrollY) / rowHeight);
            break;
        }

        case Drag::trimStart:
        {
            const auto lowest = juce::jmax ((tl::SamplePos) 0, dragOriginal.start - dragOriginal.offset);
            const auto highest = dragOriginal.start + dragOriginal.length - 1;
            previewStart = juce::jlimit (lowest, highest, snap (dragOriginal.start + delta, e.mods));
            break;
        }

        case Drag::trimEnd:
        {
            const auto end = dragOriginal.start + dragOriginal.length;
            const auto highest = dragOriginal.fileLength > 0 ? dragOriginal.start + dragOriginal.fileLength - dragOriginal.offset
                                                             : end;
            previewEnd = juce::jlimit (dragOriginal.start + 1, juce::jmax (dragOriginal.start + 1, highest),
                                       snap (end + delta, e.mods));
            break;
        }
    }
    dirty = true;
}

void TimelineView::mouseUp (const juce::MouseEvent& e)
{
    const auto finished = drag;
    drag = Drag::none;
    dirty = true;
    const auto id = dragClipId;

    switch (finished)
    {
        case Drag::pendingRuler:   // clique na régua: cursor
            if (onSeek)
                onSeek (juce::jmax ((tl::SamplePos) 0, xToSample ((float) e.x)));
            break;

        case Drag::loop:
        {
            const auto a = juce::jmin (previewStart, previewEnd), b = juce::jmax (previewStart, previewEnd);
            if (b > a)
            {
                editor.apply (L"Marcar loop", [a, b] (tl::Project& p)
                {
                    p.loopStart = a;
                    p.loopEnd = b;
                    p.loopOn = true;
                    return true;
                });
                if (onStatus)
                    onStatus (L"Loop ligado neste trecho. Para tirar: botão direito na régua.");
            }
            break;
        }

        case Drag::move:
        {
            const auto& tracks = editor.project().tracks;
            if (! juce::isPositiveAndBelow (dragToTrack, (int) tracks.size()))
                break;
            if (previewStart == dragOriginal.start && dragToTrack == dragFromTrack)
                break;
            const auto target = tracks[(size_t) dragToTrack].id;
            const auto start = previewStart;
            editor.apply (L"Mover clipe", [&] (tl::Project& p) { return tl::moveClip (p, id, target, start); });
            selectedTrackId = target;
            break;
        }

        case Drag::trimStart:
            if (previewStart != dragOriginal.start)
            {
                const auto start = previewStart;
                editor.apply (L"Aparar clipe", [&] (tl::Project& p) { return tl::trimClipStart (p, id, start); });
            }
            break;

        case Drag::trimEnd:
            if (previewEnd != dragOriginal.start + dragOriginal.length)
            {
                const auto end = previewEnd;
                editor.apply (L"Aparar clipe", [&] (tl::Project& p) { return tl::trimClipEnd (p, id, end); });
            }
            break;

        case Drag::none:
        case Drag::pendingClip:
            break;
    }
}

void TimelineView::mouseWheelMove (const juce::MouseEvent& e, const juce::MouseWheelDetails& w)
{
    if (audioDir == juce::File())
        return;

    const float x = (float) juce::jmax (headerWidth, e.x);
    if (e.mods.isCommandDown())
    {
        // Zoom horizontal em volta do mouse.
        if (w.deltaY == 0.0f)
            return;
        const auto anchor = xToSample (x);
        const double factor = w.deltaY > 0.0f ? 1.0 / 1.25 : 1.25;
        const double maxSpp = juce::jmax (1000.0, editor.project().sampleRate * 10.0);
        samplesPerPixel = juce::jlimit (1.0, maxSpp, samplesPerPixel * factor);
        viewStart = anchor - (tl::SamplePos) std::llround ((x - (float) headerWidth) * samplesPerPixel);
        clampView();
        dirty = true;
        return;
    }

    const bool wheelIsTime = e.mods.isShiftDown()
                             || plainWheelScrollsTime (e.y < rulerHeight, (int) headers.size() * rowHeight, laneArea().getHeight());
    const float horizontal = wheelIsTime ? (w.deltaY != 0.0f ? w.deltaY : w.deltaX) : w.deltaX;
    if (horizontal != 0.0f)
    {
        viewStart -= (tl::SamplePos) std::llround (horizontal * 600.0f * samplesPerPixel);
        clampView();
        dirty = true;
        return;
    }
    if (w.deltaY != 0.0f)
        scrollTracksBy (-juce::roundToInt (w.deltaY * 400.0f));
}

bool TimelineView::isInterestedInFileDrag (const juce::StringArray& files)
{
    for (const auto& f : files)
        if (juce::File (f).hasFileExtension ("wav;aif;aiff;flac;ogg;mp3"))
            return true;
    return false;
}

void TimelineView::filesDropped (const juce::StringArray& files, int, int y)
{
    // Solto sobre uma faixa: vai para ela; fora das faixas: faixa importada nova.
    const int ti = trackIndexAt (y);
    selectedClipId = {};
    selectedTrackId = ti >= 0 ? editor.project().tracks[(size_t) ti].id : juce::String();
    syncHeaders();
    dirty = true;
    if (onFilesDropped)
        onFilesDropped (files);
}

} // namespace bb
