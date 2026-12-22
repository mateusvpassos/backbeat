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

    // Cria pasta, audio/ e projeto.json (sem faixas). Recusa pasta que já tenha projeto.json.
    bool create (const juce::File& folder, int sampleRate, juce::String& error);
    // legacy: ajustes antigos que viram o instrumento da faixa Bateria de projetos v1/v2.
    bool open (const juce::File& folder, juce::String& error, const LegacyDrumSettings& legacy = {});

    bool isOpen() const { return projectFolder != juce::File(); }
    juce::File folder() const { return projectFolder; }
    juce::File audioDir() const;
    juce::String name() const { return projectFolder.getFileName(); }

    juce::File nextTakeDir();                   // audio/take-N (N = maior existente + 1); não cria

    // Cada arquivo do take vira um clipe em take.timelineStart, na faixa com o id dele (faixa apagada durante a
    // gravação: faixa nova sem origem, com o nome do arquivo). Um passo de desfazer
    // ("Gravar"); take sem arquivos não muda nada. Devolve quantos arquivos ficaram fora (sem lugar para faixa nova, limite de 16).
    int addRecordedTake (const Recorder::Take&, const juce::String& actionName = L"Gravar");

    // Takes que estavam gravando quando o app caiu (rec/TakeRecovery): conserta os arquivos e põe cada um onde
    // ele entraria, um passo de desfazer por take ("Recuperar take"). Devolve os nomes dos recuperados.
    juce::StringArray recoverInterruptedTakes();

    // Pasta de take do layout antigo (bateria.wav, chrome.wav, entrada-N.wav, bateria.mid, sessao.json):
    // copia para audio/take-N e cria os clipes em 0, por origem. Atalho de copyOldTake + placeCopiedTake.
    bool importOldTakeFolder (const juce::File& takeFolder, juce::String& error);

    using TakeFiles = std::vector<std::pair<Source, juce::File>>;

    // Só disco, sem tocar no modelo (pode rodar numa juce::Thread): confere taxa e copia os arquivos do take
    // antigo para destDir (criada se preciso; apagada se falhar ou for cancelada), em blocos. progress (0..1)
    // devolve false para cancelar. Os originais nunca são alterados.
    static bool copyOldTake (const juce::File& takeFolder, const juce::File& destDir, int projectRate,
                             TakeFiles& copied, juce::String& error,
                             const std::function<bool (float)>& progress = {});
    // Thread de mensagens: os arquivos copiados viram clipes em 0 ("Abrir take antigo"). Erro se algum
    // arquivo ficou fora (16 faixas).
    bool placeCopiedTake (const TakeFiles& copied, juce::String& error);

    void scheduleSave();
    // Salva já (cancela o pendente). Com o looper ligado, depois apaga de audio/looper/ as camadas que o projeto
    // não usa mais; sem ele nenhuma camada é apagada (o modelo do looper no projeto pode estar velho).
    bool saveNow (juce::String& error);
    // Quem põe o looper no projeto no beforeSave (LooperSession::store) liga isto.
    void setLooperAttached (bool on) { looperAttached = on; }

    std::function<void (const juce::String& error)> onSaveError;
    // Logo antes de cada salvamento (thread de mensagens): pôr no projeto o que mora fora dele (estado dos plugins).
    // Com ele definido, create/open sempre salvam o projeto anterior (o estado pode ter mudado sem aviso).
    std::function<void()> beforeSave;

private:
    void timerCallback() override;
    bool placeTakeFiles (const juce::String& actionName, const TakeFiles& files, SamplePos start, int& dropped);

    ProjectEditor& editor;
    juce::File projectFolder;
    bool savePending = false;
    bool looperAttached = false;

    JUCE_DECLARE_NON_COPYABLE (ProjectSession)
};

} // namespace bb::tl
