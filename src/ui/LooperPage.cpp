#include "ui/LooperPage.h"

#include "ui/Icons.h"
#include "ui/LooperModel.h"
#include "ui/Theme.h"

#include <algorithm>
#include <cmath>

namespace bb
{
namespace
{
    constexpr int padX = 14, padY = 12, rowH = 30, rowGap = 10;
    constexpr int cardH = 212, cardMinW = 300, gridGap = 10, gridPad = 12;
    constexpr int peakColumns = 512;
    const int barsChoices[] { 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15, 16, 24, 32 };

    int switchWidth (const juce::String& text)
    {
        return 40 + juce::roundToInt (juce::GlyphArrangement::getStringWidth (theme::font (13.0f), text)) + 6;
    }

    int textWidth (const juce::String& text, float size = 12.0f)
    {
        return juce::roundToInt (juce::GlyphArrangement::getStringWidth (theme::font (size), text)) + 4;
    }
}

// Barra de progresso do loop mestre com marcas de tempo e de compasso.
class LooperPage::Progress final : public juce::Component
{
public:
    void set (float v, looper::Pos masterLen, looper::Pos beat, int perBar)
    {
        if (v == value && masterLen == master && beat == beatSamples && perBar == beatsPerBar)
            return;
        value = v;
        master = masterLen;
        beatSamples = beat;
        beatsPerBar = perBar;
        repaint();
    }

    void paint (juce::Graphics& g) override
    {
        const auto r = getLocalBounds().toFloat().withSizeKeepingCentre ((float) getWidth(), 10.0f);
        g.setColour (theme::field);
        g.fillRoundedRectangle (r, 5.0f);
        {
            juce::Graphics::ScopedSaveState save (g);
            juce::Path clip;
            clip.addRoundedRectangle (r, 5.0f);
            g.reduceClipRegion (clip);  
            if (value > 0.0f)
            {
                juce::ColourGradient grad (theme::gradTop, r.getX(), 0.0f, theme::gradBottom, r.getRight(), 0.0f, false);
                grad.addColour (0.52, theme::accent);
                g.setGradientFill (grad);
                g.fillRect (r.withWidth (juce::jlimit (0.0f, 1.0f, value) * r.getWidth()));
            }
            if (master > 0 && beatSamples > 0 && master / beatSamples <= 512)
            {
                const int beats = (int) (master / beatSamples);
                for (int i = 1; i < beats; ++i)
                {
                    const bool bar = i % juce::jmax (1, beatsPerBar) == 0;
                    const float x = r.getX() + (float) ((double) i * (double) beatSamples / (double) master) * r.getWidth();
                    g.setColour (juce::Colours::white.withAlpha (bar ? 0.3f : 0.12f));
                    g.fillRect (x, r.getY() + (bar ? 0.0f : 2.0f), 1.0f, r.getHeight() - (bar ? 0.0f : 4.0f));
                }
            }
        }
        g.setColour (theme::border);
        g.drawRoundedRectangle (r.reduced (0.5f), 5.0f, 1.0f);
    }

private:
    float value = -1.0f;
    looper::Pos master = 0, beatSamples = 0;
    int beatsPerBar = 4;
};

// Grade dos cartões (mín. 300 px de largura) e o cartão "+ Loop".
class LooperPage::Grid final : public juce::Component
{
public:
    Grid()
    {
        add.onClick = [this] { if (onAdd) onAdd(); };
        addChildComponent (add);
    }

