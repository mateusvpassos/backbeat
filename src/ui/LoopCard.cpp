#include "ui/LoopCard.h"

#include "ui/Icons.h"
#include "ui/LooperModel.h"
#include "ui/Theme.h"

#include <cmath>

namespace bb
{
namespace
{
    constexpr int sourceMissingId = 1000;
    constexpr int headH = 34, sourceH = 26, footH = 46;

    void setup (juce::TextButton& b, const char* icon, const juce::String& tip, bool ghost)
    {
        if (ghost)
            b.getProperties().set ("variant", "ghost");
        if (icon != nullptr)
            b.getProperties().set ("icon", icon);
        b.setTooltip (tip);
        b.setWantsKeyboardFocus (false);
    }
}

LoopCard::LoopCard()
{
    setup (trimButton, "scissors", L"Aparar: escolher o trecho dos loops que fica", true);
    setup (undoButton, "undo", L"Desfazer a última camada (Ctrl+Z)", true);
    setup (clearButton, "eraser", L"Limpar este loop (apaga as gravações)", true);
    setup (removeButton, "x", L"Remover este loop", true);
    setup (recButton, "record", L"Gravar / overdub / fechar", false);
    setup (muteButton, "volume", L"Mudo (Shift + número)", false);
    setup (toTimelineButton, "arrow-right", L"Mandar este loop para a timeline", false);
    setup (cancelButton, nullptr, L"Cancelar o aparar (Esc)", true);
    setup (cutButton, nullptr, L"Aplicar o corte em todos os loops (Enter)", false);
    cancelButton.setButtonText (L"Cancelar");
    cutButton.setButtonText (L"Cortar");
    cutButton.getProperties().set ("variant", "primary");

    trimButton.onClick = [this] { if (onTrim) onTrim(); };
    undoButton.onClick = [this] { if (onUndo) onUndo(); };
    clearButton.onClick = [this] { if (onClear) onClear(); };
    removeButton.onClick = [this] { if (onRemove) onRemove(); };
    recButton.onClick = [this] { if (onPress) onPress(); };
    muteButton.onClick = [this] { if (onMute) onMute(); };
    toTimelineButton.onClick = [this] { if (onToTimeline) onToTimeline(); };
    cancelButton.onClick = [this] { if (onTrimCancel) onTrimCancel(); };
    cutButton.onClick = [this] { if (onTrimApply) onTrimApply(); };

    nameLabel.setFont (theme::font (13.0f, theme::Weight::semibold));
    nameLabel.setColour (juce::Label::textColourId, theme::text);
    nameLabel.setColour (juce::Label::textWhenEditingColourId, theme::text);
    nameLabel.setColour (juce::Label::backgroundWhenEditingColourId, theme::field);
    nameLabel.setColour (juce::Label::outlineWhenEditingColourId, theme::accentLine());
    nameLabel.setEditable (false, true, false);   // duplo clique renomeia
    nameLabel.setTooltip (L"Duplo clique para renomear");
    nameLabel.onTextChange = [this]
    {
        if (onRename)
            onRename (nameLabel.getText());
    };
    nameLabel.onEditorHide = [this]
    {
        if (auto* p = getParentComponent())
            p->grabKeyboardFocus();
    };

    sourceCombo.setWantsKeyboardFocus (false);
    sourceCombo.setTooltip (L"Instrumento de origem: o que este loop grava");
    sourceCombo.onChange = [this]
    {
        const int id = sourceCombo.getSelectedId();
        if (id == sourceMissingId || ! onSource)
            return;
        onSource (id == 1 ? juce::String() : view.sourceIds[id - 2]);
    };

    for (int m : { 1, 2, 4, 8 })
        multCombo.addItem (lm::multText (m), m);
    multCombo.setWantsKeyboardFocus (false);
    multCombo.setTooltip (L"Tamanho em voltas do loop mestre (só num loop vazio, depois do primeiro)");
    multCombo.onChange = [this]
    {
        if (onMult)
            onMult (multCombo.getSelectedId());
    };

    gainSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    gainSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    gainSlider.setRange (0.0, 1.2, 0.01);
    gainSlider.setValue (0.9, juce::dontSendNotification);
    gainSlider.setDoubleClickReturnValue (true, 0.9);
    gainSlider.setScrollWheelEnabled (false);
    gainSlider.setWantsKeyboardFocus (false);
    gainSlider.setPopupDisplayEnabled (true, false, nullptr);
    gainSlider.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + "%"; };
    gainSlider.setTooltip (L"Volume do loop");
    gainSlider.onValueChange = [this]
    {
        if (onGain)
            onGain ((float) gainSlider.getValue());
    };

