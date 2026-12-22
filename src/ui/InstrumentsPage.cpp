#include "ui/InstrumentsPage.h"

#include "capture/AppCaptures.h"
#include "engine/MidiInputRouter.h"
#include "engine/PluginHost.h"
#include "instruments/DrumKitInstrument.h"
#include "instruments/SonsInstrument.h"
#include "instruments/SynthPresets.h"
#include "rec/MixExporter.h"
#include "ui/Icons.h"
#include "ui/ShellModel.h"
#include "ui/Theme.h"
#include "util/BuiltinIds.h"

namespace bb
{
namespace
{
    constexpr int toolbarH = 52, cardGap = 12, drumH = 118;

    // Ids dos menus. Entrada: MIDI / interface / programa. Instrumento e efeito: acima, em faixas separadas.
    enum { midiPc = 1, midiBase = 100, monoBase = 200, pairBase = 300, appBase = 400, audioSetup = 498, otherApp = 499 };
    enum { pluginNone = 28001, pluginFile = 28002, folderAdd = 28003, kitBase = 29000, builtinFxBase = 29100, vstBase = 40000, folderRemoveBase = 60000 };

    const wchar_t* const kitLabels[] { L"Acústico", L"Eletrônico", L"808", L"Lo-fi" };

    float dbToGain (double db) { return mixexport::dbToGain (db); }

    juce::String shortName (const juce::File& f) { return f.getFileNameWithoutExtension(); }

