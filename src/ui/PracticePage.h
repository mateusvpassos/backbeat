#pragma once

#include "ui/PracticeCommon.h"
#include "ui/PracticeCalibration.h"
#include "ui/PracticeLibrary.h"
#include "ui/RangeWizard.h"

#include <memory>

namespace bb
{

// Tela Praticar (Ctrl+5): contêiner das etapas. Biblioteca; Jogar abre a etapa que a fábrica `stageFactory` devolver
// (padrão: PracticeGameStage, com o resultado no fim). Por cima da biblioteca: calibração e assistente de extensão.
class PracticePage final : public juce::Component
{
public:
    explicit PracticePage (PracticeContext);
    ~PracticePage() override;

    // Cria a etapa do jogo; `back` volta à biblioteca (a etapa pode pedir ao terminar ou ao sair).
    using StageFactory = std::function<std::unique_ptr<PracticeStage> (const PracticeLaunch&, std::function<void()> back)>;
    void setStageFactory (StageFactory f) { stageFactory = std::move (f); }

    void openCalibration();
    void openRangeWizard();

    void refresh();                                  // projeto ou rack mudou
    bool handleKeyPressed (const juce::KeyPress&);   // só com a tela aberta
    void handleKeyStateChanged();
    void handleMidiMonitor (int device, const juce::MidiMessage&);   // fila de monitor (CC do Rubato, assistente)
    // --pratica-demo (só no --shot): "teclado" | "pads" = jogo congelado em 5 s; "resultado" = tela de resultado.
    void showDemo (const juce::String& kind);
    bool inStage() const { return stage != nullptr; }
    void startGame (const PracticeLaunch&);
    void backToLibrary();

    void resized() override;

private:
    PracticeContext ctx;
    std::unique_ptr<PracticeLibrary> library;
    std::unique_ptr<PracticeStage> stage;
    StageFactory stageFactory;
    std::unique_ptr<PracticeCalibration> calibration;
    std::unique_ptr<RangeWizard> wizard;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PracticePage)
};

} // namespace bb
