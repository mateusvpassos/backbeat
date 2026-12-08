#include "ui/PlayPage.h"

#include "instruments/DrumKitInstrument.h"
#include "instruments/DrumSynth.h"
#include "instruments/SonsInstrument.h"
#include "rec/MixExporter.h"
#include "ui/Icons.h"
#include "ui/Theme.h"
#include "util/BuiltinIds.h"

#include <algorithm>
#include <array>

namespace bb
{

namespace
{
const char* const curveNames[] { "Suave", "Normal", "Firme", "Fixa" };
const wchar_t* const kitNames[] { L"Acústico", L"Eletrônico", L"808", L"Lo-fi" };
const char* const kitIds[] { "acustico", "eletronico", "808", "lofi" };
const wchar_t* const functionNames[] { L"Oitava −", L"Oitava +", L"Som anterior", L"Próximo som",
                                       L"Sustain", L"Gravar", L"Tocar/parar", L"Metrônomo" };
const char* const defaultPadSounds[] { "kick", "snare", "hat", "openhat", "clap", "tom", "cowbell", "crash" };
const char* const noteLetters[] { "C", "C#", "D", "D#", "E", "F", "F#", "G", "G#", "A", "A#", "B" };

constexpr int headHeight = 46;   // título do painel + linha + respiro
constexpr int panelPad = 14;
constexpr int firstCc = 70;      // CC70..77 = knobs 1..8 (Master25)

juce::String percent (double v) { return juce::String (juce::roundToInt (v * 100.0)) + "%"; }

void styleButton (juce::Button& b)
{
    b.setWantsKeyboardFocus (false);
}

void styleCombo (juce::ComboBox& c)
{
    c.setWantsKeyboardFocus (false);
}
} // namespace

// ---------------------------------------------------------------------------
// Componentes internos
// ---------------------------------------------------------------------------

// Lista de sons: cabeçalhos de categoria (Sons) ou kits (Bateria). Não toma o foco do teclado do PC.
class PlayPage::SoundList final : public juce::ListBox, private juce::ListBoxModel
{
public:
    struct Row { juce::String id, label; bool header = false; };

    SoundList() : juce::ListBox ({}, nullptr)
    {
        setModel (this);
        setRowHeight (26);
        setWantsKeyboardFocus (false);
        setOutlineThickness (0);
    }

    void setRows (std::vector<Row> r) { rows = std::move (r); updateContent(); repaint(); }
    void setSelectedId (const juce::String& id)
    {
        if (id == selectedId)
            return;
        selectedId = id;
        repaint();
        for (int i = 0; i < (int) rows.size(); ++i)
            if (rows[(size_t) i].id == id && ! rows[(size_t) i].header)
                scrollToEnsureRowIsOnscreen (i);
    }
    const std::vector<Row>& getRows() const { return rows; }
    const juce::String& getSelectedId() const { return selectedId; }

    std::function<void (int row)> onChoose;

private:
    int getNumRows() override { return (int) rows.size(); }

    void paintListBoxItem (int index, juce::Graphics& g, int w, int h, bool) override
    {
        if (! juce::isPositiveAndBelow (index, (int) rows.size()))
            return;
        const auto& row = rows[(size_t) index];
        if (row.header)
        {
            g.setColour (theme::muted);
            g.setFont (theme::font (10.5f, theme::Weight::semibold).withExtraKerningFactor (0.06f));
            g.drawText (theme::upper (row.label), 8, 0, w - 16, h - 2, juce::Justification::bottomLeft);
            return;
        }
        const bool isSelected = row.id == selectedId;
        if (isSelected)
        {
            g.setColour (theme::accentSoft());
            g.fillRoundedRectangle (juce::Rectangle<float> (0.0f, 1.0f, (float) w, (float) h - 2.0f), 6.0f);
        }
        g.setColour (isSelected ? theme::accentText : theme::text);
        g.setFont (theme::font (13.0f, isSelected ? theme::Weight::medium : theme::Weight::regular));
        g.drawText (row.label, 10, 0, w - 20, h, juce::Justification::centredLeft);
    }

    void listBoxItemClicked (int index, const juce::MouseEvent&) override
    {
        if (juce::isPositiveAndBelow (index, (int) rows.size()) && ! rows[(size_t) index].header && onChoose)
            onChoose (index);
    }

    std::vector<Row> rows;
    juce::String selectedId;
};

// Pad: nome grande, número da tecla no canto, flash ao tocar. Clique direito = trocar o som (modo Bateria).
class PlayPage::PadButton final : public juce::Component
{
public:
    PadButton() { setWantsKeyboardFocus (false); }

    void set (const juce::String& n, bool isLit)
    {
        if (n == name && isLit == lit)
            return;
        name = n;
        lit = isLit;
        repaint();
    }
    void setFlash (float f) { if (f != flash) { flash = f; repaint(); } }
    void setNumber (int n) { number = n; }

    std::function<void()> onDown, onUp, onContext;

    void paint (juce::Graphics& g) override
    {
        using namespace theme;
        auto r = getLocalBounds().toFloat().reduced (0.5f);
        const float f = juce::jlimit (0.0f, 1.0f, flash);
        g.setColour (juce::Colour (0xff1b1d26).interpolatedWith (accent, 0.55f * f + (lit ? 0.18f : 0.0f)));
        g.fillRoundedRectangle (r, radius);
        g.setColour (lit ? accentLine() : (isMouseOver() ? juce::Colour (0xff3e4358) : border2));
        g.drawRoundedRectangle (r, radius, 1.0f);
        g.setColour (muted.withAlpha (0.8f));
        g.setFont (font (10.5f, Weight::medium));
        g.drawText (juce::String (number), r.reduced (8.0f, 5.0f).toNearestInt(), juce::Justification::topLeft);
        g.setColour (lit ? accentText : text);
        g.setFont (font (13.5f, Weight::medium));
        g.drawFittedText (name, r.reduced (8.0f, 4.0f).withTrimmedTop (6.0f).toNearestInt(), juce::Justification::centred, 2, 0.85f);
    }

