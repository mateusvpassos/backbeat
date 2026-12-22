#include <juce_gui_basics/juce_gui_basics.h>

#include "ui/BackbeatLookAndFeel.h"
#include "ui/BuiltinEffectEditor.h"
#include "ui/MainComponent.h"
#include "ui/WindowChrome.h"
#include "util/Settings.h"

#include <cstdio>

namespace bb
{

class MainWindow final : public juce::DocumentWindow
{
public:
    explicit MainWindow (const juce::String& name)
        : juce::DocumentWindow (name, theme::bg, juce::DocumentWindow::allButtons)
    {
        setUsingNativeTitleBar (true);
        setContentOwned (new MainComponent(), true);
        setResizable (true, true);
        setResizeLimits (1100, 700, 2400, 1600);
        centreWithSize (getWidth(), getHeight());
        setVisible (true);
        darkTitleBar (*this, true);

        // Teclas do PC que tocam peças precisam do foco na tela principal.
        if (auto* content = getContentComponent())
            content->grabKeyboardFocus();
    }

    void activeWindowStatusChanged() override
    {
        if (isActiveWindow())
            if (auto* content = getContentComponent())
                if (! content->hasKeyboardFocus (true))
                    content->grabKeyboardFocus();
    }

    void closeButtonPressed() override
    {
        juce::JUCEApplication::getInstance()->systemRequestedQuit();
    }

private:
    juce::TooltipWindow tooltipWindow { nullptr, 600 }; // dicas dos botões e do trilho ("Em breve")

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (MainWindow)
};

// Textos do JUCE (diálogo Áudio...) em português. O "samples" do buffer é fixo no JUCE e fica em inglês.
static juce::String portugueseStrings()
{
    return juce::String::fromUTF8 (R"pt(language: Portuguese (Brazil)
countries: br
"Audio device type:" = "Tipo de driver:"
"Device:" = "Dispositivo:"
"Output:" = "Saída:"
"Input:" = "Entrada:"
"Active input channels:" = "Entradas ativas:"
"Active output channels:" = "Saídas ativas:"
"Sample rate:" = "Taxa de amostragem:"
"Audio buffer size:" = "Tamanho do buffer:"
"Test" = "Testar"
"Plays a test tone" = "Toca um tom de teste"
"Control Panel" = "Painel de controle"
"Opens the device's own control panel" = "Abre o painel de controle do próprio dispositivo"
"Reset Device" = "Reiniciar dispositivo"
"Resets the audio interface - sometimes needed after changing a device's properties in its custom control panel" = "Reinicia a interface de áudio (às vezes é preciso depois de mudar algo no painel de controle dela)"
"Show advanced settings..." = "Mostrar opções avançadas..."
"Error when trying to open audio device!" = "Erro ao abrir o dispositivo de áudio"
"(no audio input channels found)" = "(nenhuma entrada de áudio encontrada)"
"(no audio output channels found)" = "(nenhuma saída de áudio encontrada)"
"none" = "nenhum"
"OK" = "OK"
)pt");
}

// Valor de "--nome=valor" na linha de comando (vazio se não veio).
static juce::String commandLineValue (const juce::String& name)
{
    for (const auto& arg : juce::JUCEApplicationBase::getCommandLineParameterArray())
        if (arg.startsWith (name + "="))
            return arg.fromFirstOccurrenceOf ("=", false, false).unquoted();
    return {};
}

class BackbeatApplication final : public juce::JUCEApplication
{
public:
    const juce::String getApplicationName() override    { return JUCE_APPLICATION_NAME_STRING; }
    const juce::String getApplicationVersion() override { return JUCE_APPLICATION_VERSION_STRING; }
    // O ASIO só abre em um processo. O --shot não abre dispositivos e não pode acordar o Backbeat aberto.
    bool moreThanOneInstanceAllowed() override          { return commandLineValue ("--shot").isNotEmpty(); }

    void initialise (const juce::String&) override
    {
        // --shot só com dados isolados: sem BACKBEAT_DATA, o log e o perfil iriam para os dados reais.
        if (commandLineValue ("--shot").isNotEmpty()
            && juce::SystemStats::getEnvironmentVariable ("BACKBEAT_DATA", {}).isEmpty())
        {
            std::fputs ("--shot exige BACKBEAT_DATA apontando para uma pasta temporaria\n", stderr);
            setApplicationReturnValue (2);
            quit();
            return;
        }

        // Log em <dados>/backbeat.log (inicialização, erros de dispositivo/plugin). Nunca na thread de áudio.
        logger.reset (new juce::FileLogger (Settings::defaultDataDirectory().getChildFile ("backbeat.log"),
                                            "Backbeat " + getApplicationVersion() + " iniciado", 256 * 1024));
        juce::Logger::setCurrentLogger (logger.get());

        juce::LocalisedStrings::setCurrentMappings (new juce::LocalisedStrings (portugueseStrings(), false));
        lookAndFeel = std::make_unique<BackbeatLookAndFeel>(); // visual da família (Geist, cores, botões)
        juce::LookAndFeel::setDefaultLookAndFeel (lookAndFeel.get());

        bb::inst::BuiltinEffect::editorFactory = bb::createBuiltinEffectEditor;

        if (const auto shot = commandLineValue ("--shot"); shot.isNotEmpty())
        {
            renderShot (juce::File::getCurrentWorkingDirectory().getChildFile (shot));
            return;
        }

        mainWindow = std::make_unique<MainWindow> ("Backbeat Studio");
        juce::Logger::writeToLog ("janela principal pronta");

        if (getCommandLineParameterArray().contains ("--mapeamento"))
            if (auto* main = dynamic_cast<MainComponent*> (mainWindow->getContentComponent()))
                main->openMappingWindow();
    }

