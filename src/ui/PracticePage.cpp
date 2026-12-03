#include "ui/PracticePage.h"

#include "ui/Theme.h"

namespace bb
{

namespace
{
// Espaço reservado até a Task 5: mostra o que seria jogado e deixa voltar (Esc).
class PlaceholderStage final : public PracticeStage
{
public:
    PlaceholderStage (const PracticeLaunch& l, std::function<void()> backFn)
        : back (std::move (backFn))
    {
        text = l.song.title + L" · " + (l.mode == practice::Mode::pads ? L"Pads" : L"Teclado") + L" · "
             + practice::difficultyId (l.diff) + (l.isPractice() ? L" · treino" : L"");
        backButton.getProperties().set ("icon", "undo");
        backButton.setWantsKeyboardFocus (false);
        backButton.onClick = [this] { if (back) back(); };
        addAndMakeVisible (backButton);
    }

    bool handleKeyPressed (const juce::KeyPress& key) override
    {
        if (key == juce::KeyPress::escapeKey)
        {
            if (back)
                back();
            return true;
        }
        return false;
    }

    void paint (juce::Graphics& g) override
    {
        theme::drawPanel (g, getLocalBounds().toFloat());
        g.setColour (theme::text);
        g.setFont (theme::font (18.0f, theme::Weight::semibold));
        g.drawText (text, getLocalBounds().withHeight (getHeight() / 2), juce::Justification::centredBottom);
        g.setColour (theme::muted);
        g.setFont (theme::font (13.0f));
        g.drawText (L"O jogo chega na próxima etapa.", getLocalBounds().withTrimmedTop (getHeight() / 2).withHeight (30),
                    juce::Justification::centredTop);
    }

    void resized() override
    {
        backButton.setBounds (getLocalBounds().withSizeKeepingCentre (150, 32).translated (0, 56));
    }

private:
    std::function<void()> back;
    juce::String text;
    juce::TextButton backButton { "Biblioteca" };
};
} // namespace

PracticePage::PracticePage (PracticeContext context)
    : ctx (std::move (context)),
      library (std::make_unique<PracticeLibrary> (PracticeContext (ctx)))
{
    library->onPlay = [this] (const PracticeLaunch& launch) { startGame (launch); };
    library->onCalibrate = [this]
    {
        if (onCalibrate)
            onCalibrate();
        else
            ctx.setStatus (L"A calibração chega na próxima etapa do Praticar.", false);
    };
    library->onRangeWizard = [this]
    {
        if (onRangeWizard)
            onRangeWizard();
        else
            ctx.setStatus (L"O assistente de extensão chega na próxima etapa do Praticar.", false);
    };
    addAndMakeVisible (*library);

    stageFactory = [] (const PracticeLaunch& launch, std::function<void()> back) -> std::unique_ptr<PracticeStage>
    {
        return std::make_unique<PlaceholderStage> (launch, std::move (back));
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

bool PracticePage::handleKeyPressed (const juce::KeyPress& key)
{
    if (stage != nullptr)
        return stage->handleKeyPressed (key);
    return library->handleKeyPressed (key);
}

void PracticePage::startGame (const PracticeLaunch& launch)
{
    if (stage != nullptr || ! stageFactory)
        return;
    stage = stageFactory (launch, [this] { backToLibrary(); });
    if (stage == nullptr)
        return;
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
    library->refresh();
    juce::MessageManager::callAsync ([leaving] {});
}

void PracticePage::resized()
{
    library->setBounds (getLocalBounds());
    if (stage != nullptr)
        stage->setBounds (getLocalBounds());
}

} // namespace bb