    trimInfo.setFont (theme::mono (12.0f));
    trimInfo.setColour (juce::Label::textColourId, theme::muted);

    for (juce::Component* c : std::initializer_list<juce::Component*> {
             &nameLabel, &sourceCombo, &trimButton, &undoButton, &clearButton, &removeButton, &recButton, &muteButton,
             &multCombo, &gainSlider, &toTimelineButton, &trimInfo, &cancelButton, &cutButton })
        addAndMakeVisible (*c);
}

bool LoopCard::sameStructure (const LoopCardView& a, const LoopCardView& b)
{
    const auto &x = a.info, &y = b.info;
    return x.id == y.id && x.name == y.name && x.colour == y.colour && x.sourceInstrumentId == y.sourceInstrumentId
           && x.mult == y.mult && x.gain == y.gain && x.muted == y.muted && x.layers == y.layers && x.state == y.state
           && x.waitingForSound == y.waitingForSound && a.index == b.index && a.sourceMissing == b.sourceMissing
           && a.countingIn == b.countingIn && a.countBeats == b.countBeats && a.canChangeMult == b.canChangeMult
           && a.canTrim == b.canTrim && a.trimming == b.trimming && a.trimOwner == b.trimOwner && a.master == b.master
           && a.trimStart == b.trimStart && a.trimLength == b.trimLength && a.sampleRate == b.sampleRate
           && a.sourceNames == b.sourceNames && a.sourceIds == b.sourceIds;
}

void LoopCard::update (const LoopCardView& v)
{
    // Só mexe nos controles e repinta quando algo que aparece mudou (o cursor só no pixel em que está).
    const bool structural = ! sameStructure (view, v);
    const int w = juce::jmax (1, waveArea().getWidth());
    const bool phaseChanged = (view.phase < 0.0f) != (v.phase < 0.0f)
                              || (v.phase >= 0.0f && (int) (view.phase * (float) w) != (int) (v.phase * (float) w));
    const bool elapsedChanged = (int) (view.elapsed * 100.0) != (int) (v.elapsed * 100.0);
    const bool blinking = lm::isBusy (v.info.state);
    const bool blinkNow = (juce::Time::getMillisecondCounter() / 400) % 2 == 0;
    const bool blinkChanged = blinking && blinkNow != blinkOn;
    blinkOn = blinkNow;

    const bool prevTrimOwner = view.trimOwner;
    if (structural)
        syncControls (v);
    view = v;
    if (prevTrimOwner != v.trimOwner)
        resized();
    if (structural || phaseChanged || elapsedChanged || blinkChanged)
        repaint();
}