    void shutdown() override
    {
        shotComponent.reset();
        mainWindow.reset();
        juce::LookAndFeel::setDefaultLookAndFeel (nullptr);
        lookAndFeel.reset();
        juce::Logger::writeToLog ("encerrado");
        juce::Logger::setCurrentLogger (nullptr);
        logger.reset();
    }

    void systemRequestedQuit() override { quit(); }

    void anotherInstanceStarted (const juce::String&) override
    {
        if (mainWindow != nullptr)
            mainWindow->toFront (true);
    }

private:
    // Print sem janela: --shot=<png> [--modo=<tocar|instrumentos|gravar|looper|praticar>] [--tamanho=<L>x<A>] [--projeto=<pasta>] [--configuracoes] [--notas] [--efeito=<eq|compressor|reverb|delay|afinador>]. Monta a tela fora do desktop
    // (sem dispositivos), deixa o timer rodar um pouco, salva o PNG e sai. Para conferir o layout.
    void renderShot (const juce::File& png)
    {
        int w = 1440, h = 900;
        if (const auto size = commandLineValue ("--tamanho"); size.containsChar ('x'))
        {
            w = juce::jmax (200, size.upToFirstOccurrenceOf ("x", false, true).getIntValue());
            h = juce::jmax (200, size.fromFirstOccurrenceOf ("x", false, true).getIntValue());
        }

        shotComponent = std::make_unique<MainComponent> (true);
        shotComponent->setSize (w, h);
        if (const auto modo = commandLineValue ("--modo"); modo.isNotEmpty())
            shotComponent->setMode (modeFromId (modo));
        // --pratica-demo=<teclado|pads|resultado> (com --modo=praticar): jogo simulado congelado em 5 s, ou o resultado.
        if (const auto demo = commandLineValue ("--pratica-demo"); demo.isNotEmpty())
            shotComponent->showPracticeDemo (demo);
        // --projeto=<pasta>: abre esse projeto (só leitura) e espera as formas de onda serem calculadas.
        const auto projeto = commandLineValue ("--projeto");
        if (projeto.isNotEmpty())
        {
            shotComponent->openProject (juce::File::getCurrentWorkingDirectory().getChildFile (projeto));
            shotComponent->createComponentSnapshot (shotComponent->getLocalBounds());   // fora da tela nada pinta: dispara os picos
        }

        juce::Timer::callAfterDelay (projeto.isNotEmpty() ? 1500 : 400, [this, png]
        {
            // --configuracoes: o conteúdo do diálogo da engrenagem em vez da janela principal.
            juce::Image image;
            if (const auto fx = bb::inst::createBuiltinEffect ("builtin:" + commandLineValue ("--efeito")))
            {
                // Janela do efeito com um lá um pouco baixo passando (o afinador e o compressor têm o que mostrar).
                fx->prepareToPlay (48000.0, 512);
                juce::AudioBuffer<float> tone (2, 24000);
                for (int i = 0; i < tone.getNumSamples(); ++i)
                    for (int ch = 0; ch < 2; ++ch)
                        tone.setSample (ch, i, 0.5f * std::sin ((float) i * 109.4f * juce::MathConstants<float>::twoPi / 48000.0f));
                juce::MidiBuffer midi;
                fx->processBlock (tone, midi);
                std::unique_ptr<juce::AudioProcessorEditor> editor (fx->createEditor());
                if (editor != nullptr)
                    image = editor->createComponentSnapshot (editor->getLocalBounds(), true, 2.0f);
            }
            else if (juce::JUCEApplicationBase::getCommandLineParameterArray().contains ("--notas"))
            {
                // --notas: o editor do primeiro clipe de notas do projeto.
                if (auto notes = shotComponent->createNoteEditor ({}))
                    image = notes->createComponentSnapshot (notes->getLocalBounds(), true, 1.0f);
            }
            else if (juce::JUCEApplicationBase::getCommandLineParameterArray().contains ("--configuracoes"))
            {
                auto settingsPanel = shotComponent->createAudioSettingsPanel();
                image = settingsPanel->createComponentSnapshot (settingsPanel->getLocalBounds(), true, 1.0f);
            }
            else
            {
                image = shotComponent->createComponentSnapshot (shotComponent->getLocalBounds(), true, 1.0f);
            }
            png.deleteFile();
            png.getParentDirectory().createDirectory();
            bool ok = false;
            if (juce::FileOutputStream out (png); out.openedOk())
                ok = juce::PNGImageFormat().writeImageToStream (image, out);
            juce::Logger::writeToLog ("shot " + png.getFullPathName() + (ok ? " ok" : " ERRO"));
            setApplicationReturnValue (ok ? 0 : 1);
            quit();
        });
    }

    std::unique_ptr<MainComponent> shotComponent;
    std::unique_ptr<juce::FileLogger> logger;
    std::unique_ptr<BackbeatLookAndFeel> lookAndFeel;
    std::unique_ptr<MainWindow> mainWindow;
};

} // namespace bb

START_JUCE_APPLICATION (bb::BackbeatApplication)