    // Submenus de entrada (MIDI, interface, programa), os mesmos no "Adicionar instrumento" e no botão de entrada.
    void addInputItems (juce::PopupMenu& menu, const tl::InstrumentInput* current, const juce::Array<juce::MidiDeviceInfo>& devices,
                        const juce::StringArray& names, const juce::StringArray& apps, const juce::String& audioDevice)
    {
        const bool midiCurrent = current != nullptr && current->kind == tl::InputKind::midi;
        juce::PopupMenu midi;
        bool found = false;
        for (int i = 0; i < juce::jmin (devices.size(), monoBase - midiBase); ++i)
        {
            const bool tick = midiCurrent && devices[i].identifier == current->midiInput;
            found = found || tick;
            midi.addItem (midiBase + i, devices[i].name, true, tick);
        }
        if (midiCurrent && current->midiInput.isNotEmpty() && current->midiInput != "pc" && ! found)
            midi.addItem (-1, midiInputCaption (tl::sourceOf (*current)) + L" (desconectado)", false, true);
        if (midi.getNumItems() > 0)
            midi.addSeparator();
        midi.addItem (midiPc, L"Teclado do PC e pads", true, midiCurrent && current->midiInput == "pc");
        menu.addSubMenu (L"MIDI", midi);

        const bool audioCurrent = current != nullptr && current->kind == tl::InputKind::audio;
        juce::PopupMenu inputs;
        if (audioDevice.isNotEmpty())
            inputs.addSectionHeader (audioDevice);
        for (int c = 0; c < juce::jmin (names.size(), pairBase - monoBase); ++c)
            if (names[c].isNotEmpty())
                inputs.addItem (monoBase + c, L"Entrada " + juce::String (c + 1) + " · " + names[c], true,
                                audioCurrent && current->left == c && current->right < 0);
        bool firstPair = true;
        for (int c = 0; c + 1 < juce::jmin (names.size(), appBase - pairBase); c += 2)
            if (names[c].isNotEmpty() && names[c + 1].isNotEmpty())
            {
                if (std::exchange (firstPair, false) && inputs.getNumItems() > 0)
                    inputs.addSeparator();
                inputs.addItem (pairBase + c, L"Entrada " + juce::String (c + 1) + "+" + juce::String (c + 2) + " · " + names[c]
                                                  + " / " + names[c + 1], true,
                                audioCurrent && current->left == c && current->right == c + 1);
            }
        if (inputs.getNumItems() == 0)
            inputs.addItem (-1, L"Nenhum canal de entrada ativo", false);
        // Microfone ou interface: o dispositivo de entrada é um só e se escolhe nas configurações de áudio.
        inputs.addSeparator();
        inputs.addItem (audioSetup, L"Escolher microfone ou interface...");
        menu.addSubMenu (L"Entrada de áudio (microfone, interface)", inputs);

        juce::PopupMenu programs;
        for (int i = 0; i < juce::jmin (apps.size(), otherApp - appBase); ++i)
            programs.addItem (appBase + i, apps[i], true,
                              current != nullptr && current->kind == tl::InputKind::app && current->appExe == apps[i]);
        if (! apps.isEmpty())
            programs.addSeparator();
        programs.addItem (otherApp, L"Outro...");
        menu.addSubMenu (L"Programa", programs);
    }
}

struct InstrumentsPage::InputChoice
{
    int id = 0;
    juce::Array<juce::MidiDeviceInfo> devices;
    juce::StringArray apps;
};

// Conteúdo rolável: os cartões empilhados.
class InstrumentsPage::List final : public juce::Component
{
public:
    void layout (int width, const std::vector<std::unique_ptr<InstrumentCard>>& cards, const std::vector<int>& heights)
    {
        int y = 0;
        for (size_t i = 0; i < cards.size(); ++i)
        {
            cards[i]->setBounds (0, y, width, heights[i]);
            y += heights[i] + cardGap;
        }
        setSize (width, juce::jmax (0, y - cardGap));
    }
};

InstrumentsPage::InstrumentsPage (InstrumentsContext c)
    : ctx (std::move (c)), list (std::make_unique<List>()), selection (ctx.initialSelection)
{
    theme::header (titleLabel, L"Instrumentos");
    infoLabel.setFont (theme::font (12.0f));
    infoLabel.setColour (juce::Label::textColourId, theme::dim);

    addButton.getProperties().set ("variant", "primary");
    addButton.getProperties().set ("icon", "plus");
    addButton.setTooltip (L"Adicionar um instrumento: MIDI (teclado, pads), entrada da interface ou programa");
    refreshButton.getProperties().set ("icon", "repeat");
    refreshButton.setTooltip (L"Procura de novo os dispositivos MIDI e os perfis de mapeamento");
    panicButton.getProperties().set ("icon", "zap");
    panicButton.setTooltip (L"Para todas as notas que estiverem soando");
    addButton.onClick = [this] { showAddMenu(); };
    refreshButton.onClick = [this] { if (ctx.refreshMidi) ctx.refreshMidi(); };
    panicButton.onClick = [this]
    {
        if (ctx.panic)
            ctx.panic();
    };

    viewport.setViewedComponent (list.get(), false);
    viewport.setScrollBarsShown (true, false);
    viewport.setScrollBarThickness (8);
    viewport.setWantsKeyboardFocus (false);

    theme::header (drumHeader, L"Bateria");
    noteLabel.setFont (theme::font (26.0f, theme::Weight::semibold));
    noteLabel.setText ("bata num pad", juce::dontSendNotification);
    noteLabel.setColour (juce::Label::textColourId, theme::muted);
    theme::body (noteDetail);
    theme::caption (otherLabel, {});
    theme::caption (timingLabel, L"Tempo das notas");
    theme::lbl (padsLabel, L"Testar pads");
    timingCombo.addItem (L"Menor latência", 1);
    timingCombo.addItem (L"Ritmo estável (+1 buffer)", 2);
    timingCombo.setTooltip (L"Menor latência: a nota toca no próximo bloco. Ritmo estável: espera um buffer para o tempo ficar regular.");
    timingCombo.onChange = [this]
    {
        if (ctx.setMidiTiming)
            ctx.setMidiTiming (juce::jlimit (0, 1, timingCombo.getSelectedId() - 1));
    };

    for (auto* comp : std::initializer_list<juce::Component*> {
             &titleLabel, &infoLabel, &addButton, &refreshButton, &panicButton, &viewport,
             &drumHeader, &noteLabel, &noteDetail, &otherLabel, &timingLabel, &padsLabel, &timingCombo })
        addAndMakeVisible (comp);
    for (auto* l : { &drumHeader, &noteLabel, &noteDetail, &otherLabel, &timingLabel, &padsLabel })
        l->setInterceptsMouseClicks (false, false);

    refresh();
}

InstrumentsPage::~InstrumentsPage()
{
    viewport.setViewedComponent (nullptr, false);
}

void InstrumentsPage::setMidiTimingChoice (int mode)
{
    timingCombo.setSelectedId (1 + juce::jlimit (0, 1, mode), juce::dontSendNotification);
}

// ---------------------------------------------------------------------------
// Modelo
// ---------------------------------------------------------------------------

int InstrumentsPage::indexOf (const juce::String& id) const
{
    const auto& p = ctx.editor.project();
    for (int i = 0; i < (int) p.instruments.size() && i < tl::maxInstruments; ++i)
        if (p.instruments[(size_t) i].id == id)
            return i;
    return -1;
}

const tl::Instrument* InstrumentsPage::find (const juce::String& id) const
{
    return tl::findInstrument (ctx.editor.project(), id);
}

juce::String InstrumentsPage::selectedId() const
{
    if (find (selection) != nullptr)
        return selection;
    const auto& p = ctx.editor.project();
    return p.instruments.empty() ? juce::String() : p.instruments.front().id;
}

void InstrumentsPage::select (const juce::String& id)
{
    const bool changedNow = selectedId() != id;
    selection = id;
    if (changedNow && ctx.selected)
        ctx.selected (id);
    refresh();
}

InstrumentCardView InstrumentsPage::makeView (const tl::Instrument& inst, int index, const juce::StringArray& names) const
{
    InstrumentCardView v;
    const auto source = tl::sourceOf (inst.input);
    v.id = inst.id;
    v.name = inst.name;
    v.colour = tl::sourceColour (source.kind);
    v.midi = inst.input.kind == tl::InputKind::midi;
    v.inputText = inputCaption (inst.input, names);

    const bool midiOpen = ctx.preview || ! ctx.midiOpen || ctx.midiOpen (inst.input.midiInput);
    const bool capturing = ctx.preview || (ctx.appCapturing && ctx.appCapturing (inst.input.appExe));
    v.inputAvailable = sourceAvailable (source, names, capturing, true, midiOpen);
    if (! v.inputAvailable)
        v.inputTip = inst.input.kind == tl::InputKind::midi ? L"Entrada MIDI desconectada (ligue e clique em Atualizar)"
                   : inst.input.kind == tl::InputKind::app ? L"Programa sem captura ativa"
                                                           : juce::String (L"Canal desligado ou inexistente no dispositivo atual (Configurações de áudio)");

    const auto pluginName = [&] (int fxIndex, const juce::String& path)
    {
        if (path.isEmpty())
            return juce::String();
        return ctx.preview ? pluginDisplayName (path)
                           : (ctx.rack.pluginName (inst.id, fxIndex).isNotEmpty() ? ctx.rack.pluginName (inst.id, fxIndex)
                                                                                  : pluginDisplayName (path));
    };

    if (v.midi)
    {
        const auto& path = inst.plugin.path;
        auto text = pluginName (-1, path);
        if (text.isEmpty())
            text = L"Nenhum instrumento";
        else if (path == builtin::sons && ! ctx.preview)
        {
            if (const auto* preset = inst::findPreset (currentSonsPreset (inst.id)))
                text << L" · " << preset->name;
        }
        else if (path == builtin::bateria && ! ctx.preview)
        {
            if (const auto* kit = dynamic_cast<inst::DrumKitInstrument*> (ctx.engine.getInstrumentPlugin (index)))
                text << L" · " << kitLabels[juce::jlimit (0, 3, (int) kit->getKit())];
        }
        v.pluginText = text;
        v.pluginLoaded = ! ctx.preview && ctx.rack.isLoaded (inst.id);
        const auto error = ctx.preview ? juce::String() : ctx.rack.loadError (inst.id);
        v.pluginError = error.isNotEmpty();
        v.pluginTip = error.isNotEmpty() ? error
                    : (path.isNotEmpty() && ! ctx.preview && ! v.pluginLoaded) ? L"Carregando " + pluginDisplayName (path) + "..."
                    : juce::String();
        const auto kind = path.isNotEmpty() ? ctx.rack.kindOf (path) : InstrumentRack::PluginKind::unknown;
        if (kind == InstrumentRack::PluginKind::effect)
            v.pluginTip = (v.pluginTip.isNotEmpty() ? v.pluginTip + "\n" : juce::String()) + L"Esse plugin é de efeito: um instrumento costuma ser outro.";

        v.showProfile = tl::usesProfile (inst);
        const auto profileNames = ctx.profileNames ? ctx.profileNames() : juce::StringArray();
        v.profileMissing = inst.profile.isNotEmpty() && ! profileNames.contains (inst.profile);
        v.profileText = inst.profile.isEmpty() ? juce::String (L"Nenhum (notas como chegam)")
                      : v.profileMissing ? inst.profile + L" (perfil ausente)" : inst.profile;
        v.canMap = inst.profile.isNotEmpty() && ! v.profileMissing;
    }

    for (int i = 0; i < (int) inst.effects.size() && i < tl::maxEffects; ++i)
    {
        InstrumentCardView::Effect fx;
        const auto& ref = inst.effects[(size_t) i];
        fx.name = pluginName (i, ref.path);
        if (fx.name.isEmpty())
            fx.name = L"(sem plugin)";
        fx.bypass = ref.bypass;
        const auto error = ctx.preview ? juce::String() : ctx.rack.loadError (inst.id, i);
        fx.error = error.isNotEmpty();
        fx.tip = error;
        if (! ctx.preview && error.isEmpty() && ! ctx.rack.isLoaded (inst.id, i))
            fx.tip = L"Carregando " + pluginDisplayName (ref.path) + "...";
        v.effects.push_back (std::move (fx));
    }
    v.canAddEffect = (int) inst.effects.size() < tl::maxEffects;
    v.gainDb = inst.gainDb;
    v.pan = inst.pan;
    v.monitor = inst.monitor;
    v.canMonitor = source.canMonitor();
    v.selected = inst.id == selectedId();
    v.canMoveUp = index > 0;
    v.canMoveDown = index + 1 < (int) ctx.editor.project().instruments.size();
    v.structureLocked = (ctx.transportIdle && ! ctx.transportIdle()) || (ctx.recordingLocked && ctx.recordingLocked());   // inclui take do looper
    v.profileLocked = ctx.recordingLocked && ctx.recordingLocked();
    return v;
}

void InstrumentsPage::rebuildCards()
{
    const auto& p = ctx.editor.project();
    const int count = juce::jmin ((int) p.instruments.size(), tl::maxInstruments);
    cards.clear();
    cardIds.clear();
    for (int i = 0; i < count; ++i)
    {
        auto card = std::make_unique<InstrumentCard>();
        auto* c = card.get();
        const auto idOf = [this, i] { return i < (int) cardIds.size() ? cardIds[(size_t) i] : juce::String(); };
        c->onSelect       = [this, idOf] { select (idOf()); };
        c->onRename       = [this, idOf] (const juce::String& name) { renameInstrument (idOf(), name); };
        c->onRemove       = [this, idOf] { askRemove (idOf()); };
        c->onMoveUp       = [this, idOf] { moveInstrument (idOf(), -1); };
        c->onMoveDown     = [this, idOf] { moveInstrument (idOf(), +1); };
        c->onInputMenu    = [this, idOf] (juce::Component& t) { showInputMenu (idOf(), t); };
        c->onPluginMenu   = [this, idOf] (juce::Component& t) { showPluginMenu (idOf(), t); };
        c->onOpenPlugin   = [this, idOf] { ctx.rack.openWindow (idOf()); };
        c->onProfileMenu  = [this, idOf] (juce::Component& t) { showProfileMenu (idOf(), t); };
        c->onMapping      = [this, idOf]
        {
            select (idOf());
            if (ctx.openMapping)
                ctx.openMapping (idOf());
        };
        c->onAddEffect    = [this, idOf] (juce::Component& t) { showEffectMenu (idOf(), t); };
        c->onEffectToggle = [this, idOf] (int k) { toggleEffect (idOf(), k); };
        c->onEffectOpen   = [this, idOf] (int k) { ctx.rack.openWindow (idOf(), k); };
        c->onEffectRemove = [this, idOf] (int k) { removeEffect (idOf(), k); };
        c->onEffectMove   = [this, idOf] (int k, int d) { moveEffect (idOf(), k, d); };
        c->onMonitor      = [this, idOf] { toggleMonitor (idOf()); };
        c->onGainPreview  = [this, idOf] (double db) { ctx.engine.setInstrumentGain (indexOf (idOf()), dbToGain (db)); };
        c->onPanPreview   = [this, idOf] (float pan) { ctx.engine.setInstrumentPan (indexOf (idOf()), pan); };
        c->onPanCommit    = [this, idOf] (float pan)
        {
            const auto instrumentId = idOf();
            ctx.editor.apply (L"Pan do instrumento", [&] (tl::Project& p)
            {
                auto* i = tl::findInstrument (p, instrumentId);
                return i != nullptr && i->pan != pan && (i->pan = pan, true);
            });
        };
        c->onGainCommit   = [this, idOf, c] { commitGain (idOf(), c->getGainDb()); };
        list->addAndMakeVisible (*card);
        cards.push_back (std::move (card));
        cardIds.push_back (p.instruments[(size_t) i].id);
    }
}

void InstrumentsPage::refresh()
{
    if (! isVisible())
        return;

    const auto& p = ctx.editor.project();
    const int count = juce::jmin ((int) p.instruments.size(), tl::maxInstruments);
    const auto names = ctx.inputNames ? ctx.inputNames() : juce::StringArray();   // uma vez por refresh
    if ((int) cards.size() != count)
        rebuildCards();
    for (int i = 0; i < count; ++i)
    {
        cardIds[(size_t) i] = p.instruments[(size_t) i].id;
        cards[(size_t) i]->update (makeView (p.instruments[(size_t) i], i, names));
    }
    infoLabel.setText (instrumentCountText (count), juce::dontSendNotification);
    const bool idle = (! ctx.transportIdle || ctx.transportIdle()) && ! (ctx.recordingLocked && ctx.recordingLocked());
    addButton.setEnabled (idle && count < tl::maxInstruments);
    addButton.setTooltip (! idle ? juce::String (L"Pare a reprodução, a gravação ou o take do looper para adicionar")
                          : count >= tl::maxInstruments ? juce::String (L"Limite de 16 instrumentos")
                          : juce::String (L"Adicionar um instrumento: MIDI (teclado, pads), entrada da interface ou programa"));
    updateDrumArea();
    layoutAll();
    repaint();
}

void InstrumentsPage::updateDrumArea()
{
    const auto* sel = find (selectedId());
    const bool drum = sel != nullptr && tl::isDrumInstrument (*sel);
    if (drum != drumVisible)
    {
        drumVisible = drum;
        resized();
    }
    for (auto* c : std::initializer_list<juce::Component*> { &drumHeader, &noteLabel, &noteDetail, &otherLabel, &timingLabel,
                                                              &padsLabel, &timingCombo })
        c->setVisible (drumVisible);
    if (! drumVisible || sel == nullptr)
    {
        padButtons.clear();
        padsSignature = {};
        return;
    }

    drumHeader.setText (sel->name + L" · pads e teclas", juce::dontSendNotification);

    // Pads de teste: as peças de sempre (bumbo, caixa, chimbal, tom, prato) se o catálogo do plugin as tem; senão a primeira
    // peça de cada grupo. As notas vão direto ao instrumento, sem o perfil.
    const auto catalog = ctx.rack.catalogFor (sel->plugin.path);
    std::vector<std::pair<juce::String, int>> pads;   // rótulo, nota
    for (const int note : { 36, 38, 42, 46, 45, 49 })
        if (const auto* piece = catalog.find (note))
            pads.emplace_back (piece->name, note);
    if (pads.size() < 3)
    {
        pads.clear();
        for (const auto& group : catalog.groupsInOrder())
        {
            if ((int) pads.size() >= 6)
                break;
            for (const auto& piece : catalog.getPieces())
                if (piece.group == group)
                {
                    pads.emplace_back (group, piece.note);
                    break;
                }
        }
    }
    juce::String signature = sel->id;
    for (const auto& [group, note] : pads)
        signature << "|" << group << ":" << note;
    if (signature == padsSignature)
        return;
    padsSignature = signature;
    padButtons.clear();
    for (const auto& [group, note] : pads)
    {
        auto b = std::make_unique<juce::TextButton> (group);
        b->setWantsKeyboardFocus (false);
        b->setTooltip (L"Toca " + catalog.nameFor (note) + L" (nota " + juce::String (note) + L") no instrumento escolhido");
        b->onClick = [this, note = note]
        {
            const auto* s = find (selectedId());
            if (s != nullptr && ! s->monitor && ctx.setStatus)
                ctx.setStatus (L"Ligue \"Ouvir\" no instrumento para escutar o teste.", false);
            ctx.engine.auditionNote (note, 100, true);
            ctx.engine.auditionNote (note, 0, false);
        };
        addAndMakeVisible (*b);
        padButtons.push_back (std::move (b));
    }
    resized();
}

void InstrumentsPage::tick()
{
    if (! isVisible())
        return;
    const bool recLocked = ctx.recordingLocked && ctx.recordingLocked();   // gravando ou take do looper
    const bool locked = (ctx.transportIdle && ! ctx.transportIdle()) || recLocked;
    if (locked != lastLocked || recLocked != lastRecordingLocked)   // tocar/gravar: trava ou destrava os controles
    {
        lastLocked = locked;
        lastRecordingLocked = recLocked;
        refresh();
    }
    for (size_t i = 0; i < cards.size(); ++i)
    {
        const float peak = ctx.engine.takeInstrumentPeak ((int) i);
        cards[i]->setPeak (peak, peak >= 1.0f);
    }
    noteFlash = juce::jmax (0.0f, noteFlash - 0.06f);
    noteLabel.setColour (juce::Label::textColourId, theme::muted.interpolatedWith (theme::accent, noteFlash).withAlpha (1.0f));
}

void InstrumentsPage::noteHit (const juce::String& title, const juce::String& detail)
{
    noteLabel.setText (title, juce::dontSendNotification);
    noteDetail.setText (detail, juce::dontSendNotification);
    noteFlash = 1.0f;
}

void InstrumentsPage::setOtherInfo (const juce::String& text)
{
    otherLabel.setText (text, juce::dontSendNotification);
}

// ---------------------------------------------------------------------------
// Layout e pintura
// ---------------------------------------------------------------------------

void InstrumentsPage::layoutAll()
{
    const auto& p = ctx.editor.project();
    std::vector<int> heights;
    for (size_t i = 0; i < cards.size() && i < p.instruments.size(); ++i)
        heights.push_back (InstrumentCard::heightFor ((int) p.instruments[i].effects.size(),
                                                      p.instruments[i].input.kind == tl::InputKind::midi));
    heights.resize (cards.size(), 0);
    list->layout (viewport.getMaximumVisibleWidth(), cards, heights);
}

void InstrumentsPage::resized()
{
    auto area = getLocalBounds();

    toolbarArea = area.removeFromTop (toolbarH);
    {
        auto bar = toolbarArea.reduced (0, 11);
        for (auto* b : { &panicButton, &refreshButton, &addButton })
        {
            const auto font = b->getLookAndFeel().getTextButtonFont (*b, 30);
            const int w = juce::roundToInt (juce::GlyphArrangement::getStringWidth (font, b->getButtonText())) + 21 + 24;
            b->setBounds (bar.removeFromRight (w));
            bar.removeFromRight (8);
        }
        const int titleW = juce::roundToInt (juce::GlyphArrangement::getStringWidth (titleLabel.getFont(), titleLabel.getText())) + 10;
        titleLabel.setBounds (bar.removeFromLeft (titleW));
        infoLabel.setBounds (bar.withTrimmedLeft (4));
    }
    area.removeFromTop (4);

    if (drumVisible)
    {
        drumArea = area.removeFromBottom (drumH);
        area.removeFromBottom (12);

        auto inner = drumArea.reduced (16, 10);
        auto head = inner.removeFromTop (18);
        drumHeader.setBounds (head.withTrimmedLeft (24));
        inner.removeFromTop (8);
        auto left = inner.removeFromLeft (inner.getWidth() * 11 / 20);
        inner.removeFromLeft (24);
        noteLabel.setBounds (left.removeFromTop (36));
        noteDetail.setBounds (left.removeFromTop (20));
        otherLabel.setBounds (left.removeFromTop (18));

        auto row = inner.removeFromTop (28);
        timingLabel.setBounds (row.removeFromLeft (120));
        timingCombo.setBounds (row.removeFromLeft (juce::jmin (230, row.getWidth())));
        inner.removeFromTop (6);
        padsLabel.setBounds (inner.removeFromTop (16));
        inner.removeFromTop (4);
        auto pads = inner.removeFromTop (28);
        const int n = juce::jmax (1, (int) padButtons.size());
        const int w = juce::jmin (112, (pads.getWidth() - 6 * (n - 1)) / n);
        for (auto& b : padButtons)
        {
            b->setBounds (pads.removeFromLeft (w));
            pads.removeFromLeft (6);
        }
    }
    else
    {
        drumArea = {};
    }

    viewport.setBounds (area);
    layoutAll();
}

void InstrumentsPage::paint (juce::Graphics& g)
{
    if (cards.empty())
    {
        auto r = viewport.getBounds().withSizeKeepingCentre (560, 90);
        g.setColour (theme::muted);
        g.setFont (theme::font (15.0f, theme::Weight::semibold));
        g.drawText (L"Nenhum instrumento", r.removeFromTop (28), juce::Justification::centred);
        g.setColour (theme::dim);
        g.setFont (theme::font (12.5f));
        g.drawFittedText (L"Adicione o teclado, a bateria eletrônica, a guitarra na interface ou um programa. "
                          L"Cada um tem a própria cadeia de plugins e efeitos.", r, juce::Justification::centredTop, 3);
    }

    if (drumVisible)
    {
        const auto panel = drumArea.toFloat();
        theme::drawPanel (g, panel);
        const auto h = drumHeader.getBounds().toFloat();
        icons::draw (g, "drum", { h.getX() - 24.0f, h.getCentreY() - 8.0f, 16.0f, 16.0f }, theme::muted);
        g.setColour (theme::border);
        g.fillRect (panel.getX() + 1.0f, h.getBottom() + 10.0f, panel.getWidth() - 2.0f, 1.0f);
    }
}

// ---------------------------------------------------------------------------
// Instrumentos
// ---------------------------------------------------------------------------

bool InstrumentsPage::requireIdle (const juce::String& what)
{
    if ((! ctx.transportIdle || ctx.transportIdle()) && ! (ctx.recordingLocked && ctx.recordingLocked()))
        return true;
    if (ctx.setStatus)
        ctx.setStatus (L"Pare a reprodução, a gravação ou o take do looper para " + what + ".", true);
    return false;
}

void InstrumentsPage::showAddMenu()
{
    if (! requireIdle (L"adicionar um instrumento"))
        return;
    InputChoice choice;
    choice.devices = ctx.midiDevices ? ctx.midiDevices() : juce::Array<juce::MidiDeviceInfo>();
    choice.apps = listRunningApps();
    juce::PopupMenu menu;
    addInputItems (menu, nullptr, choice.devices, ctx.inputNames ? ctx.inputNames() : juce::StringArray(), choice.apps,
                   ctx.inputDeviceName ? ctx.inputDeviceName() : juce::String());

    juce::Component::SafePointer<InstrumentsPage> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&addButton), [safe, choice] (int id)
    {
        if (safe == nullptr || id <= 0)
            return;
        auto c = choice;
        c.id = id;
        safe->chooseInput (c, [safe] (const tl::InstrumentInput& in) { if (safe != nullptr) safe->addInstrument (in); });
    });
}