void LoopCard::syncControls (const LoopCardView& v)
{
    const auto& info = v.info;

    if (! nameLabel.isBeingEdited() && nameLabel.getText() != info.name)
        nameLabel.setText (info.name, juce::dontSendNotification);

    // origem
    const auto signature = v.sourceIds.joinIntoString ("|") + "#" + v.sourceNames.joinIntoString ("|") + (v.sourceMissing ? "!" : "");
    if (signature != sourceSignature)
    {
        sourceSignature = signature;
        sourceCombo.clear (juce::dontSendNotification);
        sourceCombo.addItem (L"Sem origem", 1);
        for (int i = 0; i < v.sourceIds.size(); ++i)
            sourceCombo.addItem (v.sourceNames[i], i + 2);
        if (v.sourceMissing)
            sourceCombo.addItem (L"Instrumento removido", sourceMissingId);
    }
    int sourceId = 1;
    if (v.sourceMissing)
        sourceId = sourceMissingId;
    else if (const int at = v.sourceIds.indexOf (info.sourceInstrumentId); at >= 0 && info.sourceInstrumentId.isNotEmpty())
        sourceId = at + 2;
    if (sourceCombo.getSelectedId() != sourceId)
        sourceCombo.setSelectedId (sourceId, juce::dontSendNotification);
    const bool sourceBad = v.sourceMissing || info.sourceInstrumentId.isEmpty();
    sourceCombo.setColour (juce::ComboBox::textColourId, sourceBad ? theme::danger : theme::text);
    const bool active = info.state == looper::LoopState::recording || info.state == looper::LoopState::overdub;
    const bool armed = info.state == looper::LoopState::armed;
    sourceCombo.setEnabled (! lm::isBusy (info.state));

    // rodapé
    recButton.setToggleState (active || armed, juce::dontSendNotification);
    recButton.getProperties().set ("onColour", (juce::int64) (armed ? theme::warn : theme::danger).getARGB());
    muteButton.setToggleState (info.muted, juce::dontSendNotification);
    muteButton.getProperties().set ("onColour", (juce::int64) theme::warn.getARGB());
    muteButton.getProperties().set ("icon", info.muted ? "volume-x" : "volume");
    if (multCombo.getSelectedId() != info.mult)
        multCombo.setSelectedId (info.mult, juce::dontSendNotification);
    multCombo.setEnabled (v.canChangeMult);
    if (std::abs (gainSlider.getValue() - info.gain) > 0.004 && ! gainSlider.isMouseButtonDown())
        gainSlider.setValue (info.gain, juce::dontSendNotification);
    toTimelineButton.setEnabled (info.layers > 0 && onToTimeline != nullptr);
    undoButton.setEnabled (info.layers > 0 && ! active && ! armed);
    clearButton.setEnabled (info.layers > 0 || active || armed);
    trimButton.setEnabled (v.canTrim && ! v.trimming);
    removeButton.setEnabled (! v.trimming);

    if (v.trimOwner)
        trimInfo.setText (lm::trimText (v.trimLength, v.sampleRate), juce::dontSendNotification);
}

void LoopCard::setPeaks (std::vector<float> p)
{
    peaks = std::move (p);
    repaint();
}

juce::Rectangle<int> LoopCard::waveArea() const
{
    auto r = getLocalBounds().reduced (1);
    r.removeFromTop (headH + sourceH);
    r.removeFromBottom (footH);
    return r.reduced (10, 4);
}

void LoopCard::layoutFooter (juce::Rectangle<int> footer)
{
    const bool trim = view.trimOwner;
    for (juce::Component* c : std::initializer_list<juce::Component*> { &recButton, &muteButton, &multCombo, &gainSlider, &toTimelineButton })
        c->setVisible (! trim);
    for (juce::Component* c : std::initializer_list<juce::Component*> { &trimInfo, &cancelButton, &cutButton })
        c->setVisible (trim);

    if (trim)
    {
        cutButton.setBounds (footer.removeFromRight (72));
        footer.removeFromRight (6);
        cancelButton.setBounds (footer.removeFromRight (84));
        trimInfo.setBounds (footer);
        return;
    }
    recButton.setBounds (footer.removeFromLeft (38));
    footer.removeFromLeft (6);
    muteButton.setBounds (footer.removeFromLeft (30));
    footer.removeFromLeft (6);
    multCombo.setBounds (footer.removeFromLeft (56));
    footer.removeFromLeft (6);
    toTimelineButton.setBounds (footer.removeFromRight (30));
    footer.removeFromRight (6);
    gainSlider.setBounds (footer);
}

