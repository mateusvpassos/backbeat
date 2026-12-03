#pragma once

#include "ui/PracticeCommon.h"
#include "ui/PracticeLibrary.h"

#include <memory>

namespace bb
{

// Tela Praticar (Ctrl+5): contêiner das etapas. Hoje só a Biblioteca é de verdade; Jogar abre a etapa que a fábrica
// `stageFactory` devolver (a Task 5 troca o espaço reservado pelo jogo, resultado, calibração e assistente de extensão).
class PracticePage final : public juce::Component
{
public:
    explicit PracticePage (PracticeContext);
    ~PracticePage() override;

    // Cria a etapa do jogo; `back` volta à biblioteca (a etapa pode pedir ao terminar ou ao sair).
    using StageFactory = std::function<std::unique_ptr<PracticeStage> (const PracticeLaunch&, std::function<void()> back)>;
    void setStageFactory (StageFactory f) { stageFactory = std::move (f); }

    // Botões da biblioteca; a Task 5 troca os padrões (aviso na barra de status).
    std::function<void()> onCalibrate, onRangeWizard;

    void refresh();                                  // projeto ou rack mudou
    bool handleKeyPressed (const juce::KeyPress&);   // só com a tela aberta
    bool inStage() const { return stage != nullptr; }
    void startGame (const PracticeLaunch&);
    void backToLibrary();

    void resized() override;

private:
    PracticeContext ctx;
    std::unique_ptr<PracticeLibrary> library;
    std::unique_ptr<PracticeStage> stage;
    StageFactory stageFactory;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PracticePage)
};

} // namespace bb