    void mouseEnter (const juce::MouseEvent&) override { repaint(); }
    void mouseExit (const juce::MouseEvent&) override { repaint(); }
    void mouseDown (const juce::MouseEvent& e) override
    {
        if (e.mods.isPopupMenu())
        {
            if (onContext)
                onContext();
            return;
        }
        down = true;
        if (onDown)
            onDown();
    }
    void mouseUp (const juce::MouseEvent&) override
    {
        if (down && onUp)
            onUp();
        down = false;
    }

private:
    juce::String name;
    int number = 0;
    bool lit = false, down = false;
    float flash = 0.0f;
};

// [rótulo] [-] valor [+]
struct PlayPage::Stepper
{
    juce::Label name, value;
    juce::TextButton minus { "-" }, plus { "+" };
};

// ---------------------------------------------------------------------------
// Construção
// ---------------------------------------------------------------------------

PlayPage::PlayPage (PlayContext context) : ctx (std::move (context))
{
    setWantsKeyboardFocus (false);

    // ---- configurações salvas ----
    instrId = ctx.settings.get ("tocar", "instrumento").toString();
    padsInstrId = ctx.settings.get ("tocar", "instrumentoPads").toString();
    octave = juce::jlimit (play::minOctave, play::maxOctave, settingInt ("oitava", 0));
    transpose = juce::jlimit (play::minTranspose, play::maxTranspose, settingInt ("transpor", 0));
    curve = juce::jlimit (0, 3, settingInt ("curva", 1));
    chordKey = juce::jlimit (0, 11, settingInt ("tom", 0));
    chordMinor = settingInt ("menor", 0) != 0;
    keyboardKeys = 25;
    if (const int saved = settingInt ("teclas", 25); std::find (play::keyboardSizes.begin(), play::keyboardSizes.end(), saved) != play::keyboardSizes.end())
        keyboardKeys = saved;
    {
        const auto mode = ctx.settings.get ("tocar", "modoPads").toString();
        padModeChosen = mode.isNotEmpty();
        padMode = mode == "acordes" ? PadMode::acordes : mode == "funcoes" ? PadMode::funcoes : PadMode::bateria;
        juce::StringArray saved;
        saved.addTokens (ctx.settings.get ("tocar", "padSons").toString(), ",", "");
        for (int i = 0; i < play::numPads; ++i)
            padSounds[(size_t) i] = i < saved.size() && inst::drumIndexFor (saved[i]) >= 0 ? saved[i] : juce::String (defaultPadSounds[i]);
        padsFromMidi = settingInt ("padsTeclado", 1) != 0;
        padsMidi = play::padsMidiFromString (ctx.settings.get ("tocar", "padsMidi").toString());
    }

    // ---- topo ----
    theme::body (instrLabel, "Instrumento");
    instrLabel.setColour (juce::Label::textColourId, theme::muted);
    theme::body (warnLabel);
    warnLabel.setColour (juce::Label::textColourId, theme::warn);
    theme::body (noInstrLabel, L"Nenhum instrumento MIDI no projeto (tela Instrumentos).");
    noInstrLabel.setColour (juce::Label::textColourId, theme::muted);
    createInstrButton.getProperties().set ("variant", "primary");
    createInstrButton.setTooltip (L"Cria um instrumento com o Sons Backbeat, já ouvindo");
    createInstrButton.onClick = [this] { if (ctx.createInstrument) ctx.createInstrument(); };
    listenButton.setTooltip (L"Liga \"ouvir\" neste instrumento");
    listenButton.onClick = [this]
    {
        const auto id = listenInstrId;
        ctx.editor.apply (L"Ouvir", [id] (tl::Project& p)
        {
            auto* i = tl::findInstrument (p, id);
            return i != nullptr && ! i->monitor && (i->monitor = true);
        });
    };
    instrCombo.onChange = [this]
    {
        const int i = instrCombo.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (i, instrComboIds.size()))
            selectInstrument (instrComboIds[i]);
    };
    for (auto* b : { &createInstrButton, &listenButton })
        styleButton (*b);
    styleCombo (instrCombo);
    for (auto* l : { &instrLabel, &warnLabel, &noInstrLabel })
        addAndMakeVisible (*l);
    addAndMakeVisible (instrCombo);
    addAndMakeVisible (createInstrButton);
    addAndMakeVisible (listenButton);

    // ---- Sons ----
    sounds = std::make_unique<SoundList>();
    sounds->onChoose = [this] (int row) { chooseSound (row); };
    addAndMakeVisible (*sounds);
    theme::caption (pluginCaption, {});
    pluginCaption.setJustificationType (juce::Justification::topLeft);
    addAndMakeVisible (pluginCaption);
    openPluginButton.getProperties().set ("variant", "primary");
    openPluginButton.onClick = [this] { ctx.rack.openWindow (instrumentIdOf (mainSlot())); };
    styleButton (openPluginButton);
    addAndMakeVisible (openPluginButton);

    const auto makeStepper = [this] (const juce::String& title, std::function<void (int)> change)
    {
        auto s = std::make_unique<Stepper>();
        theme::caption (s->name, title);
        s->value.setJustificationType (juce::Justification::centred);
        theme::body (s->value, "0");
        for (auto* b : { &s->minus, &s->plus })
        {
            b->getProperties().set ("variant", "ghost");
            styleButton (*b);
            addAndMakeVisible (*b);
        }
        s->minus.onClick = [change] { change (-1); };
        s->plus.onClick = [change] { change (1); };
        addAndMakeVisible (s->name);
        addAndMakeVisible (s->value);
        return s;
    };
    octaveStepper = makeStepper ("Oitava", [this] (int d) { setOctave (octave + d); });
    transposeStepper = makeStepper ("Transpor", [this] (int d) { setTranspose (transpose + d); });
    octaveStepper->minus.setTooltip (L"Oitava − (Z)");
    octaveStepper->plus.setTooltip (L"Oitava + (X)");

    for (int i = 0; i < 4; ++i)
        curveCombo.addItem (juce::String (L"Força: ") + curveNames[i], i + 1);
    curveCombo.setSelectedId (curve + 1, juce::dontSendNotification);
    curveCombo.setTooltip (L"Curva de força das notas tocadas na tela (teclado, PC e pads)");
    curveCombo.onChange = [this] { curve = curveCombo.getSelectedId() - 1; setSetting ("curva", curve); };
    styleCombo (curveCombo);
    addAndMakeVisible (curveCombo);

    sustainButton.setClickingTogglesState (true);
    sustainButton.setTooltip (L"Pedal de sustain (CC64) do instrumento");
    sustainButton.onClick = [this] { setSustain (sustainButton.getToggleState()); };
    styleButton (sustainButton);
    addAndMakeVisible (sustainButton);

    // ---- Knobs (Volume = volume do instrumento; os outros são do Sons Backbeat) ----
    static const wchar_t* const knobNames[numKnobs] { L"Volume", L"Filtro", L"Ressonância", L"Ataque", L"Release", L"Reverb", L"Delay", L"Vibrato" };
    const inst::Knobs d;
    const double defaults[numKnobs] { 0.0, d.cutoff, d.reso, d.attack, d.release, d.reverb, d.delay, d.vibrato };
    for (int i = 0; i < numKnobs; ++i)
    {
        auto& k = knobs[(size_t) i];
        k.setLabel (knobNames[i]);
        if (i == 0)
        {
            juce::NormalisableRange<double> db (-60.0, 6.0, 0.1);
            db.setSkewForCentre (-12.0);
            k.setRange (db, 0.0);
            k.setFormatter ([] (double v) { return juce::String (v, 1) + " dB"; });
            k.setValue (0.0);
        }
        else
        {
            k.setRange (juce::NormalisableRange<double> (0.0, 1.0), defaults[i]);
            k.setFormatter (percent);
            k.setValue (defaults[i]);
        }
        k.setTooltip (juce::String (L"CC") + juce::String (firstCc + i) + L" · duplo clique volta ao padrão · Shift = fino");
        k.onValueChange = [this, i] (double v)
        {
            if (i == 0)
            {
                ctx.engine.setInstrumentGain (channelOf (mainSlot()), mixexport::dbToGain (v));   // volume do instrumento
                volumeDirty = true;
                commitAt = juce::Time::getMillisecondCounter() + 400;
            }
            else
            {
                applyKnobsToInstrument();
            }
        };
        k.onDragEnd = [this, i]
        {
            if (i == 0)
                commitVolume();
            else
                flushDirty();
        };
        addAndMakeVisible (k);
    }