void InstrumentsPage::chooseInput (const InputChoice& c, std::function<void (const tl::InstrumentInput&)> onChosen)
{
    tl::InstrumentInput in;
    if (c.id == midiPc)
    {
        in.kind = tl::InputKind::midi;
        in.midiInput = "pc";
    }
    else if (c.id >= midiBase && c.id < monoBase)
    {
        if (! juce::isPositiveAndBelow (c.id - midiBase, c.devices.size()))
            return;
        in.kind = tl::InputKind::midi;
        in.midiInput = c.devices[c.id - midiBase].identifier;
        in.midiInputName = c.devices[c.id - midiBase].name;
    }
    else if (c.id >= monoBase && c.id < pairBase)
    {
        in.kind = tl::InputKind::audio;
        in.left = c.id - monoBase;
    }
    else if (c.id >= pairBase && c.id < appBase)
    {
        in.kind = tl::InputKind::audio;
        in.left = c.id - pairBase;
        in.right = in.left + 1;
    }
    else if (c.id >= appBase && c.id < otherApp)
    {
        if (! juce::isPositiveAndBelow (c.id - appBase, c.apps.size()))
            return;
        in.kind = tl::InputKind::app;
        in.appExe = c.apps[c.id - appBase];
    }
    else if (c.id == audioSetup)
    {
        if (ctx.showAudioSettings)
            ctx.showAudioSettings();
        return;
    }
    else if (c.id == otherApp)
    {
        if (ctx.askApp)
            ctx.askApp ([onChosen] (const juce::String& exe)
            {
                tl::InstrumentInput app;
                app.kind = tl::InputKind::app;
                app.appExe = exe;
                onChosen (app);
            });
        return;
    }
    else
    {
        return;
    }
    onChosen (in);
}

