#pragma once

#include <juce_events/juce_events.h>

#include "rec/Recorder.h"
#include "timeline/ProjectEditor.h"

#include <functional>

namespace bb::tl
{

// Projeto aberto no disco (thread de mensagens): pasta com projeto.json e audio/. O modelo mora no
// ProjectEditor; esta classe cria/abre a pasta, escolhe a pasta de cada take, transforma takes em
// clipes e salva (500 ms depois do último scheduleSave, em projeto.json.tmp + rename).
class ProjectSession final : private juce::Timer
{
public:
    explicit ProjectSession (ProjectEditor&);
    ~ProjectSession() override;                 // salva o que estiver pendente

    // Cria pasta, audio/, projeto.json e 1 faixa "Bateria" (origem bateria, armada). Recusa pasta que já
    // tenha projeto.json.
    bool create (const juce::File& folder, int sampleRate, juce::String& error);
    bool open (const juce::File& folder, juce::String& error);

    bool isOpen() const { return projectFolder != juce::File(); }
    juce::File folder() const { return projectFolder; }
    juce::File audioDir() const;
    juce::String name() const { return projectFolder.getFileName(); }

    juce::File nextTakeDir();                   // audio/take-N (N = maior existente + 1); não cria

    // Cada arquivo do take vira um clipe em take.timelineStart, na 1ª faixa armada da mesma origem (sem
    // nenhuma: cria uma, armada). Um passo de desfazer ("Gravar"); take sem arquivos não muda nada.
    void addRecordedTake (const Recorder::Take&);

    // Pasta de take do layout antigo (bateria.wav, chrome.wav, entrada-N.wav, bateria.mid, sessao.json):
    // copia para audio/take-N e cria os clipes em 0, por origem.
    bool importOldTakeFolder (const juce::File& takeFolder, juce::String& error);

    void scheduleSave();
    bool saveNow (juce::String& error);         // salva já (cancela o pendente)

    std::function<void (const juce::String& error)> onSaveError;

private:
    void timerCallback() override;
    bool placeTakeFiles (const juce::String& actionName, const std::vector<std::pair<Origin, juce::File>>& files,
                         SamplePos start);

    ProjectEditor& editor;
    juce::File projectFolder;
    bool savePending = false;

    JUCE_DECLARE_NON_COPYABLE (ProjectSession)
};

} // namespace bb::tl