    // ---- Pads ----
    static const wchar_t* const modeNames[] { L"Bateria", L"Acordes", L"Funções" };
    for (int i = 0; i < 3; ++i)
    {
        auto& b = modeButtons[(size_t) i];
        b.setButtonText (modeNames[i]);
        b.setClickingTogglesState (true);
        b.setRadioGroupId (7);
        b.setToggleState (i == (int) padMode, juce::dontSendNotification);
        b.onClick = [this, i]
        {
            if (i == (int) padMode)
                return;
            padMode = (PadMode) i;
            padModeChosen = true;
            setSetting ("modoPads", i == 0 ? "bateria" : i == 1 ? "acordes" : "funcoes");
            updatePads();
            layoutPadControls();
            repaint();
        };
        styleButton (b);
        addAndMakeVisible (b);
    }
    for (int i = 0; i < play::numPads; ++i)
    {
        auto p = std::make_unique<PadButton>();
        p->setNumber (i + 1);
        p->onDown = [this, i] { padDown (i); };
        p->onUp = [this, i] { padUp (i); };
        p->onContext = [this, i] { choosePadSound (i); };
        addAndMakeVisible (*p);
        pads[(size_t) i] = std::move (p);
    }
    theme::caption (padInstrLabel, L"Instrumento dos pads");
    theme::caption (keyLabel, "Tom");
    addAndMakeVisible (padInstrLabel);
    addAndMakeVisible (keyLabel);
    padInstrCombo.setTooltip (L"Instrumento que os pads de bateria tocam (padrão: o primeiro com Bateria Backbeat)");
    padInstrCombo.onChange = [this]
    {
        const int i = padInstrCombo.getSelectedId() - 1;
        if (juce::isPositiveAndBelow (i, padInstrIds.size()))
            selectPadsInstrument (padInstrIds[i]);
    };
    for (int i = 0; i < 4; ++i)
        kitCombo.addItem (kitNames[i], i + 1);
    kitCombo.setTooltip (L"Kit da Bateria Backbeat do instrumento dos pads");
    kitCombo.onChange = [this]
    {
        if (auto* kit = instrumentAt<inst::DrumKitInstrument> (padSlot()))
        {
            kit->setKit ((inst::Kit) (kitCombo.getSelectedId() - 1));
            markDirty();
            refresh();
        }
    };
    for (int i = 0; i < 12; ++i)
        keyCombo.addItem (noteLetters[i], i + 1);
    keyCombo.setSelectedId (chordKey + 1, juce::dontSendNotification);
    keyCombo.onChange = [this] { chordKey = keyCombo.getSelectedId() - 1; setSetting ("tom", chordKey); updatePads(); };
    static const wchar_t* const scaleNames[] { L"Maior", L"Menor" };
    for (int i = 0; i < 2; ++i)
    {
        auto& b = scaleButtons[(size_t) i];
        b.setButtonText (scaleNames[i]);
        b.setClickingTogglesState (true);
        b.setRadioGroupId (8);
        b.setToggleState (i == (chordMinor ? 1 : 0), juce::dontSendNotification);
        b.onClick = [this, i] { chordMinor = i == 1; setSetting ("menor", chordMinor ? 1 : 0); updatePads(); };
        styleButton (b);
        addAndMakeVisible (b);
    }
    padsMidiButton.setClickingTogglesState (true);
    padsMidiButton.setToggleState (padsFromMidi, juce::dontSendNotification);
    padsMidiButton.onClick = [this]
    {
        releaseAll();
        padsFromMidi = padsMidiButton.getToggleState();
        setSetting ("padsTeclado", padsFromMidi ? 1 : 0);
        updatePadsMidiMask();
        updatePadsMidiButtons();
    };
    relearnButton.getProperties().set ("variant", "ghost");
    relearnButton.setTooltip (L"Esquece as notas ligadas aos pads: a próxima batida de cada pad do teclado MIDI liga de novo, na ordem");
    relearnButton.onClick = [this]
    {
        releaseAll();
        padsMidi.clear();
        setSetting ("padsMidi", juce::String());
        updatePadsMidiButtons();
        if (ctx.setStatus)
            ctx.setStatus (L"Pads do teclado MIDI: toque os pads na ordem 1 a 8.", false);
    };
    for (auto* b : { &padsMidiButton, &relearnButton })
    {
        styleButton (*b);
        addAndMakeVisible (*b);
    }
    updatePadsMidiButtons();
    for (auto* c : { &padInstrCombo, &kitCombo, &keyCombo })
    {
        styleCombo (*c);
        addAndMakeVisible (*c);
    }

    // ---- Teclado ----
    keyboard.onNote = [this] (int note, bool on) { noteFromKeyboard (note, on); };
    addAndMakeVisible (keyboard);
    for (int n : play::keyboardSizes)
        keyboardSizeCombo.addItem (juce::String (n) + " teclas", n);
    keyboardSizeCombo.setSelectedId (keyboardKeys, juce::dontSendNotification);
    keyboardSizeCombo.onChange = [this]
    {
        keyboardKeys = keyboardSizeCombo.getSelectedId();
        setSetting ("teclas", keyboardKeys);
        updateKeyboardRange();
    };
    styleCombo (keyboardSizeCombo);
    addAndMakeVisible (keyboardSizeCombo);

    updateKeyboardRange();
    setOctave (octave);
    setTranspose (transpose);
    refresh();
}

PlayPage::~PlayPage()
{
    stopTimer();
    releaseAll();
    for (int c = 0; c < tl::maxInstruments; ++c)
        ctx.engine.setInstrumentBlockedNoteChannels (c, 0);
}

void PlayPage::visibilityChanged()
{
    if (isVisible())
    {
        refresh();
        startTimerHz (30);
    }
    else
    {
        stopTimer();
        releaseAll();
        flushDirty();
        if (volumeDirty)
            commitVolume();
    }
    updatePadsMidiMask();   // fechada: o canal 10 volta a tocar o instrumento direto
}

// ---------------------------------------------------------------------------
// Instrumentos
// ---------------------------------------------------------------------------

// Settings antigas guardavam ids de faixa (tocar.faixa/faixaPads): uma vez, viram o id do instrumento da faixa
// (só quando o projeto já tem faixas; antes disso a escolha antiga fica guardada).
void PlayPage::migrateTrackSettings()
{
    const auto& project = ctx.editor.project();
    if (trackSettingsMigrated || project.tracks.empty())
        return;
    trackSettingsMigrated = true;
    bool migrated = false;
    for (const auto& [oldKey, newKey] : { std::pair { "faixa", "instrumento" }, std::pair { "faixaPads", "instrumentoPads" } })
    {
        const auto old = ctx.settings.get ("tocar", oldKey).toString();
        if (old.isEmpty())
            continue;
        if (ctx.settings.get ("tocar", newKey).toString().isEmpty())
            if (const auto* t = tl::findTrack (project, old); t != nullptr && t->instrumentId.isNotEmpty())
                ctx.settings.set ("tocar", newKey, t->instrumentId);
        ctx.settings.set ("tocar", oldKey, juce::String());
        migrated = true;
    }
    if (migrated)
    {
        instrId = ctx.settings.get ("tocar", "instrumento").toString();
        padsInstrId = ctx.settings.get ("tocar", "instrumentoPads").toString();
        ctx.settings.save();
    }
}

std::vector<PlayPage::InstItem> PlayPage::midiInstruments() const
{
    std::vector<InstItem> items;
    const auto& instruments = ctx.editor.project().instruments;
    for (int i = 0; i < juce::jmin ((int) instruments.size(), tl::maxInstruments); ++i)
    {
        const auto& inst = instruments[(size_t) i];
        if (inst.input.kind == tl::InputKind::midi)
            items.push_back ({ inst.id, inst.name, inst.plugin.path, i, inst.monitor });
    }
    return items;
}