void InstrumentsPage::addInstrument (const tl::InstrumentInput& in)
{
    if (! requireIdle (L"adicionar um instrumento") || ! ctx.ensureProject || ! ctx.ensureProject())
        return;
    juce::String id;
    const auto trackId = ctx.takeTrackForNew ? ctx.takeTrackForNew() : juce::String();
    const bool ok = ctx.editor.apply (L"Novo instrumento", [&] (tl::Project& p)   // criar e atribuir à faixa: um passo só
    {
        id = tl::addInstrument (p, in, uniqueInstrumentName (p, tl::instrumentDefaultName (in)));
        if (id.isNotEmpty() && trackId.isNotEmpty())
            tl::setTrackInstrument (p, trackId, id);
        return id.isNotEmpty();
    });
    if (! ok)
    {
        if (ctx.setStatus)
            ctx.setStatus (L"Limite de " + juce::String (tl::maxInstruments) + L" instrumentos: remova um para criar outro.", true);
        return;
    }
    ctx.editor.dispatchPendingMessages();   // abre a entrada agora
    select (id);
    if (ctx.setStatus)
        ctx.setStatus (in.kind == tl::InputKind::midi ? L"Instrumento criado: escolha o instrumento (plugin) e ligue Ouvir."
                                                      : juce::String (L"Instrumento criado: ligue Ouvir para escutar a entrada."), false);
}

