#include "ui/InstrumentCard.h"

#include "ui/Theme.h"

namespace bb
{
namespace
{
    constexpr int pad = 16, headY = 12, headH = 28, bodyY = 52, rowH = 28, rowGap = 6, labelW = 100;
    constexpr int effectRowH = 28, footH = 30;

    void setup (juce::TextButton& b, const char* icon, const juce::String& tip, bool ghost)
    {
        if (ghost)
            b.getProperties().set ("variant", "ghost");
        if (icon != nullptr)
            b.getProperties().set ("icon", icon);
        b.setTooltip (tip);
        b.setWantsKeyboardFocus (false);
    }

    void setTextColour (juce::TextButton& b, bool red, bool dim = false)
    {
        if (red)
            b.getProperties().set ("textColour", (juce::int64) theme::danger.getARGB());
        else if (dim)
            b.getProperties().set ("textColour", (juce::int64) theme::dim.getARGB());
        else
            b.getProperties().remove ("textColour");
    }

    void setText (juce::TextButton& b, const juce::String& text)
    {
        if (b.getButtonText() != text)
            b.setButtonText (text);
    }
}

// Uma linha da lista de efeitos: ligar/desligar, nome (abre a janela do plugin), subir, descer, remover.
struct InstrumentCard::EffectRow
{
    explicit EffectRow (InstrumentCard& owner, int rowIndex)
    {
        setup (power, "power", L"Ligar/desligar o efeito", false);
        power.getProperties().set ("onColour", (juce::int64) theme::ok.getARGB());
        power.setClickingTogglesState (false);
        setup (name, nullptr, L"Abrir o efeito", false);
        name.getProperties().set ("align", "left");
        setup (up, "arrow-up", L"Subir (o som passa antes pelos efeitos de cima)", true);
        setup (down, "arrow-down", L"Descer", true);
        setup (remove, "x", L"Remover o efeito", true);
        power.onClick  = [&owner, rowIndex] { if (owner.onEffectToggle) owner.onEffectToggle (rowIndex); };
        name.onClick   = [&owner, rowIndex] { if (owner.onEffectOpen) owner.onEffectOpen (rowIndex); };
        up.onClick     = [&owner, rowIndex] { if (owner.onEffectMove) owner.onEffectMove (rowIndex, -1); };
        down.onClick   = [&owner, rowIndex] { if (owner.onEffectMove) owner.onEffectMove (rowIndex, +1); };
        remove.onClick = [&owner, rowIndex] { if (owner.onEffectRemove) owner.onEffectRemove (rowIndex); };
        for (auto* c : { &power, &name, &up, &down, &remove })
        {
            owner.addAndMakeVisible (*c);
            c->addMouseListener (&owner, false);
        }
    }

    ~EffectRow()
    {
        for (auto* c : { &power, &name, &up, &down, &remove })
            if (auto* parent = c->getParentComponent())
                parent->removeChildComponent (c);
    }