int PlayPage::channelOfInstrument (const juce::String& id) const
{
    if (id.isEmpty())
        return -1;
    const auto& instruments = ctx.editor.project().instruments;
    for (int i = 0; i < juce::jmin ((int) instruments.size(), tl::maxInstruments); ++i)
        if (instruments[(size_t) i].id == id)
            return instruments[(size_t) i].input.kind == tl::InputKind::midi ? i : -1;
    return -1;
}

const tl::Instrument* PlayPage::instrumentById (const juce::String& id) const
{
    const int channel = channelOfInstrument (id);
    return channel >= 0 ? &ctx.editor.project().instruments[(size_t) channel] : nullptr;
}

// O "slot" da tela é o canal de instrumento do motor (= índice do instrumento no projeto).
int PlayPage::channelOf (int slot) const
{
    return juce::isPositiveAndBelow (slot, (int) ctx.editor.project().instruments.size()) ? slot : -1;
}

juce::String PlayPage::instrumentIdOf (int slot) const
{
    const auto& p = ctx.editor.project();
    return juce::isPositiveAndBelow (slot, (int) p.instruments.size()) ? p.instruments[(size_t) slot].id : juce::String();
}

template <class T>
T* PlayPage::instrumentAt (int slot) const
{
    return dynamic_cast<T*> (ctx.engine.getInstrumentPlugin (channelOf (slot)));
}

void PlayPage::selectInstrument (const juce::String& id)
{
    if (id == instrId)
        return;
    releaseAll();
    flushDirty();
    if (volumeDirty)
        commitVolume();
    instrId = id;
    setSetting ("instrumento", id);
    soundsSignature = {};
    refresh();
}

void PlayPage::selectPadsInstrument (const juce::String& id)
{
    if (id == padsInstrId)
        return;
    releaseAll();
    padsInstrId = id;
    setSetting ("instrumentoPads", id);
    refresh();
}

// ---------------------------------------------------------------------------
// Atualização (projeto, rack, instrumento)
// ---------------------------------------------------------------------------

void PlayPage::refresh()
{
    migrateTrackSettings();
    const auto items = midiInstruments();
    hasInstrument = ! items.empty();

    const auto find = [&items] (const juce::String& id) -> const InstItem*
    {
        for (const auto& t : items)
            if (t.id == id)
                return &t;
        return nullptr;
    };

    // O instrumento escolhido sumiu (ou ainda não houve escolha): o primeiro. Notas só vão para o escolhido.
    if (hasInstrument && find (instrId) == nullptr)
    {
        instrId = items.front().id;
        setSetting ("instrumento", instrId);
    }
    // Sem instrumentos (projeto ainda abrindo, por exemplo) a escolha salva fica guardada; nada soa até ele existir.
    if (hasInstrument && find (padsInstrId) == nullptr)
    {
        // Padrão dos pads: o primeiro Bateria Backbeat, depois o primeiro instrumento de bateria, senão o primeiro.
        padsInstrId = items.front().id;
        const auto& instruments = ctx.editor.project().instruments;
        bool found = false;
        for (const auto& t : items)
            if (t.path == builtin::bateria)
            {
                padsInstrId = t.id;
                found = true;
                break;
            }
        for (const auto& t : items)
            if (! found && tl::isDrumInstrument (instruments[(size_t) t.slot]))
            {
                padsInstrId = t.id;
                break;
            }
        setSetting ("instrumentoPads", padsInstrId);
    }

    // seletores de instrumento (só reconstrói se mudou)
    juce::String signature;
    for (const auto& t : items)
        signature << t.id << '|' << t.name << ';';
    if (signature != instrSignature)
    {
        instrSignature = signature;
        instrCombo.clear (juce::dontSendNotification);
        padInstrCombo.clear (juce::dontSendNotification);
        instrComboIds.clear();
        padInstrIds.clear();
        for (const auto& t : items)
        {
            instrComboIds.add (t.id);
            padInstrIds.add (t.id);
            instrCombo.addItem (t.name, instrComboIds.size());
            padInstrCombo.addItem (t.name, padInstrIds.size());
        }
    }
    instrCombo.setSelectedId (instrComboIds.indexOf (instrId) + 1, juce::dontSendNotification);
    padInstrCombo.setSelectedId (padInstrIds.indexOf (padsInstrId) + 1, juce::dontSendNotification);

    const auto* main = find (instrId);
    instrLabel.setVisible (hasInstrument);
    instrCombo.setVisible (hasInstrument);
    noInstrLabel.setVisible (! hasInstrument);
    createInstrButton.setVisible (! hasInstrument);
    // Sem modo salvo, os pads começam pelo tipo do instrumento tocado (Bateria se for de bateria, senão Acordes).
    if (! padModeChosen)
    {
        const auto* inst = main != nullptr ? instrumentById (instrId) : nullptr;
        padMode = inst != nullptr ? play::initialPadMode (*inst) : PadMode::acordes;
        for (int i = 0; i < 3; ++i)
            modeButtons[(size_t) i].setToggleState (i == (int) padMode, juce::dontSendNotification);
    }
    // Aviso: o instrumento tocado, ou o dos pads (modo Bateria), com "ouvir" desligado não soa.
    const auto* padsItem = find (padsInstrId);
    juce::String warnText;
    listenInstrId = {};
    if (main != nullptr && ! main->listening)
    {
        warnText = L"\"Ouvir\" desligado: o instrumento não soa.";
        listenInstrId = main->id;
    }
    else if (padMode == PadMode::bateria && padsItem != nullptr && ! padsItem->listening)
    {
        warnText = L"\"Ouvir\" desligado no instrumento dos pads: " + padsItem->name + L" não soa.";
        listenInstrId = padsItem->id;
    }
    warnLabel.setVisible (warnText.isNotEmpty());
    listenButton.setVisible (warnText.isNotEmpty());
    if (warnLabel.getText() != warnText)
    {
        warnLabel.setText (warnText, juce::dontSendNotification);
        resized();
    }

    rebuildSounds();
    updateKnobs();
    updatePads();
    layoutPadControls();
    updatePadsMidiMask();
    repaint();
}

void PlayPage::rebuildSounds()
{
    const auto items = midiInstruments();
    juce::String path;
    for (const auto& t : items)
        if (t.id == instrId)
            path = t.path;

    const bool isSons = path == builtin::sons, isDrums = path == builtin::bateria;
    const int slot = mainSlot();

    if (path != soundsSignature)
    {
        soundsSignature = path;
        std::vector<SoundList::Row> rows;
        if (isSons)
        {
            juce::String category;
            for (const auto& p : inst::presets())
            {
                if (p.category != category)
                {
                    category = p.category;
                    rows.push_back ({ {}, category, true });
                }
                rows.push_back ({ p.id, p.name, false });
            }
        }
        else if (isDrums)
        {
            for (int i = 0; i < 4; ++i)
                rows.push_back ({ kitIds[i], kitNames[i], false });
        }
        sounds->setRows (std::move (rows));
    }

    if (isSons)
    {
        const auto* s = instrumentAt<inst::SonsInstrument> (slot);
        sounds->setSelectedId (s != nullptr ? s->getPresetId() : inst::presets().front().id);
    }
    else if (isDrums)
    {
        const auto* k = instrumentAt<inst::DrumKitInstrument> (slot);
        sounds->setSelectedId (kitIds[k != nullptr ? (int) k->getKit() : 0]);
    }

    const bool list = isSons || isDrums;
    sounds->setVisible (list);
    openPluginButton.setVisible (! list);
    pluginCaption.setVisible (! list);
    if (! list)
    {
        const bool loaded = slot >= 0 && ctx.rack.isLoaded (instrumentIdOf (slot));
        const auto error = slot >= 0 ? ctx.rack.loadError (instrumentIdOf (slot)) : juce::String();
        pluginCaption.setText (slot < 0 ? juce::String()
                             : path.isEmpty() ? juce::String (L"O instrumento não tem plugin. Escolha um na tela Instrumentos (Ctrl+2).")
                                              : pluginDisplayName (path) + (error.isNotEmpty() ? L" — " + error
                                                                            : loaded ? juce::String (L" — o plugin tem o próprio painel de sons.")
                                                                                     : juce::String (L" — carregando...")),
                               juce::dontSendNotification);
        openPluginButton.setEnabled (loaded);
        openPluginButton.setVisible (path.isNotEmpty());
    }
}