void InstrumentsPage::askRemove (const juce::String& id)
{
    if (! requireIdle (L"remover um instrumento"))
        return;
    const auto* inst = find (id);
    if (inst == nullptr)
        return;
    const auto users = instrumentUsers (ctx.editor.project(), id, ctx.loopUsers ? ctx.loopUsers (id) : juce::StringArray());
    if (users.isEmpty())   // nada usa: sai direto (Ctrl+Z volta)
    {
        removeInstrument (id);
        return;
    }
    juce::Component::SafePointer<InstrumentsPage> safe (this);
    juce::AlertWindow::showOkCancelBox (juce::MessageBoxIconType::QuestionIcon, L"Remover o instrumento",
                                        removeInstrumentMessage (inst->name, users), "Remover", "Cancelar", nullptr,
                                        juce::ModalCallbackFunction::create ([safe, id] (int result)
    {
        if (result == 1 && safe != nullptr)
            safe->removeInstrument (id);
    }));
}

void InstrumentsPage::removeInstrument (const juce::String& id)
{
    if (! requireIdle (L"remover um instrumento"))
        return;
    ctx.rack.captureStates (ctx.editor);   // desfazer volta o instrumento com o estado dos plugins
    const auto wasSelected = selectedId() == id;
    if (! ctx.editor.apply (L"Remover instrumento", [&] (tl::Project& p) { return tl::removeInstrument (p, id); }))
        return;
    ctx.editor.dispatchPendingMessages();
    if (wasSelected)
    {
        selection = {};
        if (ctx.selected)
            ctx.selected (selectedId());
    }
    refresh();
}

void InstrumentsPage::moveInstrument (const juce::String& id, int delta)
{
    if (! requireIdle (L"mudar a ordem dos instrumentos"))
        return;
    ctx.rack.captureStates (ctx.editor);
    if (ctx.editor.apply (L"Mover instrumento", [&] (tl::Project& p)
    {
        int from = -1;
        for (int i = 0; i < (int) p.instruments.size(); ++i)
            if (p.instruments[(size_t) i].id == id)
                from = i;
        const int to = from + delta;
        if (from < 0 || ! juce::isPositiveAndBelow (to, (int) p.instruments.size()))
            return false;
        std::swap (p.instruments[(size_t) from], p.instruments[(size_t) to]);
        return true;
    }))
    {
        ctx.editor.dispatchPendingMessages();
        refresh();
    }
}

void InstrumentsPage::renameInstrument (const juce::String& id, const juce::String& name)
{
    const auto trimmed = name.trim();
    if (trimmed.isNotEmpty())
        ctx.editor.apply (L"Renomear instrumento", [&] (tl::Project& p)
        {
            auto* i = tl::findInstrument (p, id);
            if (i == nullptr || i->name == trimmed)
                return false;
            i->name = trimmed;
            return true;
        });
    refresh();   // nome vazio: volta o anterior
}

void InstrumentsPage::setMidiInput (const juce::String& id, const juce::String& identifier, const juce::String& name)
{
    tl::InstrumentInput in;
    in.kind = tl::InputKind::midi;
    in.midiInput = identifier;
    in.midiInputName = name;
    setInput (id, in);
}

void InstrumentsPage::setInput (const juce::String& id, const tl::InstrumentInput& in)
{
    if (! requireIdle (L"trocar a entrada"))
    {
        refresh();
        return;
    }
    ctx.rack.captureStates (ctx.editor);   // desfazer volta a entrada com o estado dos plugins
    const bool changedNow = ctx.editor.apply (L"Trocar entrada", [&] (tl::Project& p)
    {
        auto* i = tl::findInstrument (p, id);
        if (i == nullptr || i->input == in)
            return false;
        if (i->input.kind != in.kind)
            i->monitor = false;
        if (in.kind != tl::InputKind::midi)   // só entrada MIDI toca plugin de instrumento e usa perfil
        {
            i->plugin = {};
            i->profile = {};
        }
        i->input = in;
        i->input.appExe = in.appExe.toLowerCase();
        return true;
    });
    if (! changedNow || ! ctx.setStatus)
        return;
    ctx.editor.dispatchPendingMessages();   // abre a entrada agora
    if (in.kind == tl::InputKind::midi)
    {
        if (in.midiInput.isEmpty())
            ctx.setStatus (L"Instrumento sem entrada MIDI.", false);
        else if (in.midiInput == "pc")
            ctx.setStatus (L"O instrumento escuta o teclado do PC e os pads da tela.", false);
        else if (ctx.preview || (ctx.midiOpen && ctx.midiOpen (in.midiInput)))
            ctx.setStatus ("MIDI: " + in.midiInputName + " aberto.", false);
        else
            ctx.setStatus (L"Não foi possível abrir a entrada MIDI " + in.midiInputName + L" (outro programa usando?)", true);
    }
    else
    {
        ctx.setStatus (L"Entrada: " + inputCaption (in, ctx.inputNames ? ctx.inputNames() : juce::StringArray()) + ".", false);
    }
}

