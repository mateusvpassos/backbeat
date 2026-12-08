#pragma once

// Biblioteca e recordes do modo Praticar. Músicas embutidas em <exe>/songs (index.json + <id>.json), importadas em
// <dados>/pratica/musicas (cópia do .mid; apagar manda para a Lixeira) e recordes em <dados>/pratica/recordes.json
// (escrita atômica). Só juce_core + o modelo da fase: roda nos testes sem interface.

#include "practice/Chart.h"
#include "practice/Judge.h"
#include "practice/Song.h"
#include "util/Settings.h"

#include <functional>
#include <map>
#include <optional>
#include <utility>
#include <vector>

namespace bb::practice
{

juce::String modeId (Mode);                    // "keys" | "pads"
juce::String difficultyId (Difficulty);        // "easy" | "medium" | "hard" | "expert"
Mode modeFromId (const juce::String&);         // desconhecido -> keys
Difficulty difficultyFromId (const juce::String&);   // desconhecido -> easy

struct Record
{
    int score = 0, stars = 0, combo = 0;
    double accuracy = 0;
    bool fullCombo = false;
    juce::String date;
};

struct SubmitOutcome
{
    bool newRecord = false;    // "Novo recorde!" (a 1a vez com placar zero não conta)
    bool changed = false;      // o arquivo de recordes mudou
    bool saveFailed = false;   // mudou mas não gravou no disco
};

// "musica[#parte]|modo|dificuldade"; a parte só entra nas músicas importadas (kind "midi").
juce::String recordKey (const Song&, Mode, Difficulty, int part);

// Ajustes pratica.* (valores do Rubato; a banda começa desligada).
struct Prefs
{
    std::pair<int, int> range { 48, 72 };    // extensão do teclado do jogador
    int offsetMs = 0;                        // ajuste de calibração (-150..250)
    double approach = 2.2;                   // tempo de queda (1..4 s)
    int padChannel = 10;                     // canal MIDI dos pads (1..16)
    bool keysAsPads = true;                  // teclas brancas tocam os pads
    bool bandOn = false;
    double bandVolume = 0.7;
    juce::String kit = "acustico";           // acustico | eletronico | 808 | lofi
    juce::String filter = "all";             // all | keys | pads
    juce::String songId;
    Mode mode = Mode::keys;
    Difficulty diff = Difficulty::easy;
    double speed = 1.0;                      // 0.5 | 0.75 | 0.9 | 1
    bool wait = false, canFail = false;
    int loopBars = 0;                        // 0 | 2 | 4 | 8
    juce::String playerInstrument;           // id do instrumento MIDI do jogador
    juce::String legacyPlayerTrack;          // só leitura: id de faixa de versões antigas (a biblioteca converte)
    std::map<juce::String, int> parts;       // "musica|modo" -> parte escolhida
};

Prefs loadPrefs (const Settings&);
void savePrefs (Settings&, const Prefs&);   // não grava o arquivo: quem chama faz settings.save()

class PracticeStore
{
public:
    PracticeStore (juce::File dataDirectory, juce::File builtinSongsDirectory);

    static juce::File defaultBuiltinDirectory();   // <pasta do exe>/songs

    void reload();                                 // músicas e recordes do disco
    const std::vector<Song>& songs() const { return songList; }
    const Song* find (const juce::String& id) const;
    const juce::StringArray& loadErrors() const { return errors; }   // arquivos que não abriram na última leitura

    juce::File importedFolder() const { return dataDir.getChildFile ("pratica").getChildFile ("musicas"); }
    juce::File recordsFile() const    { return dataDir.getChildFile ("pratica").getChildFile ("recordes.json"); }

    // Copia o .mid para a pasta de importadas e devolve o id da música; em erro devolve nullopt e preenche `error`.
    std::optional<juce::String> importMidi (const juce::File& source, juce::String& error);
    // Só importadas. Move o arquivo para a Lixeira (`moveToTrash`, trocável nos testes).
    bool deleteImported (const juce::String& id, juce::String& error);
    std::function<bool (const juce::File&)> moveToTrash;

    const Record* record (const juce::String& key) const;
    int bestStars (const Song&, Mode, int part) const;   // maior nas 4 dificuldades

    // Regras do Rubato: treino e falha não gravam. Grava quando bate o placar (ou não há recorde); sem bater o
    // placar, só sobe as estrelas guardadas.
    SubmitOutcome submit (const juce::String& key, const Game::Summary&);

private:
    bool saveRecords() const;

    juce::File dataDir, builtinDir;
    std::vector<Song> songList;
    juce::StringArray errors;
    std::map<juce::String, Record> records;
};

} // namespace bb::practice