    void layout (int width, const std::vector<std::unique_ptr<LoopCard>>& cards, bool showAdd)
    {
        const int usable = juce::jmax (cardMinW, width - 2 * gridPad);
        const int cols = juce::jmax (1, (usable + gridGap) / (cardMinW + gridGap));
        const int cardW = (usable - (cols - 1) * gridGap) / cols;
        int n = 0;
        for (auto& c : cards)
        {
            c->setBounds (gridPad + (n % cols) * (cardW + gridGap), gridPad + (n / cols) * (cardH + gridGap), cardW, cardH);
            ++n;
        }
        add.setVisible (showAdd);
        if (showAdd)
        {
            add.setBounds (gridPad + (n % cols) * (cardW + gridGap), gridPad + (n / cols) * (cardH + gridGap), cardW, cardH);
            ++n;
        }
        const int rows = juce::jmax (1, (n + cols - 1) / cols);
        setSize (width, gridPad * 2 + rows * cardH + (rows - 1) * gridGap);
    }

    std::function<void()> onAdd;
    void setHint (const juce::String& text)
    {
        if (add.hint != text)
        {
            add.hint = text;
            add.repaint();
        }
    }

private:
    class AddCard final : public juce::Component
    {
    public:
        void paint (juce::Graphics& g) override
        {
            const auto r = getLocalBounds().toFloat().reduced (0.5f);
            if (hover)
            {
                g.setColour (theme::panel2);
                g.fillRoundedRectangle (r, theme::panelRadius);
            }
            juce::Path p;
            p.addRoundedRectangle (r, theme::panelRadius);
            juce::Path dashed;
            const float dashes[] { 5.0f, 4.0f };
            juce::PathStrokeType (1.0f).createDashedStroke (dashed, p, dashes, 2);
            g.setColour (hover ? theme::muted : theme::border2);
            g.fillPath (dashed);

            const auto c = hover ? theme::text : theme::dim;
            icons::draw (g, "plus", juce::Rectangle<float> (0.0f, (float) getHeight() * 0.5f - 24.0f, (float) getWidth(), 22.0f), c);
            g.setColour (c);
            g.setFont (theme::font (13.0f, theme::Weight::medium));
            g.drawText ("Loop", getLocalBounds().withTrimmedTop (getHeight() / 2), juce::Justification::centredTop);
            if (hint.isNotEmpty())
            {
                g.setColour (theme::dim);
                g.setFont (theme::font (11.5f));
                g.drawFittedText (hint, getLocalBounds().reduced (24, 0).withTrimmedTop (getHeight() / 2 + 22), juce::Justification::centredTop, 3);
            }
        }
        void mouseEnter (const juce::MouseEvent&) override { hover = true; repaint(); }
        void mouseExit (const juce::MouseEvent&) override { hover = false; repaint(); }
        void mouseUp (const juce::MouseEvent& e) override
        {
            if (getLocalBounds().contains (e.getPosition()) && onClick)
                onClick();
        }
        std::function<void()> onClick;
        juce::String hint;
        bool hover = false;
    };