void InstrumentsPage::commitGain (const juce::String& id, double db)
{
    const auto gain = (float) db;
    ctx.editor.apply (L"Volume do instrumento", [&] (tl::Project& p)
    {
        auto* i = tl::findInstrument (p, id);
        if (i == nullptr || std::abs (i->gainDb - gain) < 0.01f)
            return false;
        i->gainDb = gain;
        return true;
    });
}

void InstrumentsPage::toggleMonitor (const juce::String& id)
{
    ctx.editor.apply (L"Ouvir", [&] (tl::Project& p)
    {
        auto* i = tl::findInstrument (p, id);
        if (i == nullptr || ! tl::sourceOf (i->input).canMonitor())
            return false;
        i->monitor = ! i->monitor;
        return true;
    });
}

// ---------------------------------------------------------------------------
// Menus
// ---------------------------------------------------------------------------

void InstrumentsPage::showInputMenu (const juce::String& id, juce::Component& target)
{
    const auto* inst = find (id);
    if (inst == nullptr || ! requireIdle (L"trocar a entrada"))
        return;
    InputChoice choice;
    choice.devices = ctx.midiDevices ? ctx.midiDevices() : juce::Array<juce::MidiDeviceInfo>();
    choice.apps = listRunningApps();
    if (inst->input.kind == tl::InputKind::app)
        choice.apps.addIfNotAlreadyThere (inst->input.appExe);
    juce::PopupMenu menu;
    const auto current = inst->input;
    addInputItems (menu, &current, choice.devices, ctx.inputNames ? ctx.inputNames() : juce::StringArray(), choice.apps,
                   ctx.inputDeviceName ? ctx.inputDeviceName() : juce::String());

    juce::Component::SafePointer<InstrumentsPage> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target), [safe, choice, id] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        auto c = choice;
        c.id = result;
        safe->chooseInput (c, [safe, id] (const tl::InstrumentInput& in) { if (safe != nullptr) safe->setInput (id, in); });
    });
}

juce::String InstrumentsPage::currentSonsPreset (const juce::String& id) const
{
    const auto* sons = dynamic_cast<inst::SonsInstrument*> (ctx.engine.getInstrumentPlugin (indexOf (id)));
    return sons != nullptr ? sons->getPresetId() : juce::String();
}

juce::PopupMenu InstrumentsPage::sonsPresetMenu (const juce::String& id) const
{
    const auto* inst = find (id);
    const auto current = inst != nullptr && inst->plugin.path == builtin::sons ? currentSonsPreset (id) : juce::String();
    juce::PopupMenu menu, category;
    juce::String categoryName;
    const auto& all = inst::presets();
    for (int i = 0; i < (int) all.size(); ++i)
    {
        const auto& p = all[(size_t) i];
        if (p.category != categoryName)
        {
            if (categoryName.isNotEmpty())
                menu.addSubMenu (categoryName, category);
            category = {};
            categoryName = p.category;
        }
        category.addItem (sonsPresetBaseId + i, p.name, true, p.id == current);
    }
    if (categoryName.isNotEmpty())
        menu.addSubMenu (categoryName, category);
    return menu;
}

// VST3 instalados com a marca do tipo já conhecido (instrumento x efeito, aprendido ao carregar uma vez).
static void addVstItems (juce::PopupMenu& into, const juce::Array<juce::File>& installed, const juce::String& currentPath,
                         const InstrumentRack& rack, bool forInstrument, int base)
{
    for (int i = 0; i < juce::jmin (installed.size(), folderRemoveBase - vstBase); ++i)
    {
        const auto kind = rack.kindOf (installed[i].getFullPathName());
        auto label = shortName (installed[i]);
        if (kind == InstrumentRack::PluginKind::instrument && ! forInstrument)
            label << L"  (instrumento)";
        else if (kind == InstrumentRack::PluginKind::effect && forInstrument)
            label << L"  (efeito)";
        into.addItem (base + i, label, true, installed[i].getFullPathName() == currentPath);
    }
    if (installed.isEmpty())
        into.addItem (-1, L"Nenhum .vst3 nas pastas de VST3", false);
    else
    {
        into.addSeparator();
        into.addItem (-1, L"Se o arquivo tem instrumento e efeito, o host carrega o primeiro tipo.", false);
    }
}

static void addFolderItems (juce::PopupMenu& menu, const juce::StringArray& extras)
{
    menu.addItem (folderAdd, L"Adicionar pasta de VST3...");
    if (! extras.isEmpty())
    {
        juce::PopupMenu remove;
        for (int i = 0; i < extras.size(); ++i)
            remove.addItem (folderRemoveBase + i, extras[i]);
        menu.addSubMenu (L"Remover pasta", remove);
    }
}

void InstrumentsPage::showPluginMenu (const juce::String& id, juce::Component& target)
{
    const auto* inst = find (id);
    if (inst == nullptr || ! requireIdle (L"trocar o instrumento"))
        return;
    const auto path = inst->plugin.path;
    const auto extras = ctx.extraPluginFolders ? ctx.extraPluginFolders() : juce::StringArray();
    const auto installed = PluginHost::findInstalledVst3 (extras);

    int currentKit = -1;
    if (path == builtin::bateria)
        if (const auto* kit = dynamic_cast<inst::DrumKitInstrument*> (ctx.engine.getInstrumentPlugin (indexOf (id))))
            currentKit = (int) kit->getKit();

    juce::PopupMenu menu, kits, vst;
    menu.addSubMenu (builtinDisplayName (builtin::sons), sonsPresetMenu (id), true, nullptr, path == builtin::sons);
    for (int k = 0; k < 4; ++k)
        kits.addItem (kitBase + k, kitLabels[k], true, k == currentKit);
    menu.addSubMenu (builtinDisplayName (builtin::bateria), kits, true, nullptr, path == builtin::bateria);
    menu.addSeparator();
    addVstItems (vst, installed, path, ctx.rack, true, vstBase);
    menu.addSubMenu ("VST3", vst);
    menu.addItem (pluginFile, "Escolher arquivo...");
    if (path.isNotEmpty())
        menu.addItem (pluginNone, L"Sem instrumento");
    menu.addSeparator();
    addFolderItems (menu, extras);

    juce::Component::SafePointer<InstrumentsPage> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target),
                        [safe, id, installed, extras, path] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        if (juce::isPositiveAndBelow (result - sonsPresetBaseId, (int) inst::presets().size()))
            safe->chooseSonsPreset (id, inst::presets()[(size_t) (result - sonsPresetBaseId)].id);
        else if (result >= kitBase && result < kitBase + 4)
            safe->chooseKit (id, result - kitBase);
        else if (result == pluginFile)
            safe->choosePluginFile (id);
        else if (result == pluginNone)
            safe->changePlugin (id, {});
        else if (result == folderAdd)
        {
            if (safe->ctx.addPluginFolder)
                safe->ctx.addPluginFolder();
        }
        else if (result >= folderRemoveBase)
        {
            auto folders = extras;
            if (juce::isPositiveAndBelow (result - folderRemoveBase, folders.size()))
            {
                const auto removed = folders[result - folderRemoveBase];
                folders.remove (result - folderRemoveBase);
                if (safe->ctx.setExtraPluginFolders)
                    safe->ctx.setExtraPluginFolders (folders);
                if (safe->ctx.setStatus)
                    safe->ctx.setStatus (L"Pasta removida da lista: " + removed, false);
            }
        }
        else if (result >= vstBase && juce::isPositiveAndBelow (result - vstBase, installed.size()))
            safe->changePlugin (id, installed[result - vstBase].getFullPathName());
    });
}