void LoopCard::resized()
{
    auto r = getLocalBounds().reduced (1);
    auto head = r.removeFromTop (headH).withTrimmedLeft (10).withTrimmedRight (6);
    badgeRect = head.removeFromLeft (22).withSizeKeepingCentre (22, 18);
    head.removeFromLeft (7);
    for (auto* b : { &removeButton, &clearButton, &undoButton, &trimButton })
    {
        b->setBounds (head.removeFromRight (26).withSizeKeepingCentre (26, 24));
        head.removeFromRight (2);
    }
    nameLabel.setBounds (head);

    sourceCombo.setBounds (r.removeFromTop (sourceH).reduced (10, 1));
    layoutFooter (r.removeFromBottom (footH).reduced (10, 8));
}

float LoopCard::trimX (looper::Pos samples) const
{
    const auto w = waveArea().reduced (1);
    return (float) w.getX() + (view.master > 0 ? (float) samples / (float) view.master : 0.0f) * (float) w.getWidth();
}

LoopCard::Handle LoopCard::handleAt (juce::Point<int> p) const
{
    if (! view.trimOwner || view.master <= 0 || ! waveArea().expanded (6, 0).contains (p))
        return Handle::none;
    const float xs = trimX (view.trimStart), xe = trimX (view.trimStart + view.trimLength);
    const float ds = std::abs ((float) p.x - xs), de = std::abs ((float) p.x - xe);
    if (juce::jmin (ds, de) > 10.0f)
        return Handle::none;
    return ds <= de ? Handle::start : Handle::end;
}

void LoopCard::mouseDown (const juce::MouseEvent& e)
{
    dragging = handleAt (e.getPosition());
}

void LoopCard::mouseDrag (const juce::MouseEvent& e)
{
    if (dragging == Handle::none || ! onSetTrim || view.master <= 0)
        return;
    const auto w = waveArea().reduced (1);
    const double frac = juce::jlimit (0.0, 1.0, (double) (e.x - w.getX()) / juce::jmax (1, w.getWidth()));
    const auto pos = (looper::Pos) std::llround (frac * (double) view.master);
    const looper::Pos end = view.trimStart + view.trimLength;
    if (dragging == Handle::start)
    {
        const auto start = juce::jlimit<looper::Pos> (0, juce::jmax<looper::Pos> (0, end - 1), pos);
        onSetTrim (start, end - start);
    }
    else
    {
        const auto newEnd = juce::jlimit<looper::Pos> (view.trimStart + 1, view.master, pos);
        onSetTrim (view.trimStart, newEnd - view.trimStart);
    }
}

void LoopCard::mouseUp (const juce::MouseEvent&)
{
    dragging = Handle::none;
}

