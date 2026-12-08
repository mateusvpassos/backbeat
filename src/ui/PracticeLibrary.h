#pragma once

#include "ui/PracticeCommon.h"
#include "ui/PracticeWidgets.h"

#include <map>
#include <memory>
#include <vector>

namespace bb
{

// Etapa Biblioteca da tela Praticar: lista de músicas (busca, filtro, nível, estrelas) à esquerda e o detalhe à
// direita (modo, dificuldade, parte, instrumento do jogador, banda, treino, mapa da música). Termina em "Jogar"
// (`onPlay`); a etapa do jogo é do `PracticePage`.
class PracticeLibrary final : public juce::Component, private juce::Timer
{
public:
    explicit PracticeLibrary (PracticeContext);
    ~PracticeLibrary() override;

    std::function<void (const PracticeLaunch&)> onPlay;
    std::function<void()> onCalibrate, onRangeWizard;

    void refresh();                                  // projeto, rack ou ajustes mudaram (também pelo timer, 4x/s)
    void reloadPrefs();                              // lê pratica.* de novo (calibração e extensão mudam fora daqui)
    bool handleKeyPressed (const juce::KeyPress&);   // Enter = jogar, ↑/↓ = escolher música

    void paint (juce::Graphics&) override;
    void paintOverChildren (juce::Graphics&) override;
    void resized() override;
    void visibilityChanged() override;

private:
    struct BodyHost;

    struct InstItem { juce::String id, name, path; int slot = -1; bool listening = false; };

    void timerCallback() override;

    // dados
    const practice::Song* current() const;
    std::vector<InstItem> midiInstruments() const;
    bool supports (const practice::Song&, practice::Mode) const;
    practice::Mode modeFor (const practice::Song&) const;     // o modo do ajuste, ou o primeiro que a música tem
    int partFor (const practice::Song&, practice::Mode) const;
    std::shared_ptr<const practice::Chart> chartFor (const practice::Song&, practice::Mode, practice::Difficulty, int part);
    int levelOf (const practice::Song&);
    int starsOf (const practice::Song&);                       // melhores estrelas (lista)
    bool canPlay() const;

    // ações
    void selectSong (const juce::String& id);
    void stepSong (int delta);
    void rebuildRows();
    void commitPrefs();
    void setMode (practice::Mode);
    void play();
    void importFiles();
    void deleteCurrent();
    void pickStart (double fraction);

    // interface
    void updateDetail();
    void refreshInstruments();
    void updatePlayState();
    int layoutBody (int width);   // posiciona o corpo do detalhe e devolve a altura
    void updateBodySize();
    void paintDetailHeader (juce::Graphics&, juce::Rectangle<int> area);
    void paintBody (juce::Graphics&);

    PracticeContext ctx;
    practice::Prefs prefs;
    int startBar = 0;
    bool updating = false;

    std::map<juce::String, std::shared_ptr<const practice::Chart>> charts;
    std::map<juce::String, int> levels;

    // painéis
    juce::Rectangle<int> listPanel, detailPanel, headerArea, footerArea;

    // lista
    juce::TextEditor searchBox;
    std::unique_ptr<practiceui::Seg> filterSeg;
    std::unique_ptr<practiceui::SongList> list;
    juce::TextButton importButton { "MIDI" }, folderButton { "Abrir pasta" };
    juce::Rectangle<int> countArea;

    // detalhe
    juce::TextButton deleteButton { "Apagar" };
    juce::Viewport viewport;
    std::unique_ptr<BodyHost> body;

    juce::Label modeLabel, partLabel, mapLabel, startLabel, bandVolumeLabel, bandVolumeValue, kitLabel, speedLabel, loopLabel;
    std::unique_ptr<practiceui::Seg> modeSeg, speedSeg;
    juce::ComboBox partCombo, kitCombo, loopCombo, instrCombo;
    std::unique_ptr<practiceui::DiffCard> diffCards[4];
    std::unique_ptr<practiceui::SongMap> songMap;
    juce::ToggleButton bandToggle { L"Banda tocando junto" }, waitToggle { L"Esperar a nota" }, failToggle { L"Pode falhar" };
    juce::Slider bandVolumeSlider;
    juce::Label warnLabel;
    juce::TextButton createInstrButton { "Criar instrumento" }, listenButton { "Ligar ouvir" };
    juce::String warnInstrId, instrSignature, practiceNote;
    juce::StringArray instrIds;
    bool hasInstruments = false, showCreate = false, showListen = false, loadErrorsShown = false;

    struct BoxRect { juce::Rectangle<int> r; juce::String title; };
    std::vector<BoxRect> boxes;
    juce::Rectangle<int> practiceNoteArea;

    // rodapé
    juce::TextButton calibrateButton { "Calibrar" }, rangeButton { L"Extensão do teclado" }, playButton { "Jogar" };
    juce::Rectangle<int> hintArea;
    std::shared_ptr<juce::FileChooser> chooser;

    JUCE_DECLARE_NON_COPYABLE_WITH_LEAK_DETECTOR (PracticeLibrary)
};

} // namespace bb