void InstrumentsPage::showEffectMenu (const juce::String& id, juce::Component& target)
{
    const auto* inst = find (id);
    if (inst == nullptr || ! requireIdle (L"mudar os efeitos"))
        return;
    const auto extras = ctx.extraPluginFolders ? ctx.extraPluginFolders() : juce::StringArray();
    const auto installed = PluginHost::findInstalledVst3 (extras);

    juce::PopupMenu menu;
    menu.addSectionHeader ("Efeitos do Backbeat");
    for (int i = 0; i < juce::numElementsInArray (builtin::effects); ++i)
        menu.addItem (builtinFxBase + i, builtinDisplayName (builtin::effects[i]).upToLastOccurrenceOf (" ", false, false));
    menu.addSectionHeader ("Plugins VST3 instalados");
    addVstItems (menu, installed, {}, ctx.rack, false, vstBase);
    menu.addSeparator();
    menu.addItem (pluginFile, "Escolher arquivo...");
    addFolderItems (menu, extras);

    juce::Component::SafePointer<InstrumentsPage> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target), [safe, id, installed, extras] (int result)
    {
        if (safe == nullptr || result <= 0)
            return;
        if (juce::isPositiveAndBelow (result - builtinFxBase, juce::numElementsInArray (builtin::effects)))
            safe->addEffect (id, builtin::effects[result - builtinFxBase]);
        else if (result == pluginFile)
            safe->chooseEffectFile (id);
        else if (result == folderAdd)
        {
            if (safe->ctx.addPluginFolder)
                safe->ctx.addPluginFolder();
        }
        else if (result >= folderRemoveBase)
        {
            auto folders = extras;
            if (juce::isPositiveAndBelow (result - folderRemoveBase, folders.size()))
            {
                const auto removed = folders[result - folderRemoveBase];
                folders.remove (result - folderRemoveBase);
                if (safe->ctx.setExtraPluginFolders)
                    safe->ctx.setExtraPluginFolders (folders);
                if (safe->ctx.setStatus)
                    safe->ctx.setStatus (L"Pasta removida da lista: " + removed, false);
            }
        }
        else if (result >= vstBase && juce::isPositiveAndBelow (result - vstBase, installed.size()))
            safe->addEffect (id, installed[result - vstBase].getFullPathName());
    });
}

void InstrumentsPage::showProfileMenu (const juce::String& id, juce::Component& target)
{
    const auto* inst = find (id);
    if (inst == nullptr || (ctx.recordingLocked && ctx.recordingLocked()))
        return;
    const auto names = ctx.profiles.names();
    constexpr int noneId = 1000;
    juce::PopupMenu menu;
    menu.addItem (noneId, L"Nenhum (notas como chegam)", true, inst->profile.isEmpty());
    if (! names.isEmpty())
        menu.addSeparator();
    for (int i = 0; i < names.size(); ++i)
        menu.addItem (i + 1, names[i], true, names[i] == inst->profile);

    juce::Component::SafePointer<InstrumentsPage> safe (this);
    menu.showMenuAsync (juce::PopupMenu::Options().withTargetComponent (&target), [safe, id, names] (int result)
    {
        if (safe == nullptr || result <= 0 || ! safe->ctx.setProfile)
            return;
        if (result == noneId)
            safe->ctx.setProfile (id, {});
        else if (juce::isPositiveAndBelow (result - 1, names.size()))
            safe->ctx.setProfile (id, names[result - 1]);
    });
}

// ---------------------------------------------------------------------------
// Cadeia de plugins
// ---------------------------------------------------------------------------

void InstrumentsPage::changePlugin (const juce::String& id, const juce::String& path)
{
    if (! requireIdle (L"trocar o instrumento"))
        return;
    // O estado do plugin atual entra no instantâneo: desfazer a troca volta o plugin com o kit que ele tinha.
    ctx.rack.captureStates (ctx.editor);
    ctx.editor.apply (L"Trocar instrumento", [&] (tl::Project& p)
    {
        auto* i = tl::findInstrument (p, id);
        if (i == nullptr || i->input.kind != tl::InputKind::midi || i->plugin.path == path)
            return false;
        i->plugin.path = path;
        i->plugin.stateBase64 = {};
        return true;
    });
    if (ctx.changed)
        ctx.changed();
}

void InstrumentsPage::chooseSonsPreset (const juce::String& id, const juce::String& presetId)
{
    if (! requireIdle (L"trocar o instrumento"))
        return;
    const auto* inst = find (id);
    const auto* preset = inst::findPreset (presetId);
    if (inst == nullptr || preset == nullptr || inst->input.kind != tl::InputKind::midi)
        return;
    const auto name = inst->name;
    const auto state = inst::SonsInstrument::presetStateBase64 (presetId);

    if (inst->plugin.path == builtin::sons)
    {
        if (auto* sons = dynamic_cast<inst::SonsInstrument*> (ctx.engine.getInstrumentPlugin (indexOf (id))))
        {
            sons->setPreset (presetId);   // como os knobs: estado do instrumento, sem desfazer
            ctx.rack.captureStateOf (ctx.editor, id);
        }
        else
        {
            // Ainda carregando (ou falhou): o som vai para o estado que será aplicado ao abrir.
            ctx.rack.forgetLiveState (id, builtin::sons);
            ctx.rack.setPendingState (id, state);
            ctx.editor.setPluginState (id, -1, state);
        }
    }
    else
    {
        ctx.rack.captureStates (ctx.editor);   // desfazer volta o plugin anterior com o estado dele
        ctx.rack.forgetLiveState (id, builtin::sons);   // o som escolhido vence o Sons ao vivo guardado do instrumento
        ctx.editor.apply (L"Trocar instrumento", [&] (tl::Project& p)
        {
            auto* i = tl::findInstrument (p, id);
            if (i == nullptr)
                return false;
            i->plugin.path = builtin::sons;
            i->plugin.stateBase64 = state;
            return true;
        });
    }
    if (ctx.setStatus)
        ctx.setStatus (name + L": " + preset->name, false);
    if (ctx.changed)
        ctx.changed();
    refresh();
}