void LoopCard::paint (juce::Graphics& g)
{
    using looper::LoopState;
    const auto& info = view.info;
    const auto c = info.colour;
    const auto bounds = getLocalBounds().toFloat();

    // cartão: borda pela cor do estado
    juce::Colour line = theme::border;
    if (info.state == LoopState::recording || info.state == LoopState::overdub)
        line = theme::danger.withAlpha (0.8f);
    else if (info.state == LoopState::armed)
        line = theme::warn.withAlpha (0.8f);
    else if (info.state == LoopState::playing && ! info.muted)
        line = c.withAlpha (0.45f);
    g.setColour (theme::panel2);
    g.fillRoundedRectangle (bounds, theme::panelRadius);
    g.setColour (line);
    g.drawRoundedRectangle (bounds.reduced (0.5f), theme::panelRadius, 1.0f);

    // número
    g.setColour (c.withAlpha (0.14f));
    g.fillRoundedRectangle (badgeRect.toFloat(), 5.0f);
    g.setColour (c);
    g.setFont (theme::mono (10.5f));
    g.drawText (juce::String (view.index + 1), badgeRect, juce::Justification::centred);

    // forma de onda
    const auto wave = waveArea();
    const auto inner = wave.reduced (1);
    g.setColour (theme::field);
    g.fillRoundedRectangle (wave.toFloat(), 8.0f);

    {
        juce::Graphics::ScopedSaveState save (g);
        g.reduceClipRegion (inner);
        g.setColour (c.withAlpha (info.muted ? 0.3f : 0.9f));
        const int cols = (int) peaks.size() / 2;
        if (cols > 0 && inner.getWidth() > 0)
        {
            const float mid = (float) inner.getCentreY(), half = (float) inner.getHeight() * 0.5f - 3.0f;
            for (int x = 0; x < inner.getWidth(); ++x)
            {
                const int col = juce::jmin (cols - 1, x * cols / inner.getWidth());
                const float lo = juce::jlimit (-1.0f, 1.0f, peaks[(size_t) col * 2]);
                const float hi = juce::jlimit (-1.0f, 1.0f, peaks[(size_t) col * 2 + 1]);
                const float y1 = mid - hi * half;
                const float y2 = juce::jmax (y1 + 1.0f, mid - lo * half);
                g.fillRect ((float) (inner.getX() + x), y1, 1.0f, y2 - y1);
            }
        }
        else if (info.state == LoopState::empty)
        {
            g.setColour (theme::dim);
            g.setFont (theme::font (12.0f));
            g.drawText (L"Vazio · toque no botão para gravar", inner, juce::Justification::centred);
        }

        // aparar: fora do trecho escurecido e alças
        if (view.trimming && view.master > 0)
        {
            const float xs = trimX (view.trimStart), xe = trimX (view.trimStart + view.trimLength);
            g.setColour (juce::Colours::black.withAlpha (0.55f));
            g.fillRect ((float) inner.getX(), (float) inner.getY(), juce::jmax (0.0f, xs - (float) inner.getX()), (float) inner.getHeight());
            g.fillRect (xe, (float) inner.getY(), juce::jmax (0.0f, (float) inner.getRight() - xe), (float) inner.getHeight());
            if (view.trimOwner)
            {
                g.setColour (theme::accent);
                for (const float x : { xs, xe })
                {
                    g.fillRect (x - 1.0f, (float) inner.getY(), 2.0f, (float) inner.getHeight());
                    g.fillRoundedRectangle (x - 3.5f, (float) inner.getCentreY() - 9.0f, 7.0f, 18.0f, 3.0f);
                }
            }
        }

        // cursor
        if (view.phase >= 0.0f && ! view.trimming)
        {
            const float x = (float) inner.getX() + view.phase * (float) inner.getWidth();
            g.setColour (juce::Colours::white.withAlpha (0.14f));
            g.fillRect (x - 3.0f, (float) inner.getY(), 6.0f, (float) inner.getHeight());
            g.setColour (juce::Colours::white);
            g.fillRect (x - 1.0f, (float) inner.getY(), 2.0f, (float) inner.getHeight());
        }
    }

    g.setColour (theme::border);
    g.drawRoundedRectangle (wave.toFloat().reduced (0.5f), 8.0f, 1.0f);

    // estado (canto esquerdo) e camadas (direito)
    const auto caption = lm::loopStateCaption (info.state, info.waitingForSound, view.countingIn, view.elapsed, view.countBeats);
    // Textos sobre a forma de onda ficam num chip (fundo --field) para continuarem legíveis.
    const auto chip = [&g, &wave] (const juce::String& text, const juce::Font& font, juce::Colour colour, bool left)
    {
        const int tw = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, text)) + 12;
        const auto box = juce::Rectangle<int> (left ? wave.getX() + 6 : wave.getRight() - 6 - tw, wave.getY() + 5, tw, 17);
        g.setColour (theme::field.withAlpha (0.88f));
        g.fillRoundedRectangle (box.toFloat(), 5.0f);
        g.setColour (colour);
        g.setFont (font);
        g.drawText (text, box, juce::Justification::centred);
    };
    if (caption.isNotEmpty() && (info.state == LoopState::armed || blinkOn))
        chip (theme::upper (caption), theme::mono (10.5f), info.state == LoopState::armed ? theme::warn : theme::danger, true);
    const auto layers = lm::layersText (info.layers);
    if (layers.isNotEmpty())
        chip (layers, theme::font (10.5f), theme::muted, false);
}

} // namespace bb
