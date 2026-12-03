#include "ui/PracticePage.h"

#include "ui/PracticeStage.h"
#include "ui/Theme.h"

namespace bb
{

PracticePage::PracticePage (PracticeContext context)
    : ctx (std::move (context)),
      library (std::make_unique<PracticeLibrary> (PracticeContext (ctx)))
{
    library->onPlay = [this] (const PracticeLaunch& launch) { startGame (launch); };
    library->onCalibrate = [this] { openCalibration(); };
    library->onRangeWizard = [this] { openRangeWizard(); };
    addAndMakeVisible (*library);

    stageFactory = [this] (const PracticeLaunch& launch, std::function<void()> back) -> std::unique_ptr<PracticeStage>
    {
        return std::make_unique<PracticeGameStage> (ctx, launch, std::move (back));
    };
}

PracticePage::~PracticePage() = default;

void PracticePage::refresh()
{
    if (stage != nullptr)
        stage->refresh();
    else
        library->refresh();
}

void PracticePage::openCalibration()
{
    if (stage != nullptr || calibration != nullptr)
        return;
    wizard.reset();
    calibration = std::make_unique<PracticeCalibration> (ctx);
    calibration->onClose = [this]
    {
        // pode vir de dentro do próprio componente (botão): destruir depois do retorno
        std::shared_ptr<PracticeCalibration> leaving (std::move (calibration));
        removeChildComponent (leaving.get());
        library->reloadPrefs();
        juce::MessageManager::callAsync ([leaving] {});
    };
    addAndMakeVisible (*calibration);
    calibration->setBounds (getLocalBounds());
}

void PracticePage::openRangeWizard()
{
    if (stage != nullptr || calibration != nullptr || wizard != nullptr)
        return;
    wizard = std::make_unique<RangeWizard> (ctx);
    wizard->onDone = [this]
    {
        std::shared_ptr<RangeWizard> leaving (std::move (wizard));
        removeChildComponent (leaving.get());
        library->reloadPrefs();
        juce::MessageManager::callAsync ([leaving] {});
    };
    addAndMakeVisible (*wizard);
    wizard->setBounds (getLocalBounds());
}

bool PracticePage::handleKeyPressed (const juce::KeyPress& key)
{
    if (stage != nullptr)
        return stage->handleKeyPressed (key);
    if (calibration != nullptr)
        return calibration->handleKeyPressed (key);
    if (wizard != nullptr)
        return wizard->handleKeyPressed (key);
    return library->handleKeyPressed (key);
}

void PracticePage::handleKeyStateChanged()
{
    if (stage != nullptr)
        stage->handleKeyStateChanged();
    if (calibration != nullptr)
        calibration->handleKeyStateChanged();
}

void PracticePage::handleMidiMonitor (int device, const juce::MidiMessage& m)
{
    if (stage != nullptr && m.isController())
        stage->handleController (device, m.getControllerNumber(), m.getControllerValue());
    else if (wizard != nullptr && m.isNoteOn())
        wizard->handleNote (m.getNoteNumber());
}

void PracticePage::startGame (const PracticeLaunch& launch)
{
    if (stage != nullptr || ! stageFactory)
        return;
    calibration.reset();
    wizard.reset();
    stage = stageFactory (launch, [this] { backToLibrary(); });
    if (stage == nullptr)
        return;
    addAndMakeVisible (*stage);
    stage->setBounds (getLocalBounds());
    library->setVisible (false);
}

void PracticePage::showDemo (const juce::String& kind)
{
    const bool pads = kind == "pads";
    const practice::Song* song = nullptr;
    for (const auto& s : ctx.store.songs())
        if (s.builtin && s.kind == (pads ? "pads" : "keys"))
        {
            song = &s;
            break;
        }
    if (song == nullptr || stage != nullptr)
        return;
    PracticeLaunch launch;
    launch.song = *song;
    launch.mode = pads ? practice::Mode::pads : practice::Mode::keys;
    launch.diff = pads ? practice::Difficulty::hard : practice::Difficulty::medium;
    launch.part = practice::defaultPart (*song, launch.mode);
    launch.range = practice::loadPrefs (ctx.settings).range;
    PracticeGameStage::Demo demo;
    demo.atSec = 5.0;
    demo.result = kind == "resultado";
    stage = std::make_unique<PracticeGameStage> (ctx, launch, [this] { backToLibrary(); }, demo);
    addAndMakeVisible (*stage);
    stage->setBounds (getLocalBounds());
    library->setVisible (false);
}

void PracticePage::backToLibrary()
{
    if (stage == nullptr)
        return;
    // pode ser chamado de dentro da própria etapa (botão, Esc): destruir só depois do retorno
    std::shared_ptr<PracticeStage> leaving (std::move (stage));
    removeChildComponent (leaving.get());
    library->setVisible (true);
    library->reloadPrefs();
    library->refresh();
    juce::MessageManager::callAsync ([leaving] {});
}

void PracticePage::resized()
{
    library->setBounds (getLocalBounds());
    if (stage != nullptr)
        stage->setBounds (getLocalBounds());
    if (calibration != nullptr)
        calibration->setBounds (getLocalBounds());
    if (wizard != nullptr)
        wizard->setBounds (getLocalBounds());
}

} // namespace bb
