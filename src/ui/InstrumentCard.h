#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/LevelMeter.h"
#include "ui/PanControl.h"

#include <functional>
#include <memory>
#include <vector>

namespace bb
{

// O que o cartão mostra (a página monta a partir do projeto e do rack).
struct InstrumentCardView
{
    struct Effect
    {
        juce::String name, tip;
        bool bypass = false, error = false;
    };

    juce::String id, name;
    juce::uint32 colour = 0xff5b9dff;       // cor da entrada
    juce::String inputText, inputTip;
    bool inputAvailable = true;
    bool midi = false;                      // entrada MIDI: instrumento, perfil e mapeamento
    juce::String pluginText, pluginTip;     // botão do instrumento
    bool pluginLoaded = false, pluginError = false;
    std::vector<Effect> effects;
    juce::String profileText;
    bool profileMissing = false, canMap = false;
    bool showProfile = false;               // perfil e mapeamento (não para instrumento melódico)
    float gainDb = 0.0f, pan = 0.0f;
    bool monitor = false, canMonitor = false;
    bool selected = false;
    bool structureLocked = false;           // tocando ou gravando: entrada, instrumento e efeitos travados
    bool profileLocked = false;             // gravando: perfil travado
    bool canAddEffect = true;
    bool canMoveUp = false, canMoveDown = false;   // posição na lista (muda o canal do motor)
};

// Cartão de um instrumento: nome, entrada, instrumento, perfil, efeitos, volume, ouvir e medidor.
class InstrumentCard final : public juce::Component
{
public:
    static constexpr int maxEffectRows = 8;

    InstrumentCard();
    ~InstrumentCard() override;

    // Altura que o cartão precisa para esse conteúdo (cresce com os efeitos).
    static int heightFor (int numEffects, bool midi);

    void update (const InstrumentCardView&);
    void setPeak (float linearPeak, bool clipped);
    double getGainDb() const { return volumeSlider.getValue(); }

    void paint (juce::Graphics&) override;
    void resized() override;
    void mouseDown (const juce::MouseEvent&) override;

    std::function<void()> onSelect, onOpenPlugin, onMapping, onMonitor, onRemove, onGainCommit, onMoveUp, onMoveDown;
    std::function<void (juce::Component&)> onInputMenu, onPluginMenu, onProfileMenu, onAddEffect;
    std::function<void (const juce::String&)> onRename;
    std::function<void (double)> onGainPreview;
    std::function<void (float)> onPanPreview, onPanCommit;
    std::function<void (int)> onEffectToggle, onEffectOpen, onEffectRemove;
    std::function<void (int, int)> onEffectMove;   // índice, deslocamento (-1 sobe, +1 desce)

private:
    struct EffectRow;

    void layoutRows();

    InstrumentCardView view;
    juce::Label nameLabel, inputLabel, pluginLabel, profileLabel, effectsLabel, volumeLabel, noEffectsLabel, audioHint;
    juce::TextButton inputButton, pluginButton, openButton, profileButton, mappingButton, addEffectButton, monitorButton, removeButton, upButton, downButton;
    juce::Slider volumeSlider;
    PanControl panControl;
    LevelMeter meter;
    std::vector<std::unique_ptr<EffectRow>> rows;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (InstrumentCard)
};

} // namespace bb