void PlayPage::updateKnobs()
{
    const auto* instrument = instrumentById (instrId);
    const int slot = mainSlot();
    const bool isSons = instrument != nullptr && instrument->plugin.path == builtin::sons;

    auto& volume = knobs[0];
    volume.setActive (instrument != nullptr);
    if (instrument != nullptr && ! volume.isDragging() && ! volumeDirty)
        volume.setValue (instrument->gainDb);

    const auto* sons = instrumentAt<inst::SonsInstrument> (slot);
    const inst::Knobs k = sons != nullptr ? sons->getKnobs() : inst::Knobs();
    const double values[numKnobs] { 0.0, k.cutoff, k.reso, k.attack, k.release, k.reverb, k.delay, k.vibrato };
    for (int i = 1; i < numKnobs; ++i)
    {
        knobs[(size_t) i].setActive (isSons);
        if (! knobs[(size_t) i].isDragging() && ! stateDirty)
            knobs[(size_t) i].setValue (values[i]);
    }
}

void PlayPage::applyKnobsToInstrument()
{
    if (auto* sons = instrumentAt<inst::SonsInstrument> (mainSlot()))
    {
        inst::Knobs k;
        k.cutoff = (float) knobs[1].getValue();
        k.reso = (float) knobs[2].getValue();
        k.attack = (float) knobs[3].getValue();
        k.release = (float) knobs[4].getValue();
        k.reverb = (float) knobs[5].getValue();
        k.delay = (float) knobs[6].getValue();
        k.vibrato = (float) knobs[7].getValue();
        sons->setKnobs (k);
        markDirty();
    }
}

void PlayPage::commitVolume()
{
    volumeDirty = false;
    const auto id = instrId;
    if (instrumentById (id) == nullptr)
        return;
    const auto db = (float) knobs[0].getValue();
    ctx.editor.apply (L"Volume do instrumento", [&] (tl::Project& p)
    {
        auto* i = tl::findInstrument (p, id);
        if (i == nullptr || std::abs (i->gainDb - db) < 0.01f)
            return false;
        i->gainDb = db;
        return true;
    });
}

// Estado do instrumento (som, kit, knobs) vai para o projeto pouco depois da última mudança (sem desfazer).
void PlayPage::markDirty()
{
    stateDirty = true;
    commitAt = juce::Time::getMillisecondCounter() + 500;
}

void PlayPage::flushDirty()
{
    if (! stateDirty)
        return;
    stateDirty = false;
    if (ctx.instrumentStateChanged)
        ctx.instrumentStateChanged (mainSlot(), padSlot());
}

// ---------------------------------------------------------------------------
// Sons
// ---------------------------------------------------------------------------

void PlayPage::chooseSound (int row)
{
    const auto& rows = sounds->getRows();
    if (! juce::isPositiveAndBelow (row, (int) rows.size()))
        return;
    const auto& id = rows[(size_t) row].id;
    const int slot = mainSlot();
    if (auto* s = instrumentAt<inst::SonsInstrument> (slot))
        s->setPreset (id);
    else if (auto* k = instrumentAt<inst::DrumKitInstrument> (slot))
    {
        for (int i = 0; i < 4; ++i)
            if (id == kitIds[i])
                k->setKit ((inst::Kit) i);
    }
    else
    {
        if (ctx.setStatus)
            ctx.setStatus (L"Carregando instrumento...", false);
        return;
    }
    markDirty();
    refresh();
}

void PlayPage::stepSound (int delta)
{
    const auto& rows = sounds->getRows();
    std::vector<int> selectable;
    int current = -1;
    for (int i = 0; i < (int) rows.size(); ++i)
        if (! rows[(size_t) i].header)
        {
            if (rows[(size_t) i].id == sounds->getSelectedId())
                current = (int) selectable.size();
            selectable.push_back (i);
        }
    if (selectable.empty())
        return;
    const int n = (int) selectable.size();
    const int next = ((current < 0 ? 0 : current + delta) % n + n) % n;
    chooseSound (selectable[(size_t) next]);
}

// ---------------------------------------------------------------------------
// Notas
// ---------------------------------------------------------------------------

void PlayPage::sendNote (int slot, int note, int velocity, bool on)
{
    if (slot >= 0)
        ctx.engine.pushTargetedNote (channelOf (slot), note, velocity, on);
}

void PlayPage::releaseHeld (const Held& h)
{
    const int slot = channelOfInstrument (h.instrId);   // instrumento apagado nesse meio tempo: nada a soltar
    if (slot < 0)
        return;
    for (int n : h.notes)
        sendNote (slot, n, 0, false);
}

void PlayPage::noteFromKeyboard (int note, bool on)
{
    if (on)
    {
        const int slot = mainSlot();
        const int played = play::playedNote (note, 0, transpose);
        mouseHeld = { instrId, { played }, note };
        sendNote (slot, played, currentVelocity(), true);
    }
    else
    {
        releaseHeld (mouseHeld);
        mouseHeld = {};
    }
}

void PlayPage::setSustain (bool on)
{
    sustainOn = on;
    sustainButton.setToggleState (on, juce::dontSendNotification);
    if (const int slot = mainSlot(); slot >= 0)
        ctx.engine.pushTargetedMessage (channelOf (slot), 0xB0, 64, on ? 127 : 0);
    updatePads();
}

void PlayPage::setOctave (int o)
{
    octave = juce::jlimit (play::minOctave, play::maxOctave, o);
    setSetting ("oitava", octave);
    octaveStepper->value.setText (octave > 0 ? "+" + juce::String (octave) : juce::String (octave), juce::dontSendNotification);
    octaveStepper->minus.setEnabled (octave > play::minOctave);
    octaveStepper->plus.setEnabled (octave < play::maxOctave);
    updateKeyboardRange();
}

void PlayPage::setTranspose (int t)
{
    transpose = juce::jlimit (play::minTranspose, play::maxTranspose, t);
    setSetting ("transpor", transpose);
    transposeStepper->value.setText (transpose > 0 ? "+" + juce::String (transpose) : juce::String (transpose), juce::dontSendNotification);
    transposeStepper->minus.setEnabled (transpose > play::minTranspose);
    transposeStepper->plus.setEnabled (transpose < play::maxTranspose);
}

void PlayPage::updateKeyboardRange()
{
    const auto [lo, hi] = play::keyboardRange (keyboardKeys, octave);
    keyboard.setRange (lo, hi);
}