void InstrumentsPage::chooseKit (const juce::String& id, int kitIndex)
{
    if (! requireIdle (L"trocar o instrumento") || ! juce::isPositiveAndBelow (kitIndex, 4))
        return;
    const auto* inst = find (id);
    if (inst == nullptr || inst->input.kind != tl::InputKind::midi)
        return;
    const auto kit = (inst::Kit) kitIndex;
    const auto state = inst::DrumKitInstrument::kitStateBase64 (kit);

    if (inst->plugin.path == builtin::bateria)
    {
        if (auto* drums = dynamic_cast<inst::DrumKitInstrument*> (ctx.engine.getInstrumentPlugin (indexOf (id))))
        {
            drums->setKit (kit);
            ctx.rack.captureStateOf (ctx.editor, id);
        }
        else
        {
            ctx.rack.forgetLiveState (id, builtin::bateria);
            ctx.rack.setPendingState (id, state);
            ctx.editor.setPluginState (id, -1, state);
        }
    }
    else
    {
        ctx.rack.captureStates (ctx.editor);
        ctx.rack.forgetLiveState (id, builtin::bateria);
        ctx.editor.apply (L"Trocar instrumento", [&] (tl::Project& p)
        {
            auto* i = tl::findInstrument (p, id);
            if (i == nullptr)
                return false;
            i->plugin.path = builtin::bateria;
            i->plugin.stateBase64 = state;
            return true;
        });
    }
    if (ctx.setStatus)
        ctx.setStatus (inst->name + L": kit " + kitLabels[kitIndex], false);
    if (ctx.changed)
        ctx.changed();
    refresh();
}

void InstrumentsPage::choosePluginFile (const juce::String& id)
{
    if (! requireIdle (L"trocar o instrumento"))
        return;
    fileChooser = std::make_unique<juce::FileChooser> ("Escolha um plugin VST3", PluginHost::defaultDrumPluginFile().getParentDirectory(), "*.vst3");
    // .vst3 é uma pasta (bundle): permite escolher pasta ou arquivo.
    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                     | juce::FileBrowserComponent::canSelectDirectories;
    juce::Component::SafePointer<InstrumentsPage> safe (this);
    fileChooser->launchAsync (chooserFlags, [safe, id] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (safe != nullptr && file != juce::File())
            safe->changePlugin (id, file.getFullPathName());
    });
}

void InstrumentsPage::chooseEffectFile (const juce::String& id)
{
    if (! requireIdle (L"mudar os efeitos"))
        return;
    fileChooser = std::make_unique<juce::FileChooser> ("Escolha um efeito VST3", PluginHost::defaultDrumPluginFile().getParentDirectory(), "*.vst3");
    const auto chooserFlags = juce::FileBrowserComponent::openMode | juce::FileBrowserComponent::canSelectFiles
                     | juce::FileBrowserComponent::canSelectDirectories;
    juce::Component::SafePointer<InstrumentsPage> safe (this);
    fileChooser->launchAsync (chooserFlags, [safe, id] (const juce::FileChooser& fc)
    {
        const auto file = fc.getResult();
        if (safe != nullptr && file != juce::File())
            safe->addEffect (id, file.getFullPathName());
    });
}

void InstrumentsPage::addEffect (const juce::String& id, const juce::String& path)
{
    if (! requireIdle (L"mudar os efeitos"))
        return;
    const auto* inst = find (id);
    if (inst == nullptr || (int) inst->effects.size() >= tl::maxEffects)
        return;
    ctx.rack.captureStateOf (ctx.editor, id);
    // Efeito novo não herda os ajustes de um apagado com o mesmo caminho nessa posição.
    ctx.rack.forgetLiveState (id, (int) inst->effects.size(), path);
    ctx.editor.apply (L"Adicionar efeito", [&] (tl::Project& p)
    {
        auto* i = tl::findInstrument (p, id);
        if (i == nullptr || (int) i->effects.size() >= tl::maxEffects)
            return false;
        i->effects.push_back ({ path, {}, false });
        return true;
    });
    if (ctx.setStatus)
        ctx.setStatus (L"Efeito adicionado: " + pluginDisplayName (path) + ".", false);
}

void InstrumentsPage::removeEffect (const juce::String& id, int index)
{
    if (! requireIdle (L"mudar os efeitos"))
        return;
    ctx.rack.captureStateOf (ctx.editor, id);
    ctx.editor.apply (L"Remover efeito", [&] (tl::Project& p)
    {
        auto* i = tl::findInstrument (p, id);
        if (i == nullptr || ! juce::isPositiveAndBelow (index, (int) i->effects.size()))
            return false;
        i->effects.erase (i->effects.begin() + index);
        return true;
    });
}

void InstrumentsPage::moveEffect (const juce::String& id, int index, int delta)
{
    if (! requireIdle (L"mudar os efeitos"))
        return;
    ctx.rack.captureStateOf (ctx.editor, id);
    ctx.editor.apply (L"Mover efeito", [&] (tl::Project& p)
    {
        auto* i = tl::findInstrument (p, id);
        const int other = index + delta;
        if (i == nullptr || ! juce::isPositiveAndBelow (index, (int) i->effects.size())
            || ! juce::isPositiveAndBelow (other, (int) i->effects.size()))
            return false;
        std::swap (i->effects[(size_t) index], i->effects[(size_t) other]);
        return true;
    });
}

void InstrumentsPage::toggleEffect (const juce::String& id, int index)
{
    if (ctx.recordingLocked && ctx.recordingLocked())   // o rack congela a cadeia só ao gravar
    {
        if (ctx.setStatus)
            ctx.setStatus (L"Pare a gravação (ou o take do looper) para ligar ou desligar efeitos.", true);
        return;
    }
    const auto* inst = find (id);
    if (inst == nullptr || ! juce::isPositiveAndBelow (index, (int) inst->effects.size()))
        return;
    ctx.editor.setEffectBypass (id, index, ! inst->effects[(size_t) index].bypass);   // sem desfazer
}

bool InstrumentsPage::handleKeyPressed (const juce::KeyPress& key)
{
    if (dynamic_cast<juce::TextEditor*> (juce::Component::getCurrentlyFocusedComponent()) != nullptr)
        return false;   // renomeando: o Ctrl+Z é do texto
    const auto mods = key.getModifiers();
    const int code = key.getKeyCode();
    if (! mods.isCommandDown() || mods.isAltDown() || (code & 0x10000) != 0)
        return false;
    const auto c = juce::CharacterFunctions::toLowerCase ((juce::juce_wchar) code);
    const bool undo = c == 'z' && ! mods.isShiftDown(), redo = c == 'y' || (c == 'z' && mods.isShiftDown());
    if (! undo && ! redo)
        return false;
    if (! requireIdle (L"desfazer ou refazer"))   // desfazer pode trocar plugins, entradas e instrumentos
        return true;
    const bool done = undo ? ctx.editor.undo() : ctx.editor.redo();
    if (! done && ctx.setStatus)
        ctx.setStatus (undo ? L"Nada para desfazer." : L"Nada para refazer.", false);
    return true;
}

} // namespace bb