    juce::TextButton power, name, up, down, remove;
};

InstrumentCard::InstrumentCard()
{
    nameLabel.setFont (theme::font (14.0f, theme::Weight::semibold));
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

    theme::lbl (inputLabel, L"Entrada");
    theme::lbl (pluginLabel, L"Instrumento");
    theme::lbl (profileLabel, L"Perfil");
    theme::lbl (effectsLabel, L"Efeitos");
    theme::lbl (volumeLabel, L"Volume");
    theme::caption (noEffectsLabel, L"Nenhum efeito");
    noEffectsLabel.setFont (theme::font (12.0f));
    noEffectsLabel.setColour (juce::Label::textColourId, theme::dim);
    theme::caption (audioHint, L"Entrada de áudio ou programa: só efeitos.");
    audioHint.setFont (theme::font (12.0f));
    audioHint.setColour (juce::Label::textColourId, theme::dim);

    setup (inputButton, nullptr, {}, false);
    inputButton.getProperties().set ("align", "left");
    setup (pluginButton, nullptr, {}, false);
    pluginButton.getProperties().set ("align", "left");
    setup (openButton, "plug", L"Abrir a janela do instrumento", false);
    setup (profileButton, nullptr, {}, false);
    profileButton.getProperties().set ("align", "left");
    setup (mappingButton, nullptr, L"Escolher qual peça do plugin cada pad e cada tecla toca", false);
    mappingButton.setButtonText (L"Mapeamento...");
    setup (addEffectButton, "plus", L"Adicionar um efeito no fim da cadeia: EQ, compressor, reverb, delay, afinador ou VST3", false);
    addEffectButton.setButtonText (L"Efeito");
    setup (monitorButton, "headphones", L"Ouvir o instrumento ao vivo (só o que você escuta; a gravação não muda)", false);
    monitorButton.setButtonText (L"Ouvir");
    monitorButton.setClickingTogglesState (false);
    monitorButton.getProperties().set ("onColour", (juce::int64) theme::ok.getARGB());
    setup (removeButton, "trash", L"Remover o instrumento", true);
    setup (upButton, "arrow-up", L"Subir o instrumento na lista", true);
    setup (downButton, "arrow-down", L"Descer o instrumento na lista", true);

    inputButton.onClick   = [this] { if (onInputMenu) onInputMenu (inputButton); };
    pluginButton.onClick  = [this] { if (onPluginMenu) onPluginMenu (pluginButton); };
    openButton.onClick    = [this] { if (onOpenPlugin) onOpenPlugin(); };
    profileButton.onClick = [this] { if (onProfileMenu) onProfileMenu (profileButton); };
    mappingButton.onClick = [this] { if (onMapping) onMapping(); };
    addEffectButton.onClick = [this] { if (onAddEffect) onAddEffect (addEffectButton); };
    monitorButton.onClick = [this] { if (onMonitor) onMonitor(); };
    removeButton.onClick  = [this] { if (onRemove) onRemove(); };
    upButton.onClick      = [this] { if (onMoveUp) onMoveUp(); };
    downButton.onClick    = [this] { if (onMoveDown) onMoveDown(); };

    volumeSlider.setSliderStyle (juce::Slider::LinearHorizontal);
    volumeSlider.setRange (-60.0, 6.0, 0.1);
    volumeSlider.setSkewFactorFromMidPoint (-12.0);
    volumeSlider.setTextBoxStyle (juce::Slider::TextBoxRight, false, 70, 22);
    volumeSlider.setTextValueSuffix (" dB");
    volumeSlider.setDoubleClickReturnValue (true, 0.0);
    volumeSlider.setScrollWheelEnabled (false);   // a roda rola a lista
    volumeSlider.setTooltip (L"Volume do instrumento (som ao vivo; a gravação é antes do volume). Duplo clique: 0 dB.");
    volumeSlider.onValueChange = [this]
    {
        if (onGainPreview)
            onGainPreview (volumeSlider.getValue());
        if (! volumeSlider.isMouseButtonDown() && onGainCommit)   // digitado ou duplo clique
            onGainCommit();
    };
    volumeSlider.onDragEnd = [this] { if (onGainCommit) onGainCommit(); };
    panControl.onPreview = [this] (float p) { if (onPanPreview) onPanPreview (p); };
    panControl.onCommit = [this] (float p) { if (onPanCommit) onPanCommit (p); };
    meter.setBarColour (theme::trackDrums);

    for (auto* c : std::initializer_list<juce::Component*> {
             &nameLabel, &inputLabel, &pluginLabel, &profileLabel, &effectsLabel, &volumeLabel, &noEffectsLabel, &audioHint,
             &inputButton, &pluginButton, &openButton, &profileButton, &mappingButton, &addEffectButton, &monitorButton,
             &removeButton, &upButton, &downButton, &volumeSlider, &panControl, &meter })
    {
        addAndMakeVisible (c);
        c->addMouseListener (this, false);   // clicar em qualquer parte do cartão o seleciona
    }
    for (auto* l : { &inputLabel, &pluginLabel, &profileLabel, &effectsLabel, &volumeLabel, &noEffectsLabel, &audioHint })
        l->setInterceptsMouseClicks (false, false);
}

InstrumentCard::~InstrumentCard() = default;

int InstrumentCard::heightFor (int numEffects, bool midi)
{
    const int leftRows = midi ? 3 : 1;
    const int leftH = leftRows * (rowH + rowGap) - rowGap + (midi ? 0 : 22);
    const int n = juce::jlimit (0, maxEffectRows, numEffects);
    const int rightH = 22 + (n > 0 ? n * (effectRowH + 2) : 20) + 8 + rowH;
    return bodyY + juce::jmax (leftH, rightH) + 16 + footH + pad;
}

void InstrumentCard::update (const InstrumentCardView& v)
{
    const bool rebuild = v.effects.size() != view.effects.size() || v.midi != view.midi;
    view = v;

    if (! nameLabel.isBeingEdited() && nameLabel.getText() != v.name)
        nameLabel.setText (v.name, juce::dontSendNotification);
    const bool locked = v.structureLocked;
    const auto lockTip = juce::String (L"Pare a reprodução ou a gravação para mudar isto");

    setText (inputButton, v.inputText);
    setTextColour (inputButton, ! v.inputAvailable);
    inputButton.setEnabled (! locked);
    inputButton.setTooltip (locked ? lockTip : (v.inputTip.isNotEmpty() ? v.inputTip + "\n" : juce::String())
                                                   + L"Clique para escolher a entrada");

    pluginLabel.setVisible (v.midi);
    pluginButton.setVisible (v.midi);
    openButton.setVisible (v.midi);
    profileLabel.setVisible (v.midi && v.showProfile);
    profileButton.setVisible (v.midi && v.showProfile);
    mappingButton.setVisible (v.midi && v.showProfile);
    audioHint.setVisible (! v.midi);
    if (v.midi)
    {
        setText (pluginButton, v.pluginText);
        setTextColour (pluginButton, v.pluginError);
        pluginButton.setEnabled (! locked);
        pluginButton.setTooltip (locked ? lockTip : (v.pluginTip.isNotEmpty() ? v.pluginTip + "\n" : juce::String())
                                                        + L"Clique para escolher o instrumento");
        openButton.setEnabled (v.pluginLoaded);
        setText (profileButton, v.profileText);
        setTextColour (profileButton, v.profileMissing);
        profileButton.setEnabled (! v.profileLocked);
        profileButton.setTooltip (v.profileLocked ? juce::String (L"Pare a gravação para trocar o perfil")
                                  : v.profileMissing ? juce::String (L"Esse perfil não existe mais: as notas tocam como chegam. Escolha outro perfil.")
                                                     : juce::String (L"Perfil de mapeamento: qual peça cada pad toca"));
        mappingButton.setEnabled (v.canMap);
        mappingButton.setTooltip (v.canMap ? juce::String (L"Escolher qual peça do plugin cada pad e cada tecla toca")
                                           : juce::String (L"Escolha um perfil para editar o mapeamento"));
    }

    if (rebuild)
    {
        rows.clear();
        for (int i = 0; i < (int) v.effects.size(); ++i)
            rows.push_back (std::make_unique<EffectRow> (*this, i));
    }
    for (int i = 0; i < (int) v.effects.size(); ++i)
    {
        auto& row = *rows[(size_t) i];
        const auto& fx = v.effects[(size_t) i];
        row.power.setToggleState (! fx.bypass, juce::dontSendNotification);
        row.power.setEnabled (! v.profileLocked);   // só gravando: tocando o bypass vale na hora
        row.power.setTooltip (v.profileLocked ? juce::String (L"Pare a gravação ou o take do looper para ligar ou desligar") : fx.bypass ? juce::String (L"Efeito desligado: clique para ligar")
                                                           : juce::String (L"Efeito ligado: clique para desligar"));
        setText (row.name, fx.name);
        setTextColour (row.name, fx.error, fx.bypass);
        row.name.setTooltip (fx.tip.isNotEmpty() ? fx.tip : juce::String (L"Abrir o efeito"));
        row.up.setEnabled (! locked && i > 0);
        row.down.setEnabled (! locked && i + 1 < (int) v.effects.size());
        row.remove.setEnabled (! locked);
    }
    noEffectsLabel.setVisible (v.effects.empty());
    addEffectButton.setEnabled (! locked && v.canAddEffect);
    addEffectButton.setTooltip (locked ? lockTip : v.canAddEffect ? juce::String (L"Adicionar um efeito no fim da cadeia: EQ, compressor, reverb, delay, afinador ou VST3")
                                                                  : juce::String (L"Limite de 8 efeitos"));
    effectsLabel.setText (theme::upper (L"Efeitos") + (v.effects.empty() ? juce::String() : "  " + juce::String ((int) v.effects.size())),
                          juce::dontSendNotification);

    if (! volumeSlider.isMouseButtonDown() && std::abs (volumeSlider.getValue() - (double) v.gainDb) > 0.001)
        volumeSlider.setValue (v.gainDb, juce::dontSendNotification);
    panControl.setPan (v.pan);
    monitorButton.setToggleState (v.monitor, juce::dontSendNotification);
    monitorButton.setEnabled (v.canMonitor);
    upButton.setEnabled (! locked && v.canMoveUp);
    downButton.setEnabled (! locked && v.canMoveDown);
    removeButton.setEnabled (! locked);
    removeButton.setTooltip (locked ? lockTip : juce::String (L"Remover o instrumento"));

    if (rebuild)
        layoutRows();
    repaint();
}

void InstrumentCard::setPeak (float linearPeak, bool clipped)
{
    meter.setPeak (linearPeak);
    meter.setClipped (clipped);
}

void InstrumentCard::mouseDown (const juce::MouseEvent&)
{
    if (onSelect)
        onSelect();
}

void InstrumentCard::paint (juce::Graphics& g)
{
    const auto bounds = getLocalBounds().toFloat();
    g.setColour (theme::panel2);
    g.fillRoundedRectangle (bounds, theme::panelRadius);
    g.setColour (view.selected ? theme::accentLine() : theme::border);
    g.drawRoundedRectangle (bounds.reduced (0.5f), theme::panelRadius, view.selected ? 1.5f : 1.0f);

    // ponto na cor da entrada, antes do nome
    g.setColour (juce::Colour (view.colour));
    g.fillEllipse ((float) pad, (float) (headY + headH / 2 - 4), 8.0f, 8.0f);

    // linha entre o cabeçalho e o corpo
    g.setColour (theme::border);
    g.fillRect (pad, bodyY - 6, getWidth() - 2 * pad, 1);
}

void InstrumentCard::resized()
{
    layoutRows();
}

void InstrumentCard::layoutRows()
{
    auto area = getLocalBounds().reduced (pad, 0);

    // cabeçalho: nome (começa depois do ponto) e remover
    auto head = area.withTrimmedTop (headY).removeFromTop (headH);
    removeButton.setBounds (head.removeFromRight (30));
    downButton.setBounds (head.removeFromRight (30));
    upButton.setBounds (head.removeFromRight (30));
    head.removeFromLeft (16);
    nameLabel.setBounds (head.removeFromLeft (juce::jmin (head.getWidth(), 420)));

    // rodapé: volume, medidor e ouvir
    auto foot = area.removeFromBottom (pad + footH).removeFromTop (footH);
    volumeLabel.setBounds (foot.removeFromLeft (labelW));
    monitorButton.setBounds (foot.removeFromRight (juce::jmin (foot.getWidth(), 92)));
    foot.removeFromRight (16);
    meter.setBounds (foot.removeFromRight (juce::jmin (120, foot.getWidth() / 3)).withSizeKeepingCentre (120, 6));
    foot.removeFromRight (12);
    panControl.setBounds (foot.removeFromRight (56).withSizeKeepingCentre (56, 20));
    foot.removeFromRight (12);
    volumeSlider.setBounds (foot.removeFromLeft (juce::jmin (foot.getWidth(), 420)));

    // corpo: esquerda = entrada, instrumento e perfil; direita = efeitos
    auto body = area.withTrimmedTop (bodyY);
    body.removeFromBottom (16);
    const int gap = 32;
    auto left = body.removeFromLeft ((body.getWidth() - gap) * 11 / 20);
    body.removeFromLeft (gap);
    auto right = body;

    {
        auto row = left.removeFromTop (rowH);
        inputLabel.setBounds (row.removeFromLeft (labelW));
        inputButton.setBounds (row);
    }
    if (view.midi)
    {
        left.removeFromTop (rowGap);
        auto row = left.removeFromTop (rowH);
        pluginLabel.setBounds (row.removeFromLeft (labelW));
        openButton.setBounds (row.removeFromRight (34));
        row.removeFromRight (6);
        pluginButton.setBounds (row);
        left.removeFromTop (rowGap);
        row = left.removeFromTop (rowH);
        profileLabel.setBounds (row.removeFromLeft (labelW));
        mappingButton.setBounds (row.removeFromRight (juce::jmin (row.getWidth() / 2, 130)));
        row.removeFromRight (6);
        profileButton.setBounds (row);
    }
    else
    {
        left.removeFromTop (6);
        audioHint.setBounds (left.removeFromTop (18).withTrimmedLeft (labelW));
    }

    effectsLabel.setBounds (right.removeFromTop (18));
    right.removeFromTop (4);
    if (view.effects.empty())
    {
        noEffectsLabel.setBounds (right.removeFromTop (20));
    }
    for (auto& rowPtr : rows)
    {
        auto row = right.removeFromTop (effectRowH);
        right.removeFromTop (2);
        rowPtr->power.setBounds (row.removeFromLeft (30));
        row.removeFromLeft (4);
        rowPtr->remove.setBounds (row.removeFromRight (28));
        rowPtr->down.setBounds (row.removeFromRight (28));
        rowPtr->up.setBounds (row.removeFromRight (28));
        row.removeFromRight (4);
        rowPtr->name.setBounds (row);
    }
    right.removeFromTop (6);
    addEffectButton.setBounds (right.removeFromTop (rowH).removeFromLeft (juce::jmin (right.getWidth(), 110)));
}

} // namespace bb