int PlayPage::padNoteFor (int pad) const
{
    return inst::gmNoteFor (padSounds[(size_t) pad]);
}

void PlayPage::padDown (int pad, int velocityIn)
{
    if (! juce::isPositiveAndBelow (pad, play::numPads) || ! padHeld[(size_t) pad].notes.empty())
        return;
    padFlash[(size_t) pad] = 1.0f;

    if (padMode == PadMode::funcoes)
    {
        runFunction (pad);
        return;
    }

    Held h;
    int slot = -1;
    if (padMode == PadMode::bateria)
    {
        h.instrId = padsInstrId;
        slot = padSlot();
        if (const int note = padNoteFor (pad); note >= 0)
            h.notes.push_back (note);
    }
    else
    {
        h.instrId = instrId;
        slot = mainSlot();
        for (int n : play::chordForPad (pad, chordKey, chordMinor))
            h.notes.push_back (play::playedNote (n, octave, transpose));
    }
    if (slot < 0)
        return;
    const int base = velocityIn > 0 ? juce::jlimit (1, 127, velocityIn) : currentVelocity();
    const int velocity = padMode == PadMode::acordes ? play::chordVelocity (base) : base;
    for (int n : h.notes)
        sendNote (slot, n, velocity, true);
    padHeld[(size_t) pad] = std::move (h);
}

void PlayPage::padUp (int pad)
{
    if (! juce::isPositiveAndBelow (pad, play::numPads))
        return;
    auto& h = padHeld[(size_t) pad];
    releaseHeld (h);
    h = {};
}

void PlayPage::runFunction (int pad)
{
    switch (pad)
    {
        case 0: setOctave (octave - 1); break;
        case 1: setOctave (octave + 1); break;
        case 2: stepSound (-1); break;
        case 3: stepSound (1); break;
        case 4: setSustain (! sustainOn); break;
        case 5: ctx.transport.toggleRecord(); break;
        case 6: ctx.transport.togglePlay(); break;
        case 7: ctx.transport.setMetronomeOn (! (ctx.metronomeOn && ctx.metronomeOn())); break;
        default: break;
    }
    updatePads();
}

void PlayPage::choosePadSound (int pad)
{
    if (padMode != PadMode::bateria)
        return;
    juce::PopupMenu menu;
    std::vector<std::pair<juce::String, juce::PopupMenu>> groups;
    const auto& table = inst::drumTable();
    for (int i = 0; i < inst::numDrums; ++i)
    {
        const juce::String group (table[(size_t) i].group);
        auto it = std::find_if (groups.begin(), groups.end(), [&] (const auto& g) { return g.first == group; });
        if (it == groups.end())
            it = groups.insert (groups.end(), { group, juce::PopupMenu() });
        it->second.addItem (i + 1, juce::String (table[(size_t) i].name), true, padSounds[(size_t) pad] == table[(size_t) i].id);
    }
    for (auto& [name, sub] : groups)
        menu.addSubMenu (name, sub);

    juce::Component::SafePointer<PlayPage> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (pads[(size_t) pad].get()), [safe, pad] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        safe->padSounds[(size_t) pad] = inst::drumTable()[(size_t) (result - 1)].id;
        juce::StringArray all;
        for (const auto& s : safe->padSounds)
            all.add (s);
        safe->setSetting ("padSons", all.joinIntoString (","));
        safe->updatePads();
    });
}

void PlayPage::updatePads()
{
    for (int i = 0; i < play::numPads; ++i)
    {
        juce::String name;
        bool lit = false;
        switch (padMode)
        {
            case PadMode::bateria:
            {
                const int idx = inst::drumIndexFor (padSounds[(size_t) i]);
                name = idx >= 0 ? juce::String (inst::drumTable()[(size_t) idx].name) : juce::String();
                break;
            }
            case PadMode::acordes:
                name = play::chordName (i, chordKey, chordMinor);
                break;
            case PadMode::funcoes:
                name = functionNames[i];
                lit = (i == 4 && sustainOn)
                   || (i == 5 && ctx.engine.getTransportState() == TransportState::recording)
                   || (i == 6 && ctx.engine.getTransportState() == TransportState::playing)
                   || (i == 7 && ctx.metronomeOn && ctx.metronomeOn());
                break;
        }
        padLit[(size_t) i] = lit;
        pads[(size_t) i]->set (name, lit);
    }

    // kit do instrumento dos pads
    const auto* padInstr = instrumentById (padsInstrId);
    const bool drums = padInstr != nullptr && padInstr->plugin.path == builtin::bateria;
    if (drums)
    {
        const auto* kit = instrumentAt<inst::DrumKitInstrument> (padSlot());
        kitCombo.setSelectedId (kit != nullptr ? (int) kit->getKit() + 1 : 1, juce::dontSendNotification);   // sem carregar: o padrão (Acústico)
    }
    else
    {
        kitCombo.setSelectedId (0, juce::dontSendNotification);
    }
    kitCombo.setEnabled (drums);
}

// ---------------------------------------------------------------------------
// Teclado do PC e MIDI
// ---------------------------------------------------------------------------

bool PlayPage::handleKeyPressed (const juce::KeyPress& key)
{
    if (! isShowing())
        return false;
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    if (mods.isCtrlDown() || mods.isAltDown() || mods.isCommandDown() || (code & 0x10000) != 0)
        return false;

    const auto c = key.getTextCharacter();
    if (heldKeys.count (code) != 0 || padKeys.count (code) != 0)
        return true;   // repetição automática da tecla segurada

    if (const int semitone = play::pcKeyToSemitone (c); semitone >= 0)
    {
        const int base = play::pcBaseNote + semitone;
        const int slot = mainSlot();
        Held h { instrId, { play::playedNote (base, octave, transpose) }, base + octave * 12 };
        sendNote (slot, h.notes.front(), currentVelocity(), true);
        keyboard.setLit (h.litNote, true);
        heldKeys[code] = std::move (h);
        return true;
    }
    if (c >= '1' && c <= '8')
    {
        const int pad = (int) (c - '1');
        padKeys[code] = pad;
        padDown (pad);
        return true;
    }
    if (c == 'z' || c == 'Z' || c == 'x' || c == 'X')
    {
        setOctave (octave + (c == 'x' || c == 'X' ? 1 : -1));
        return true;
    }
    return false;
}

void PlayPage::handleKeyStateChanged()
{
    for (auto it = heldKeys.begin(); it != heldKeys.end();)
    {
        if (! juce::KeyPress::isKeyCurrentlyDown (it->first))
        {
            releaseHeld (it->second);
            keyboard.setLit (it->second.litNote, false);
            it = heldKeys.erase (it);
        }
        else
        {
            ++it;
        }
    }
    for (auto it = padKeys.begin(); it != padKeys.end();)
    {
        if (! juce::KeyPress::isKeyCurrentlyDown (it->first))
        {
            padUp (it->second);
            it = padKeys.erase (it);
        }
        else
        {
            ++it;
        }
    }
}

