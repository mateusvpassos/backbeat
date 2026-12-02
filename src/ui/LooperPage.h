#pragma once

#include <juce_gui_basics/juce_gui_basics.h>

#include "engine/AudioEngine.h"
#include "looper/LooperSession.h"
#include "timeline/ProjectEditor.h"
#include "ui/LoopCard.h"
#include "util/Settings.h"

#include <functional>
#include <memory>
#include <vector>

namespace bb
{

// O que a tela Looper usa do resto do app.
struct LooperContext
{
    looper::LooperSession& session;
    AudioEngine& engine;
    tl::ProjectEditor& editor;
    Settings& settings;                                              // looper.esperarSom / looper.limiarDb
    std::function<void (const juce::String&, bool isError)> setStatus;
    std::function<void (int loop)> toTimeline;                       // -1 = todos com camadas; vazio = indisponível
};

// Tela Looper: barra no topo (tocar/parar, tamanho, progresso, sincronizar, compassos, esperar som, volume,
// limpar) e grade de cartões de loop (até 12). Atalhos só com a tela aberta (handleKeyPressed).
class LooperPage final : public juce::Component
{
public:
    explicit LooperPage (LooperContext);
    ~LooperPage() override;

    void refresh();                                  // ~60 Hz, só com a tela visível
    bool handleKeyPressed (const juce::KeyPress&);   // Espaço, 1-9, Shift+1-9, Ctrl+Z/Y, Enter/Esc (aparar)

    void paint (juce::Graphics&) override;
    void resized() override;

private:
    class Progress;
    class Grid;

    int layoutBar (int width, bool apply);
    void rebuildCards (int count);
    void pressLoop (int i);
    void addLoop();
    void confirmClearAll();
    void confirmLoopAction (int loop, const juce::String& title, const juce::String& message, const juce::String& button,
                            std::function<void (int)> action);
    void saveWaitSettings();
    std::vector<float> computePeaks (int loop) const;
    double sampleRate() const;

    LooperContext ctx;

    juce::TextButton playButton { "Tocar" }, allToTimelineButton { "Tudo para a timeline" }, clearAllButton { "Limpar" };
    juce::Label infoLabel, barsLabel, volumeLabel, thresholdValue;
    juce::ToggleButton syncToggle { "Sincronizar com o BPM" }, waitToggle { "Esperar som" };
    juce::ComboBox barsCombo;
    juce::Slider thresholdSlider, volumeSlider;
    std::unique_ptr<Progress> progress;

    juce::Viewport viewport;
    std::unique_ptr<Grid> grid;
    std::vector<std::unique_ptr<LoopCard>> cards;
    std::vector<juce::String> peakSignatures;
    juce::StringArray sourceIds, sourceNames;   // faixas com origem ao vivo (refeito só quando mudam)

    int barHeight = 100;
    int trimOwner = -1;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (LooperPage)
};

} // namespace bb