    AddCard add;
};

LooperPage::LooperPage (LooperContext c)
    : ctx (std::move (c)),
      progress (std::make_unique<Progress>()),
      grid (std::make_unique<Grid>())
{
    playButton.getProperties().set ("variant", "primary");
    playButton.getProperties().set ("icon", "play");
    playButton.setTooltip (L"Tocar / parar o looper (Espaço)");
    playButton.setWantsKeyboardFocus (false);
    playButton.onClick = [this] { ctx.session.togglePlay(); };

    allToTimelineButton.getProperties().set ("icon", "arrow-right");
    allToTimelineButton.setTooltip (L"Manda todos os loops gravados para a timeline (uma faixa por loop)");
    allToTimelineButton.setWantsKeyboardFocus (false);
    allToTimelineButton.setEnabled (ctx.toTimeline != nullptr);
    allToTimelineButton.onClick = [this] { if (ctx.toTimeline) ctx.toTimeline (-1); };

    clearAllButton.getProperties().set ("icon", "eraser");
    clearAllButton.setTooltip (L"Apaga a gravação de todos os loops");
    clearAllButton.setWantsKeyboardFocus (false);
    clearAllButton.onClick = [this] { confirmClearAll(); };

    infoLabel.setFont (theme::mono (13.0f));
    infoLabel.setColour (juce::Label::textColourId, theme::text);
    infoLabel.setMinimumHorizontalScale (1.0f);
    theme::lbl (barsLabel, L"Compassos");
    theme::lbl (volumeLabel, L"Volume");

    syncToggle.setTooltip (L"O primeiro loop fecha em compassos inteiros do BPM do projeto");
    syncToggle.setWantsKeyboardFocus (false);
    syncToggle.setToggleState (ctx.session.sync(), juce::dontSendNotification);
    syncToggle.onClick = [this] { ctx.session.setSync (syncToggle.getToggleState()); };

    for (int b : barsChoices)
        barsCombo.addItem (lm::barsText (b), b + 1);
    barsCombo.setWantsKeyboardFocus (false);
    barsCombo.setTooltip (L"Livre: você fecha o primeiro loop. Com número: ele fecha sozinho depois desses compassos.");
    barsCombo.onChange = [this] { ctx.session.setBars (barsCombo.getSelectedId() - 1); };

    waitToggle.setTooltip (L"O primeiro loop só começa quando a entrada passa do limiar");
    waitToggle.setWantsKeyboardFocus (false);
    waitToggle.onClick = [this]
    {
        ctx.session.setWaitForSound (waitToggle.getToggleState(), (float) thresholdSlider.getValue());
        saveWaitSettings();
    };

    thresholdSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    thresholdSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    thresholdSlider.setRange (-60.0, -12.0, 1.0);
    thresholdSlider.setValue (ctx.session.waitThresholdDb(), juce::dontSendNotification);
    thresholdSlider.setDoubleClickReturnValue (true, -36.0);
    thresholdSlider.setScrollWheelEnabled (false);
    thresholdSlider.setWantsKeyboardFocus (false);
    thresholdSlider.setPopupDisplayEnabled (true, false, nullptr);
    thresholdSlider.setTextValueSuffix (" dB");
    thresholdSlider.setTooltip (L"Limiar do esperar som");
    thresholdValue.setFont (theme::mono (12.0f));
    thresholdValue.setColour (juce::Label::textColourId, theme::muted);
    thresholdValue.setText (juce::String (juce::roundToInt (thresholdSlider.getValue())) + " dB", juce::dontSendNotification);
    thresholdValue.setJustificationType (juce::Justification::centredLeft);
    thresholdSlider.onValueChange = [this]
    {
        thresholdValue.setText (juce::String (juce::roundToInt (thresholdSlider.getValue())) + " dB", juce::dontSendNotification);
        ctx.session.setWaitForSound (waitToggle.getToggleState(), (float) thresholdSlider.getValue());
        if (! thresholdSlider.isMouseButtonDown())
            saveWaitSettings();
    };
    thresholdSlider.onDragEnd = [this] { saveWaitSettings(); };

    volumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    volumeSlider.setTextBoxStyle (juce::Slider::NoTextBox, false, 0, 0);
    volumeSlider.setRange (0.0, LooperEngine::maxMasterGain, 0.01);
    volumeSlider.setValue (ctx.session.masterGain(), juce::dontSendNotification);
    volumeSlider.setDoubleClickReturnValue (true, 1.0);
    volumeSlider.setScrollWheelEnabled (false);
    volumeSlider.setWantsKeyboardFocus (false);
    volumeSlider.setPopupDisplayEnabled (true, false, nullptr);
    volumeSlider.textFromValueFunction = [] (double v) { return juce::String (juce::roundToInt (v * 100.0)) + "%"; };
    volumeSlider.setTooltip (L"Volume geral do looper (salvo no projeto)");
    volumeSlider.onValueChange = [this] { ctx.session.setMasterGain ((float) volumeSlider.getValue()); };

    viewport.setViewedComponent (grid.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    viewport.setWantsKeyboardFocus (false);
    grid->onAdd = [this] { addLoop(); };

    for (juce::Component* comp : std::initializer_list<juce::Component*> {
             &playButton, &infoLabel, progress.get(), &syncToggle, &barsLabel, &barsCombo, &waitToggle, &thresholdSlider, &thresholdValue,
             &volumeLabel, &volumeSlider, &allToTimelineButton, &clearAllButton, &viewport })
        addAndMakeVisible (*comp);

    setWantsKeyboardFocus (false);
}

LooperPage::~LooperPage() = default;

double LooperPage::sampleRate() const
{
    const double sr = ctx.engine.getSampleRate();
    return sr > 0.0 ? sr : (double) ctx.editor.project().sampleRate;
}

void LooperPage::saveWaitSettings()
{
    ctx.settings.set ("looper", "esperarSom", waitToggle.getToggleState());
    ctx.settings.set ("looper", "limiarDb", thresholdSlider.getValue());
    ctx.settings.save();
}

// ---------------------------------------------------------------------------
// Layout
// ---------------------------------------------------------------------------

int LooperPage::layoutBar (int width, bool apply)
{
    const int right = width - padX;
    int y = padY;

    // linha 1: tocar/parar, tamanho e progresso
    {
        int x = padX;
        const int playW = 100;
        if (apply)
            playButton.setBounds (x, y, playW, rowH);
        x += playW + 12;
        const int infoW = juce::jmin (270, juce::jmax (120, (right - x) / 3));
        if (apply)
            infoLabel.setBounds (x, y, infoW, rowH);
        x += infoW + 12;
        if (apply)
            progress->setBounds (x, y, juce::jmax (80, right - x), rowH);
        y += rowH + rowGap;
    }

    // linha 2 (quebra de linha se não couber): opções e ações
    struct Item { juce::Component* a; int wa; juce::Component* b = nullptr; int wb = 0; juce::Component* c = nullptr; int wc = 0; };
    const std::vector<Item> left {
        { &syncToggle, switchWidth (syncToggle.getButtonText()) },
        { &barsLabel, textWidth (L"COMPASSOS", 11.0f) + 14, &barsCombo, 118 },
        { &waitToggle, switchWidth (waitToggle.getButtonText()), &thresholdSlider, 84, &thresholdValue, 54 },
        { &volumeLabel, textWidth (L"VOLUME", 11.0f) + 14, &volumeSlider, 110 },
    };
    const int rightGroupW = textWidth (allToTimelineButton.getButtonText(), 12.5f) + 45 + 8 + 90;

    int x = padX;
    for (const auto& it : left)
    {
        const int w = it.wa + (it.b != nullptr ? 6 + it.wb : 0) + (it.c != nullptr ? 4 + it.wc : 0);
        if (x > padX && x + w > right)
        {
            x = padX;
            y += rowH + rowGap;
        }
        if (apply)
        {
            it.a->setBounds (x, y, it.wa, rowH);
            if (it.b != nullptr)
                it.b->setBounds (x + it.wa + 6, y, it.wb, rowH);
            if (it.c != nullptr)
                it.c->setBounds (x + it.wa + 6 + it.wb + 4, y, it.wc, rowH);
        }
        x += w + 18;
    }
    if (x + rightGroupW > right)
    {
        y += rowH + rowGap;
    }
    if (apply)
    {
        clearAllButton.setBounds (right - 90, y, 90, rowH);
        allToTimelineButton.setBounds (right - 90 - 8 - (rightGroupW - 98), y, rightGroupW - 98, rowH);
    }
    y += rowH + padY;
    return y;
}

void LooperPage::resized()
{
    barHeight = layoutBar (getWidth(), true);
    viewport.setBounds (1, barHeight + 1, getWidth() - 2, getHeight() - barHeight - 2);
    grid->setHint (ctx.editor.project().instruments.empty() ? juce::String (L"Crie um instrumento na tela Instrumentos (Ctrl+2) para gravar.") : juce::String());
    grid->layout (viewport.getMaximumVisibleWidth(), cards, (int) cards.size() < looper::LooperSession::maxLoops);
}

void LooperPage::paint (juce::Graphics& g)
{
    theme::drawPanel (g, getLocalBounds().toFloat());
    g.setColour (theme::border);
    g.fillRect (1, barHeight, getWidth() - 2, 1);
}

// ---------------------------------------------------------------------------
// Cartões
// ---------------------------------------------------------------------------

void LooperPage::rebuildCards (int count)
{
    while ((int) cards.size() > count)
    {
        cards.pop_back();
        peakSignatures.pop_back();
    }
    while ((int) cards.size() < count)
    {
        auto card = std::make_unique<LoopCard>();
        auto* c = card.get();
        auto& s = ctx.session;
        // O índice do cartão pode mudar (remover um do meio): as ações leem a posição atual do cartão.
        const auto indexOf = [this, c]
        {
            for (int k = 0; k < (int) cards.size(); ++k)
                if (cards[(size_t) k].get() == c)
                    return k;
            return -1;
        };
        c->onPress = [this, indexOf] { pressLoop (indexOf()); };
        c->onTrim = [this, indexOf]
        {
            if (ctx.session.beginTrim())
                trimOwner = indexOf();
            else
                ctx.setStatus (L"Aparar precisa de todos os loops em 1× e nada gravando.", true);
        };
        c->onUndo = [this, indexOf]
        {
            const int k = indexOf();
            if (k < 0)
                return;
            ctx.session.setSource (k, ctx.session.loops()[(size_t) k].sourceInstrumentId);   // marca o loop como o último mexido
            ctx.session.undo();
        };
        // Limpar e remover não têm desfazer na sessão: com camadas gravadas, pedem confirmação.
        c->onClear = [this, indexOf]
        {
            confirmLoopAction (indexOf(), "Limpar o loop", L"Apagar a gravação deste loop? Isso não pode ser desfeito.", "Limpar",
                               [this] (int k) { ctx.session.clearLoop (k); });
        };
        c->onRemove = [this, indexOf]
        {
            confirmLoopAction (indexOf(), "Remover o loop", L"Remover este loop e a gravação dele? Isso não pode ser desfeito.", "Remover",
                               [this] (int k) { ctx.session.removeLoop (k); });
        };
        c->onMute = [this, indexOf]
        {
            const int k = indexOf();
            if (k >= 0)
                ctx.session.setMute (k, ! ctx.session.loops()[(size_t) k].muted);
        };
        c->onToTimeline = [this, indexOf] { if (ctx.toTimeline) ctx.toTimeline (indexOf()); };
        c->onTrimApply = [this] { ctx.session.applyTrim(); trimOwner = -1; };
        c->onTrimCancel = [this] { ctx.session.cancelTrim(); trimOwner = -1; };
        c->onRename = [this, indexOf] (const juce::String& name) { ctx.session.rename (indexOf(), name); };
        c->onSource = [this, indexOf] (const juce::String& id) { ctx.session.setSource (indexOf(), id); };
        c->onMult = [this, indexOf] (int m) { ctx.session.setMult (indexOf(), m); };
        c->onGain = [this, indexOf] (float gain) { ctx.session.setGain (indexOf(), gain); };
        c->onSetTrim = [&s] (looper::Pos start, looper::Pos length) { s.setTrim (start, length); };
        grid->addAndMakeVisible (*card);
        cards.push_back (std::move (card));
        peakSignatures.emplace_back();
    }
    grid->setHint (ctx.editor.project().instruments.empty() ? juce::String (L"Crie um instrumento na tela Instrumentos (Ctrl+2) para gravar.") : juce::String());
    grid->layout (viewport.getMaximumVisibleWidth(), cards, (int) cards.size() < looper::LooperSession::maxLoops);
}

std::vector<float> LooperPage::computePeaks (int loop) const
{
    const auto mix = ctx.session.mixOf (loop);
    const int n = mix.getNumSamples(), chans = mix.getNumChannels();
    if (n <= 0 || chans <= 0)
        return {};
    std::vector<float> out ((size_t) peakColumns * 2, 0.0f);
    float top = 0.05f;
    for (int col = 0; col < peakColumns; ++col)
    {
        const int s0 = (int) ((juce::int64) col * n / peakColumns);
        const int s1 = juce::jmax (s0 + 1, (int) ((juce::int64) (col + 1) * n / peakColumns));
        float lo = 0.0f, hi = 0.0f;
        for (int s = s0; s < juce::jmin (n, s1); ++s)
        {
            float v = 0.0f;
            for (int ch = 0; ch < chans; ++ch)
                v += mix.getSample (ch, s);
            v /= (float) chans;
            lo = juce::jmin (lo, v);
            hi = juce::jmax (hi, v);
        }
        out[(size_t) col * 2] = lo;
        out[(size_t) col * 2 + 1] = hi;
        top = juce::jmax (top, -lo, hi);
    }
    for (auto& v : out)
        v /= top;
    return out;
}

void LooperPage::addLoop()
{
    auto& s = ctx.session;
    const int i = s.addLoop();
    if (i < 0)
    {
        ctx.setStatus (L"O looper tem no máximo 12 loops.", true);
        return;
    }
    // Origem inicial: o primeiro instrumento com entrada.
    for (const auto& inst : ctx.editor.project().instruments)
        if (inst.input.kind != tl::InputKind::none)
        {
            s.setSource (i, inst.id);
            break;
        }
}

void LooperPage::pressLoop (int i)
{
    const auto infos = ctx.session.loops();
    if (! juce::isPositiveAndBelow (i, (int) infos.size()))
        return;
    const auto& info = infos[(size_t) i];
    const bool busy = lm::isBusy (info.state);
    if (! busy)
    {
        bool ok = false;
        for (const auto& inst : ctx.editor.project().instruments)
            ok = ok || (inst.id == info.sourceInstrumentId && inst.input.kind != tl::InputKind::none);
        if (! ok)
        {
            ctx.setStatus (L"Escolha o instrumento do loop (crie um na tela Instrumentos, Ctrl+2).", true);
            return;
        }
    }
    ctx.session.press (i);
}

void LooperPage::confirmLoopAction (int loop, const juce::String& title, const juce::String& message, const juce::String& button,
                                    std::function<void (int)> action)
{
    const auto infos = ctx.session.loops();
    if (! juce::isPositiveAndBelow (loop, (int) infos.size()))
        return;
    if (infos[(size_t) loop].layers == 0 && ! lm::isBusy (infos[(size_t) loop].state))
    {
        action (loop);   // vazio: nada a perder
        return;
    }
    const auto id = infos[(size_t) loop].id;
    juce::Component::SafePointer<LooperPage> safe (this);
    juce::AlertWindow::showOkCancelBox (
        juce::MessageBoxIconType::QuestionIcon, title, message, button, "Cancelar", nullptr,
        juce::ModalCallbackFunction::create ([safe, id, action] (int result)
        {
            if (result != 1 || safe == nullptr)
                return;
            const auto now = safe->ctx.session.loops();   // o índice pode ter mudado com o diálogo aberto
            for (int k = 0; k < (int) now.size(); ++k)
                if (now[(size_t) k].id == id)
                    action (k);
        }));
}

void LooperPage::confirmClearAll()
{
    juce::Component::SafePointer<LooperPage> safe (this);
    juce::AlertWindow::showOkCancelBox (
        juce::MessageBoxIconType::QuestionIcon, "Limpar o looper",
        juce::String::fromUTF8 ("Apagar a gravação de todos os loops? Isso não pode ser desfeito."),
        "Limpar", "Cancelar", nullptr,
        juce::ModalCallbackFunction::create ([safe] (int result)
        {
            if (result == 1 && safe != nullptr)
                safe->ctx.session.clearAll();
        }));
}

// ---------------------------------------------------------------------------
// Atualização (~60 Hz)
// ---------------------------------------------------------------------------

void LooperPage::refresh()
{
    auto& s = ctx.session;
    auto& le = ctx.engine.getLooper();
    const auto infos = s.loops();

    if ((int) infos.size() != (int) cards.size())
    {
        rebuildCards ((int) infos.size());
        resized();
    }

    const double sr = sampleRate();
    const auto& project = ctx.editor.project();
    const int bpb = juce::jmax (1, project.beatsPerBar);
    const auto barSamples = juce::jmax<looper::Pos> (1, std::llround (60.0 / juce::jmax (1.0, project.bpm) * bpb * sr));
    const auto beatSamples = juce::jmax<looper::Pos> (1, barSamples / bpb);
    const auto master = s.masterLength();
    const bool enginePlaying = le.isPlaying();
    const auto clock = le.clock(), anchor = le.anchor();

    {
        // Lista de instrumentos com entrada: só refaz quando muda (evita montar strings a cada quadro).
        int n = 0;
        bool same = true;
        for (const auto& inst : project.instruments)
            if (inst.input.kind != tl::InputKind::none)
            {
                same = same && n < sourceIds.size() && sourceIds[n] == inst.id && sourceNames[n] == inst.name;
                ++n;
            }
        if (! same || n != sourceIds.size())
        {
            sourceIds.clear();
            sourceNames.clear();
            for (const auto& inst : project.instruments)
                if (inst.input.kind != tl::InputKind::none)
                {
                    sourceIds.add (inst.id);
                    sourceNames.add (inst.name);
                }
        }
    }
    const auto& ids = sourceIds;
    const auto& names = sourceNames;

    bool anyBusy = false, anyLayers = false, allSingle = true;
    for (const auto& l : infos)
    {
        anyBusy = anyBusy || lm::isBusy (l.state);
        anyLayers = anyLayers || l.layers > 0;
        allSingle = allSingle && (l.layers == 0 || l.mult == 1);
    }
    const bool trimming = s.isTrimming();
    if (! trimming)
        trimOwner = -1;
    else if (! juce::isPositiveAndBelow (trimOwner, (int) infos.size()))
        trimOwner = 0;

    for (int i = 0; i < (int) infos.size(); ++i)
    {
        const auto& info = infos[(size_t) i];
        LoopCardView v;
        v.info = info;
        v.index = i;
        v.sourceIds = ids;
        v.sourceNames = names;
        v.sourceMissing = info.sourceInstrumentId.isNotEmpty() && ! ids.contains (info.sourceInstrumentId);
        v.sampleRate = sr;
        v.master = master;
        const bool recording = info.state == looper::LoopState::recording || info.state == looper::LoopState::overdub;
        if (recording)
            v.elapsed = juce::jmax (0.0, (double) (clock - info.recordStart) / sr);
        if (info.state == looper::LoopState::armed && ! info.waitingForSound && master == 0 && info.recordStart > clock)
        {
            v.countingIn = true;
            v.countBeats = (int) std::ceil ((double) juce::jmax<looper::Pos> (0, info.recordStart - clock) / (double) beatSamples);
        }
        const auto length = master * info.mult;
        if (enginePlaying && master > 0 && info.layers > 0 && length > 0)
            v.phase = (float) ((double) looper::phase (clock, anchor, length) / (double) length);
        v.canChangeMult = info.state == looper::LoopState::empty && master > 0 && ! anyBusy;
        v.canTrim = master > 0 && anyLayers && allSingle && ! anyBusy;
        v.trimming = trimming;
        v.trimOwner = trimming && i == trimOwner;
        v.trimStart = s.trimStart();
        v.trimLength = s.trimLength();
        cards[(size_t) i]->update (v);

        const auto signature = info.id + "|" + juce::String (info.layers) + "|" + juce::String ((juce::int64) master) + "|"
                               + juce::String (info.mult);
        if (signature != peakSignatures[(size_t) i])
        {
            peakSignatures[(size_t) i] = signature;
            cards[(size_t) i]->setPeaks (computePeaks (i));
        }
    }

    // barra
    const bool playing = enginePlaying;
    if (playButton.getButtonText() != (playing ? "Parar" : "Tocar"))
    {
        playButton.setButtonText (playing ? "Parar" : "Tocar");
        playButton.getProperties().set ("icon", playing ? "stop" : "play");
        playButton.repaint();
    }
    playButton.setEnabled (playing || master > 0);
    infoLabel.setText (trimming ? lm::trimText (s.trimLength(), sr) : lm::loopSizeText (master, sr, project.bpm, bpb),
                       juce::dontSendNotification);
    progress->set (enginePlaying && master > 0 ? (float) ((double) looper::phase (clock, anchor, master) / (double) master) : 0.0f,
                   master, s.sync() ? beatSamples : 0, bpb);

    if (syncToggle.getToggleState() != s.sync())
        syncToggle.setToggleState (s.sync(), juce::dontSendNotification);
    if (barsCombo.getSelectedId() != s.bars() + 1)
        barsCombo.setSelectedId (s.bars() + 1, juce::dontSendNotification);
    if (waitToggle.getToggleState() != s.waitForSound())
        waitToggle.setToggleState (s.waitForSound(), juce::dontSendNotification);
    thresholdSlider.setEnabled (s.waitForSound());
    if (std::abs (thresholdSlider.getValue() - s.waitThresholdDb()) > 0.5 && ! thresholdSlider.isMouseButtonDown())
    {
        thresholdSlider.setValue (s.waitThresholdDb(), juce::dontSendNotification);
        thresholdValue.setText (juce::String (juce::roundToInt (s.waitThresholdDb())) + " dB", juce::dontSendNotification);
    }
    if (std::abs (volumeSlider.getValue() - s.masterGain()) > 0.004 && ! volumeSlider.isMouseButtonDown())
        volumeSlider.setValue (s.masterGain(), juce::dontSendNotification);
    syncToggle.setEnabled (! anyBusy);
    barsCombo.setEnabled (! anyBusy);
    clearAllButton.setEnabled (anyLayers || anyBusy);
    allToTimelineButton.setEnabled (anyLayers && ctx.toTimeline != nullptr);
}

// ---------------------------------------------------------------------------
// Atalhos
// ---------------------------------------------------------------------------

bool LooperPage::handleKeyPressed (const juce::KeyPress& key)
{
    if (dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;

    auto& s = ctx.session;
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    const bool special = (code & 0x10000) != 0;   // F-keys e setas (bit do JUCE no Windows)

    if (mods.isCommandDown() && ! mods.isAltDown() && ! special)
    {
        const auto c = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) code);
        if (c == 'z' && ! mods.isShiftDown())
        {
            if (! s.undo())
                ctx.setStatus (L"Nada para desfazer no looper.", false);
            return true;
        }
        if (c == 'y' || (c == 'z' && mods.isShiftDown()))
        {
            if (! s.redo())
                ctx.setStatus (L"Nada para refazer no looper.", false);
            return true;
        }
        return false;   // Ctrl+1..5 e o resto seguem para a casca
    }
    if (mods.isCommandDown() || mods.isAltDown())
        return false;

    if (s.isTrimming())
    {
        if (key.isKeyCode (juce::KeyPress::returnKey))
        {
            s.applyTrim();
            trimOwner = -1;
            return true;
        }
        if (key.isKeyCode (juce::KeyPress::escapeKey))
        {
            s.cancelTrim();
            trimOwner = -1;
            return true;
        }
    }

    if (key.isKeyCode (juce::KeyPress::spaceKey))
    {
        s.togglePlay();
        return true;
    }

    const int idx = lm::loopIndexForKey (code);
    if (idx >= 0)
    {
        if (idx < s.numLoops())
        {
            if (mods.isShiftDown())
                s.setMute (idx, ! s.loops()[(size_t) idx].muted);
            else
                pressLoop (idx);
        }
        return true;
    }
    return false;
}

} // namespace bb