// Vale em qualquer tela: o instrumento da tela Tocar (sem ele, o primeiro instrumento MIDI desse dispositivo).
void PlayPage::handleController (int device, int cc, int value)
{
    if (cc < firstCc || cc >= firstCc + numKnobs || device <= 0 || ! ctx.midiDeviceOf)
        return;
    const auto* instrument = instrumentById (instrId);
    if (instrument == nullptr)
    {
        for (const auto& t : midiInstruments())
            if (const auto* candidate = instrumentById (t.id); candidate != nullptr && ctx.midiDeviceOf (*candidate) == device)
            {
                selectInstrument (t.id);
                instrument = instrumentById (instrId);
                break;
            }
    }
    if (instrument == nullptr || ctx.midiDeviceOf (*instrument) != device)
        return;
    if (! isShowing())
        updateKnobs();   // tela fechada: ativo/valores podem estar velhos (o timer não roda)
    auto& knob = knobs[(size_t) (cc - firstCc)];
    if (! knob.isActive() || knob.isDragging())
        return;
    knob.setNormalized ((double) juce::jlimit (0, 127, value) / 127.0, true);
    if (cc != firstCc)
        markDirty();
    ensureCommitTimer();
}

void PlayPage::ensureCommitTimer()
{
    if (! isTimerRunning())
        startTimerHz (30);
}

// Pads do Master25 (canal 10) nos pads da tela, no modo atual. A 1ª batida de cada nota liga ao próximo pad livre.
void PlayPage::handleMidiPad (int device, int channel, int note, int velocity)
{
    if (! isShowing() || ! padsFromMidi || channel != play::padsMidiChannel || device <= 0 || device != padsMidiDevice())
        return;
    int pad = -1;
    if (velocity > 0)
    {
        const auto before = padsMidi.size();
        pad = play::padForMidiNote (padsMidi, note);
        if (padsMidi.size() != before)
        {
            setSetting ("padsMidi", play::padsMidiToString (padsMidi));
            updatePadsMidiButtons();
        }
        else if (pad < 0 && ctx.setStatus)
        {
            ctx.setStatus (L"Pad do teclado MIDI ignorado: nota " + juce::String (note) + L" (os 8 pads já estão ligados; use Reaprender)", false);
        }
    }
    else
    {
        const auto it = std::find (padsMidi.begin(), padsMidi.end(), note);
        pad = it != padsMidi.end() ? (int) (it - padsMidi.begin()) : -1;
    }
    if (pad < 0)
        return;
    if (velocity > 0)
        padDown (pad, velocity);
    else
        padUp (pad);
}

int PlayPage::padsMidiDevice() const
{
    if (! ctx.midiDeviceOf)
        return -1;
    if (const auto* main = instrumentById (instrId))
        if (const int d = ctx.midiDeviceOf (*main); d > 0)
            return d;
    if (const auto* padInstr = instrumentById (padsInstrId))
        if (const int d = ctx.midiDeviceOf (*padInstr); d > 0)
            return d;
    return -1;
}

void PlayPage::updatePadsMidiMask()
{
    const bool active = isVisible() && padsFromMidi;
    const int device = active ? padsMidiDevice() : -1;
    // Todo instrumento MIDI desse dispositivo ignora as notas do canal 10 enquanto os pads as recebem.
    const auto& project = ctx.editor.project();
    std::array<bool, tl::maxInstruments> blocked {};
    for (int c = 0; device > 0 && c < juce::jmin ((int) project.instruments.size(), tl::maxInstruments); ++c)
    {
        const auto& inst = project.instruments[(size_t) c];
        if (inst.input.kind == tl::InputKind::midi && ctx.midiDeviceOf (inst) == device)
            blocked[(size_t) c] = true;
    }
    for (int c = 0; c < tl::maxInstruments; ++c)
        ctx.engine.setInstrumentBlockedNoteChannels (c, blocked[(size_t) c] ? (std::uint16_t) (1u << (play::padsMidiChannel - 1)) : (std::uint16_t) 0);
}

void PlayPage::updatePadsMidiButtons()
{
    juce::StringArray names;
    for (size_t i = 0; i < padsMidi.size(); ++i)
        names.add (juce::String ((int) i + 1) + "=" + play::noteName (padsMidi[i]));
    padsMidiButton.setTooltip (L"Pads do teclado MIDI do instrumento (canal 10) tocam estes pads, no modo atual; a 1ª batida de cada pad "
                               L"liga a nota ao próximo pad livre. Ligados, o instrumento não recebe essas notas direto.\n"
                               + (names.isEmpty() ? juce::String (L"Nenhum pad ligado ainda.") : names.joinIntoString (", ")));
    relearnButton.setEnabled (! padsMidi.empty());
}

void PlayPage::releaseAll()
{
    keyboard.releaseAll();
    for (auto& [code, h] : heldKeys)
    {
        releaseHeld (h);
        keyboard.setLit (h.litNote, false);
    }
    heldKeys.clear();
    for (int i = 0; i < play::numPads; ++i)
        padUp (i);
    padKeys.clear();
    if (sustainOn)
        setSustain (false);
}

// ---------------------------------------------------------------------------
// Timer, configurações
// ---------------------------------------------------------------------------

void PlayPage::timerCallback()
{
    if (! isVisible())
    {
        // Tela fechada: o timer só roda para salvar o que os knobs do teclado MIDI mexeram.
        const auto now = juce::Time::getMillisecondCounter();
        if ((stateDirty || volumeDirty) && (juce::int32) (now - commitAt) >= 0)
        {
            flushDirty();
            if (volumeDirty)
                commitVolume();
        }
        if (! stateDirty && ! volumeDirty)
            stopTimer();
        return;
    }

    handleKeyStateChanged();   // tecla solta com a janela sem foco (alt-tab, popup) nao chega por keyStateChanged

    for (int i = 0; i < play::numPads; ++i)
    {
        auto& f = padFlash[(size_t) i];
        if (f > 0.0f)
            f = padHeld[(size_t) i].notes.empty() || padMode == PadMode::funcoes ? juce::jmax (0.0f, f - 0.09f) : juce::jmax (0.35f, f - 0.05f);
        pads[(size_t) i]->setFlash (f);
    }

    const auto now = juce::Time::getMillisecondCounter();
    const bool dragging = std::any_of (knobs.begin(), knobs.end(), [] (const Knob& k) { return k.isDragging(); });
    if (! dragging && (stateDirty || volumeDirty) && (juce::int32) (now - commitAt) >= 0)
    {
        flushDirty();
        if (volumeDirty)
            commitVolume();
    }

    if (++refreshTicks >= 8)   // ~4x por segundo
    {
        refreshTicks = 0;
        refresh();
    }
}

int PlayPage::settingInt (const char* key, int fallback) const
{
    const auto v = ctx.settings.get ("tocar", key);
    return v.isVoid() ? fallback : (int) v;
}

void PlayPage::setSetting (const char* key, const juce::var& v)
{
    if (ctx.settings.get ("tocar", key) == v)
        return;
    ctx.settings.set ("tocar", key, v);
    ctx.settings.save();
}

// ---------------------------------------------------------------------------
// Layout e pintura
// ---------------------------------------------------------------------------

void PlayPage::paintHead (juce::Graphics& g, juce::Rectangle<int> panel, const char* icon, const juce::String& title) const
{
    theme::drawPanel (g, panel.toFloat());
    icons::draw (g, icon, { (float) panel.getX() + panelPad, (float) panel.getY() + 11.0f, 16.0f, 16.0f }, theme::muted);
    g.setColour (theme::text);
    g.setFont (theme::font (14.0f, theme::Weight::semibold).withExtraKerningFactor (-0.01f));
    g.drawText (title, panel.getX() + panelPad + 24, panel.getY() + 10, panel.getWidth() - 2 * panelPad - 24, 18, juce::Justification::centredLeft);
    g.setColour (theme::border);
    g.fillRect ((float) panel.getX() + 1.0f, (float) panel.getY() + 38.0f, (float) panel.getWidth() - 2.0f, 1.0f);
}

void PlayPage::paint (juce::Graphics& g)
{
    juce::String soundsTitle = "Sons";
    if (const auto* instrument = instrumentById (instrId))
    {
        const auto& path = instrument->plugin.path;
        soundsTitle = path == builtin::bateria ? juce::String ("Kits")
                    : path.isNotEmpty() && path != builtin::sons ? pluginDisplayName (path) : juce::String ("Sons");
    }
    paintHead (g, soundsPanel, "piano", soundsTitle);
    paintHead (g, knobsPanel, "sliders", "Knobs");
    paintHead (g, padsPanel, "target", "Pads");
    paintHead (g, keyboardPanel, "piano", "Teclado");

    // dica do teclado do PC, à esquerda do seletor de teclas
    g.setColour (theme::dim);
    g.setFont (theme::font (12.0f));
    const auto hint = keyboardSizeCombo.getBounds().withLeft (keyboardPanel.getX() + 140).withRight (keyboardSizeCombo.getX() - 12);
    g.drawText (L"PC: A–Ç notas · Z/X oitava · 1–8 pads", hint, juce::Justification::centredRight);
}

void PlayPage::layoutPadControls()
{
    const bool drums = padMode == PadMode::bateria, chords = padMode == PadMode::acordes;
    padInstrLabel.setVisible (drums && hasInstrument);
    padInstrCombo.setVisible (drums && hasInstrument);
    const auto* padInstr = instrumentById (padsInstrId);
    kitCombo.setVisible (drums && padInstr != nullptr && padInstr->plugin.path == builtin::bateria);   // kit só na Bateria Backbeat
    keyLabel.setVisible (chords);
    keyCombo.setVisible (chords);
    for (auto& b : scaleButtons)
        b.setVisible (chords);
}

void PlayPage::resized()
{
    auto area = getLocalBounds();

    // ---- topo: Instrumento [combo] aviso ----
    {
        auto row = area.removeFromTop (30);
        instrLabel.setBounds (row.removeFromLeft (84));
        instrCombo.setBounds (row.removeFromLeft (juce::jmin (240, row.getWidth())));
        row.removeFromLeft (14);
        auto labelW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (warnLabel.getFont(), warnLabel.getText())) + 12;
        warnLabel.setBounds (row.removeFromLeft (labelW));
        row.removeFromLeft (6);
        listenButton.setBounds (row.removeFromLeft (juce::jmin (row.getWidth(), 110)));

        auto none = getLocalBounds().removeFromTop (30);
        labelW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (noInstrLabel.getFont(), noInstrLabel.getText())) + 12;
        noInstrLabel.setBounds (none.removeFromLeft (labelW));
        none.removeFromLeft (8);
        createInstrButton.setBounds (none.removeFromLeft (juce::jmin (none.getWidth(), 210)));
    }
    area.removeFromTop (14);

    // ---- teclado embaixo; Sons à esquerda; Knobs e Pads à direita ----
    keyboardPanel = area.removeFromBottom (150);
    area.removeFromBottom (12);
    const int leftW = juce::jlimit (280, 340, area.getWidth() * 28 / 100);
    soundsPanel = area.removeFromLeft (leftW);
    area.removeFromLeft (12);
    knobsPanel = area.removeFromTop (134);
    area.removeFromTop (12);
    padsPanel = area;

    // ---- Sons ----
    {
        auto c = soundsPanel.reduced (panelPad, 0).withTrimmedTop (headHeight).withTrimmedBottom (12);
        auto row2 = c.removeFromBottom (28);
        c.removeFromBottom (6);
        auto row1 = c.removeFromBottom (28);
        c.removeFromBottom (8);

        const int half = (row2.getWidth() - 8) / 2;
        curveCombo.setBounds (row2.removeFromLeft (half));
        row2.removeFromLeft (8);
        sustainButton.setBounds (row2);

        for (auto [stepper, bounds] : { std::pair<Stepper*, juce::Rectangle<int>> { octaveStepper.get(), row1.removeFromLeft (half) },
                                        { transposeStepper.get(), row1.withTrimmedLeft (8) } })
        {
            auto r = bounds;
            stepper->name.setBounds (r.removeFromLeft (juce::jmin (54, r.getWidth() / 2)));
            stepper->minus.setBounds (r.removeFromLeft (24));
            stepper->plus.setBounds (r.removeFromRight (24));
            stepper->value.setBounds (r);
        }

        sounds->setBounds (c);
        pluginCaption.setBounds (c.removeFromTop (juce::jmin (c.getHeight(), 64)));
        openPluginButton.setBounds (c.removeFromTop (30).removeFromLeft (juce::jmin (c.getWidth(), 130)).translated (0, 4));
    }

    // ---- Knobs ----
    {
        auto c = knobsPanel.reduced (panelPad, 0).withTrimmedTop (headHeight - 4).withTrimmedBottom (8);
        const int w = c.getWidth() / numKnobs;
        for (auto& k : knobs)
            k.setBounds (c.removeFromLeft (w));
    }

    // ---- Pads ----
    {
        auto c = padsPanel.reduced (panelPad, 0).withTrimmedTop (headHeight).withTrimmedBottom (12);
        auto row = c.removeFromTop (28);
        for (auto& b : modeButtons)
        {
            b.setBounds (row.removeFromLeft (76));
            row.removeFromLeft (6);
        }
        row.removeFromLeft (10);
        // opções do modo, à direita da fileira
        auto opts = row;
        const int labelW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (padInstrLabel.getFont(), padInstrLabel.getText())) + 6;
        padInstrLabel.setBounds (opts.removeFromLeft (labelW));
        padInstrCombo.setBounds (opts.removeFromLeft (juce::jmin (160, juce::jmax (60, opts.getWidth() - 110))));
        opts.removeFromLeft (6);
        kitCombo.setBounds (opts.removeFromLeft (juce::jmin (104, opts.getWidth())));

        auto o2 = row;
        keyLabel.setBounds (o2.removeFromLeft (32));
        keyCombo.setBounds (o2.removeFromLeft (64));
        o2.removeFromLeft (10);
        scaleButtons[0].setBounds (o2.removeFromLeft (64));
        o2.removeFromLeft (6);
        scaleButtons[1].setBounds (o2.removeFromLeft (64));

        c.removeFromTop (8);
        const int gap = 8;
        const int pw = (c.getWidth() - 3 * gap) / 4, ph = (c.getHeight() - gap) / 2;
        for (int i = 0; i < play::numPads; ++i)
            pads[(size_t) i]->setBounds (c.getX() + (i % 4) * (pw + gap), c.getY() + (i / 4) * (ph + gap), pw, ph);
    }

    // pads do teclado MIDI: no título do painel, à direita
    {
        auto head = juce::Rectangle<int> (padsPanel.getX(), padsPanel.getY() + 7, padsPanel.getWidth() - panelPad, 26);
        padsMidiButton.setBounds (head.removeFromRight (168));
        head.removeFromRight (6);
        relearnButton.setBounds (head.removeFromRight (96));
    }

    // ---- Teclado ----
    keyboardSizeCombo.setBounds (keyboardPanel.getRight() - panelPad - 112, keyboardPanel.getY() + 7, 112, 26);
    keyboard.setBounds (keyboardPanel.reduced (panelPad, 0).withTrimmedTop (headHeight).withTrimmedBottom (14));
}

} // namespace bb
