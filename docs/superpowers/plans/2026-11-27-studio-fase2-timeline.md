# Backbeat Studio — Fase 2 (Gravar com timeline) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** O modo Gravar vira uma timeline estilo Audacity: projeto com faixas que o usuário cria, clipes com forma de onda, gravar a partir do cursor ouvindo o que já foi gravado, importar áudio, mover/aparar/dividir/apagar clipes com desfazer, loop e exportar a mixagem.

**Architecture:** Três camadas. (1) **Modelo** puro (`src/timeline/`, só `juce_core`): `Project`/`Track`/`Clip`, operações de edição, JSON e desfazer por instantâneo. (2) **Motor**: `TimelinePlayer` com uma fila lock-free por faixa, enchida por uma thread de leitura de disco (o espelho do `DiskWriter`); a thread de áudio só tira amostras das filas, aplica ganho/mudo/solo atômicos e soma no `mixBus`. O `AudioEngine` ganha cursor (playhead) de timeline, tocar a partir de uma posição e loop. (3) **Interface**: `TimelineView` no lugar do painel de take da página Gravar; o mixer das fontes ao vivo vira um painel recolhível.

**Tech Stack:** C++20, JUCE 8.0.15, CMake, `BackbeatTests`.

**Spec:** `docs/superpowers/specs/2026-11-26-backbeat-studio-design.md` (Modos: Gravar; Motor; Faixas; Fases item 2). Mockup: https://claude.ai/artifact/JoABFjqpLKkTuoWjJ7Gytp, tela "Gravar (timeline)".

## Global Constraints

- Todas as regras do `CLAUDE.md`. As principais: **na thread de áudio, nada de alocação, lock bloqueante, I/O ou log**. Disco só em thread própria; `L"..."` para acento; `BACKBEAT_DATA` isolado; `--shot` para conferir tela sem abrir janela.
- Uma pista de clipes por faixa, sem sobreposição. Um clipe novo ou movido **sobrescreve** a parte coberta dos clipes que já estavam ali, que são aparados ou divididos. Os arquivos WAV nunca são alterados nem apagados por edição.
- Origens de faixa: `bateria`, `chrome`, `entrada1`, `entrada2`, `importado`. Cores: bateria `#ff8a3c`, chrome `#8b90a4`, entrada1 `#2dd4bf`, entrada2 `#a78bfa`, importado `#ec4fc6`.
- Máximo de 16 faixas de timeline (`tl::maxTracks = 16`).
- Posições em amostras na taxa do projeto (`std::int64_t`). A grade do metrônomo é a da timeline: `metroPos` = posição na timeline.
- A taxa do projeto é fixada na criação (a do dispositivo). Se ao tocar ou gravar a taxa do dispositivo for diferente, aparece a mensagem `L"Projeto em 44,1 kHz e dispositivo em 48 kHz: troque a taxa em Áudio."` (com os valores reais) e nada toca. **Escolha do Claude.**
- Edição durante a reprodução é permitida. O áudio passa a seguir o modelo novo depois do tamanho da fila (até 1 s). **Escolha do Claude.**
- A reprodução da bateria passa a vir do `bateria.wav` gravado (clipe de áudio). O caminho de tocar MIDI pelo plugin (`reqPlay`, `Recorder::startPlayback`) sai. **Escolha do Claude.**
- Gravar sempre desliga o loop durante o take.
- Formato do projeto: pasta `<pasta de gravação>/<nome do projeto>/` com `projeto.json` (versão 1) e `audio/`. Cada take vai em `audio/take-N/`, com os nomes de arquivo de hoje (`bateria.wav`, `chrome.wav`, `entrada-1.wav`, `entrada-2.wav`, `bateria.mid`, `sessao.json`); importados vão em `audio/importados/`. Caminhos no JSON são relativos a `audio/`.
- Salvamento automático: 500 ms depois de cada edição, gravado em `projeto.json.tmp` e renomeado por cima.
- Mudanças no `CHANGELOG.md` (Não lançado).

## Review Focus

1. **Arquivo de clipe ausente** (projeto movido, WAV apagado): o projeto abre, o clipe aparece riscado com `L"arquivo ausente"`, toca silêncio e não trava. Testes nas Tasks 1 e 3.
2. **Gravar por cima de clipes que já existem:** a parte coberta é aparada ou dividida e os outros pedaços ficam. Teste na Task 1 (`placeClip`).
3. **Editar enquanto toca:** sem travar e sem lixo no áudio; o áudio novo chega em até 1 s. Teste na Task 3.
4. **Importar arquivo mono, 44,1 kHz ou MP3:** vira estéreo na taxa do projeto, com a duração certa. Teste na Task 6.
5. **Taxa do projeto diferente da do dispositivo:** mensagem clara e nada toca em velocidade errada. Teste na Task 4 (`requestPlayFrom` recusa).

---

### Task 1: Modelo da timeline

**Files:**
- Create: `src/timeline/Project.h`, `src/timeline/Project.cpp` (estruturas + edição), `src/timeline/ProjectJson.h`, `src/timeline/ProjectJson.cpp`, `src/timeline/ProjectEditor.h`, `src/timeline/ProjectEditor.cpp`
- Create: `tests/TimelineModelTests.cpp`
- Modify: `CMakeLists.txt` (fontes nos dois alvos, teste no `BackbeatTests`)

**Interfaces (namespace `bb::tl`, só `juce_core`/`juce_data_structures`):**

```cpp
using SamplePos = std::int64_t;
constexpr int maxTracks = 16;
enum class Origin { bateria, chrome, entrada1, entrada2, importado };
juce::String originId (Origin);            // "bateria", "chrome", "entrada1", "entrada2", "importado"
juce::String originLabel (Origin);         // L"Bateria", L"Chrome", L"Entrada 1", L"Entrada 2", L"Importado"
std::uint32_t originColour (Origin);       // 0xffff8a3c, 0xff8b90a4, 0xff2dd4bf, 0xffa78bfa, 0xffec4fc6

struct Clip  { juce::String id, file; SamplePos start = 0, offset = 0, length = 0, fileLength = 0; bool missing = false; };
struct Track { juce::String id, name; Origin origin = Origin::importado; float gainDb = 0; bool mute = false, solo = false, armed = false; std::vector<Clip> clips; };
struct Project
{
    int sampleRate = 48000; double bpm = 120.0; int beatsPerBar = 4;
    SamplePos loopStart = 0, loopEnd = 0; bool loopOn = false;
    std::vector<Track> tracks;
};

juce::String newId();                                                    // Uuid curto
Track* findTrack (Project&, const juce::String& trackId);
Clip*  findClip (Project&, const juce::String& clipId, Track** owner = nullptr);
juce::String addTrack (Project&, Origin, const juce::String& name);      // "" se já há maxTracks
bool removeTrack (Project&, const juce::String& trackId);
bool placeClip (Project&, const juce::String& trackId, Clip clip);       // sobrescreve o que estiver em [start, start+length)
bool moveClip (Project&, const juce::String& clipId, const juce::String& toTrackId, SamplePos newStart); // usa placeClip; newStart >= 0
bool trimClipStart (Project&, const juce::String& clipId, SamplePos newStart); // mexe start/offset/length; limitado a [start-offset, fim-1]
bool trimClipEnd (Project&, const juce::String& clipId, SamplePos newEnd);     // limitado a [start+1, start-offset+fileLength]
bool splitClip (Project&, const juce::String& clipId, SamplePos at);           // false se at fora de (start, fim)
bool deleteClip (Project&, const juce::String& clipId);
SamplePos projectEnd (const Project&);                                   // maior start+length, 0 se vazio
SamplePos snapToBeat (SamplePos, double bpm, int sampleRate);            // tempo mais próximo

// ProjectJson
juce::var toVar (const Project&);
bool fromVar (const juce::var&, Project&, juce::String& error);          // versao != 1 → erro
bool saveProject (const Project&, const juce::File& projectJson, juce::String& error); // .tmp + rename
bool loadProject (const juce::File& projectJson, Project&, juce::String& error);       // marca Clip::missing se audio/<file> não existe

// ProjectEditor: dono do Project; cada edição guarda instantâneo antes/depois no juce::UndoManager
class ProjectEditor : public juce::ChangeBroadcaster
{
public:
    const Project& project() const;
    void reset (Project);                                                // limpa o histórico
    bool apply (const juce::String& actionName, std::function<bool (Project&)> edit); // false = nada mudou, não entra no histórico
    bool undo(); bool redo(); bool canUndo() const; bool canRedo() const;
};
```

Clipes de uma faixa ficam sempre ordenados por `start` e sem sobreposição. Chaves do JSON em português, no estilo do `sessao.json`: `versao`, `taxa`, `bpm`, `compasso`, `loop{inicio,fim,ligado}`, `faixas[{id,nome,origem,ganhoDb,mudo,solo,armada,clipes[{id,arquivo,inicio,deslocamento,duracao,duracaoArquivo}]}]`.

- [ ] **Step 1: Escrever os testes** (`TimelineModelTests`, um `juce::UnitTest`). Use `sr = 48000`; o clipe `c(file, start, len)` tem `offset = 0` e `fileLength = len`.
  - `placeClip` numa faixa vazia: 1 clipe.
  - `placeClip` de [100,200) sobre [0,300): 3 clipes, [0,100) offset 0, [100,200) o novo, [200,300) offset 200.
  - `placeClip` de [250,400) sobre [0,300): o antigo fica [0,250).
  - `placeClip` que cobre o antigo inteiro: o antigo some.
  - `moveClip` para outra faixa: some da origem e aparece no destino em `newStart`; `newStart` negativo devolve false.
  - `trimClipStart (start=0, len=300)` para 50: start 50, offset 50, length 250. Abaixo de `start - offset` fica limitado.
  - `trimClipEnd` além de `fileLength` fica limitado a `fileLength`.
  - `splitClip` em 120 de [0,300): [0,120) e [120,300) com offset 120. Em 0 ou 300 devolve false.
  - `snapToBeat (30000, 120.0, 48000) == 24000`; `snapToBeat (37000, 120.0, 48000) == 48000`.
  - `addTrack` devolve "" na 17ª faixa.
  - JSON ida e volta: `fromVar (toVar (p))` igual campo a campo. `versao` 2 dá erro.
  - `loadProject` com `arquivo` inexistente em `audio/` → `missing == true` e o projeto carrega.
  - `ProjectEditor`: `apply` de `deleteClip`, depois `undo` volta o clipe e `redo` apaga de novo. `apply` que devolve false não habilita `canUndo`.
- [ ] **Step 2: Rodar e ver falhar.** `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Test` → erro de compilação (arquivos não existem).
- [ ] **Step 3: Implementar** as assinaturas acima.
- [ ] **Step 4: Rodar e ver passar.** Mesmo comando → tudo passa.
- [ ] **Step 5: Commit** — `feat: modelo da timeline (projeto, faixas, clipes, desfazer)`

---

### Task 2: Picos da forma de onda

**Files:**
- Create: `src/timeline/WaveformPeaks.h`, `src/timeline/WaveformPeaks.cpp`, `tests/WaveformPeaksTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**

```cpp
namespace bb::tl {
constexpr int samplesPerPeak = 256;
struct Peaks { std::vector<float> min, max; SamplePos totalSamples = 0; };   // um par por bloco de 256, canais juntos
Peaks computePeaks (juce::AudioFormatReader&);                              // lê em blocos de 65536
class PeakCache                                                             // thread de mensagens; cálculo numa juce::ThreadPool de 1 thread
{
public:
    explicit PeakCache (std::function<void()> onReady);                      // chamado na thread de mensagens quando um arquivo fica pronto
    const Peaks* get (const juce::File&);                                    // nullptr enquanto calcula; dispara o cálculo na primeira vez
};
}
```

- [ ] **Step 1: Testes.** WAV de 1000 amostras (seno ±0,5 em 2 canais; use um helper local como o `writeConstantWav` de `tests/MetronomeTests.cpp`) → `min.size() == 4` (`ceil(1000/256)`), todo `max <= 0.5001`, algum `max > 0.49`, `totalSamples == 1000`. WAV de silêncio → todos 0.
- [ ] **Step 2: Rodar, falhar. Step 3: Implementar. Step 4: Rodar, passar.**
- [ ] **Step 5: Commit** — `feat: picos de forma de onda para a timeline`

---

### Task 3: TimelinePlayer (leitura de disco para filas lock-free)

**Files:**
- Create: `src/engine/TimelinePlayer.h`, `src/engine/TimelinePlayer.cpp`, `tests/TimelinePlayerTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**

```cpp
namespace bb {
struct PlannedClip { juce::File file; tl::SamplePos start = 0, offset = 0, length = 0; };
struct PlaybackPlan
{
    std::array<std::vector<PlannedClip>, tl::maxTracks> slots;
    tl::SamplePos loopStart = 0, loopEnd = 0; bool loopOn = false;
};
PlaybackPlan makePlan (const tl::Project&, const juce::File& audioDir);   // faixa i → slot i; clipes missing ficam fora

class TimelinePlayer
{
public:
    TimelinePlayer();  ~TimelinePlayer();
    void prepare (double sampleRate, int maxBlockSize);          // thread de mensagens, com o motor parado; aloca filas de 1 s estéreo por slot
    void setPlan (PlaybackPlan);                                  // thread de mensagens; a thread de leitura passa a usar o plano novo a partir da posição que já escreveu
    bool cue (tl::SamplePos startPos, int timeoutMs = 500);      // thread de mensagens: esvazia as filas, reposiciona e espera encher >= 250 ms (ou timeout → false)
    void setRunning (bool) noexcept;                              // a thread de leitura só enche quando true ou durante cue
    // thread de áudio:
    void render (juce::AudioBuffer<float>& mixBus, int numSamples) noexcept;   // tira numSamples de cada slot com plano; faltou → silêncio + underrun
    void setSlotGain (int slot, float linear) noexcept;  void setSlotMute (int, bool) noexcept;  void setSlotSolo (int, bool) noexcept;
    float takeSlotPeak (int slot) noexcept;
    std::int64_t getUnderruns() const noexcept;
    void fillNowForTests();                                       // enche as filas na thread chamadora (testes determinísticos)
};
}
```

A thread de leitura é dona dos `AudioFormatReader`, um por arquivo, abertos quando o plano muda. Ela escreve em cada fila a mistura dos clipes do slot na posição de escrita: silêncio entre clipes; com loop ligado e `loopEnd > loopStart`, a posição volta a `loopStart` ao chegar em `loopEnd`. A thread de áudio nunca abre arquivo, nunca aloca e nunca espera. A comunicação usa `juce::AbstractFifo` por slot mais atômicos. Ganho/mudo/solo seguem a regra do `computeTrackGains` (com algum solo ligado, só as faixas em solo tocam).

- [ ] **Step 1: Testes** (rate 48000, bloco 256, WAVs de valor constante feitos no teste):
  - Clipe de valor 0,25 em start 1000, length 2000. `cue(0)` + `fillNowForTests` + render de 12 blocos: as amostras [1000,3000) valem 0,25 e o resto 0.
  - `cue(1500)`: a primeira amostra renderizada vale 0,25 e a amostra 1500 da saída (posição timeline 3000) vale 0.
  - Loop [0,512) com clipe 0,5 em [0,256): a saída repete 256×0,5 e 256×0 por 4 ciclos.
  - Mudo no slot → saída 0. Solo no slot 1 com clipes nos slots 0 e 1 → só o slot 1 soa.
  - Sem chamar `fillNowForTests` (filas vazias) → render dá zeros e `getUnderruns() > 0`.
  - `setPlan` com outro clipe durante o render (alternando `fillNowForTests`/render): sem exceção e, depois de 1 s de amostras, a saída segue o plano novo.
  - Plano com arquivo inexistente: `setPlan` não lança e o slot toca silêncio.
- [ ] **Step 2: Rodar, falhar. Step 3: Implementar. Step 4: Rodar, passar.**
- [ ] **Step 5: Commit** — `feat: TimelinePlayer (leitura de disco para filas lock-free)`

---

### Task 4: Motor com cursor de timeline, tocar a partir da posição, loop e gravar no cursor

**Files:**
- Modify: `src/engine/AudioEngine.h`, `src/engine/AudioEngine.cpp`, `src/rec/Recorder.h`, `src/rec/Recorder.cpp`
- Test: `tests/RecordingTests.cpp`, `tests/MetronomeTests.cpp` (ajustar), `tests/TimelineEngineTests.cpp` (novo)

**Interfaces:**
- Consumes: `TimelinePlayer` (Task 3).
- Produces (`AudioEngine`):
  - `void setTimelinePlayer (TimelinePlayer*) noexcept;` com handshake seq_cst igual ao `setChromeStream`.
  - `bool requestPlayFrom (tl::SamplePos start);` substitui `requestPlay(const TimedMidi*, int)`.
  - `RecordTargets` ganha `tl::SamplePos timelineStart = 0;`.
  - `tl::SamplePos getPlayhead() const noexcept;` (atômico; avança enquanto toca ou grava e dá a volta no loop).
  - `void setLoop (tl::SamplePos start, tl::SamplePos end, bool on) noexcept;` (atômicos; ignorado durante a gravação).
  - `void setExpectedSampleRate (int projectRate) noexcept;` e `bool sampleRateMatches() const noexcept;`. Com taxa diferente, `requestPlayFrom`/`requestRecord` devolvem false.
  - No callback, `timelinePlayer->render (mixBus, n)` entra depois das fontes ao vivo e antes do metrônomo. O clique segue fora da gravação.
  - `metroPos` = playhead: começa em `start` (tocar) ou em `timelineStart` (gravar), negativo só durante a contagem.
- Produces (`Recorder`):
  - `startRecording (const juce::File& takeDir, const Metadata&, tl::SamplePos timelineStart, juce::String& error)`: grava direto em `takeDir`, sem criar subpasta com data.
  - `Take` ganha `tl::SamplePos timelineStart` e `std::vector<std::pair<tl::Origin, juce::File>> files` (os WAVs que saíram).
  - `startPlayback` e o caminho MIDI de reprodução saem.

- [ ] **Step 1: Testes** (`TimelineEngineTests`, reaproveitando o padrão `Harness`/`FakeDevice` de `RecordingTests.cpp`; copie os helpers para o arquivo novo ou mova para `tests/TestHelpers.h`):
  - Player com clipe 0,25 em [48000, 96000). `requestPlayFrom(24000)` + blocos: a saída fica 0 por 24000 amostras e depois 0,25; `getPlayhead()` avança `n` por bloco a partir de 24000.
  - Loop [0, 4800) ligado: depois de 10000 amostras, `getPlayhead() < 4800`.
  - `requestRecord` com `timelineStart = 96000` e clipe tocando: o player toca durante a gravação, o `bateria.wav` sai com a duração do take, e `metroPos` começa em 96000 (primeiro clique alinhado ao tempo 4 a 120 bpm: amostra 96000 é múltiplo de 24000 → clique na primeira amostra depois da contagem).
  - `setExpectedSampleRate(44100)` com o dispositivo a 48000 → `requestPlayFrom` devolve false.
  - Os testes atuais de gravação e metrônomo continuam passando. Ajuste só o que a remoção de `requestPlay` exigir.
- [ ] **Step 2: Rodar, falhar. Step 3: Implementar. Step 4: Rodar, passar** (todos os testes).
- [ ] **Step 5: Commit** — `feat: motor com cursor de timeline, loop e gravação no cursor`

---

### Task 5: Projeto no app (abrir, criar, salvar automático, take vira clipe)

**Files:**
- Create: `src/timeline/ProjectSession.h`, `src/timeline/ProjectSession.cpp`, `tests/ProjectSessionTests.cpp`
- Modify: `src/ui/MainComponent.h`, `src/ui/MainComponent.cpp`, `CMakeLists.txt`

**Interfaces:**

```cpp
namespace bb::tl {
class ProjectSession                   // thread de mensagens
{
public:
    explicit ProjectSession (ProjectEditor&);
    bool create (const juce::File& folder, int sampleRate, juce::String& error);   // cria pasta, audio/, projeto.json, 1 faixa "Bateria" (origem bateria, armada)
    bool open (const juce::File& folder, juce::String& error);
    juce::File folder() const; juce::File audioDir() const; juce::String name() const;
    juce::File nextTakeDir();                                                     // audio/take-N (N = maior existente + 1)
    void addRecordedTake (const Take&);     // para cada arquivo: faixa armada da mesma origem (a 1ª) recebe placeClip em take.timelineStart; sem faixa armada → cria uma
    bool importOldTakeFolder (const juce::File& takeFolder, juce::String& error); // copia para audio/take-N e cria clipes em 0 por origem
    void scheduleSave();                    // 500 ms depois (juce::Timer), saveProject
};
}
```

- `MainComponent`: na abertura, abre `projeto.ultimo` (configuração) ou, se não houver, cria `Projeto AAAA-MM-DD` na pasta de gravação na primeira gravação ou importação. Cada mudança do `ProjectEditor` faz `scheduleSave` e `player.setPlan (makePlan (...))`, e espelha `gainDb`/`mute`/`solo` nos atômicos do player. `toggleRecord`: `nextTakeDir`, `cue(playhead)`, `requestRecord` com `timelineStart = playhead`; ao terminar, `addRecordedTake` por `editor.apply (L"Gravar", …)`. `togglePlay`: `cue(playhead)` → `requestPlayFrom`. Sem arquivos no take (tudo silêncio é válido), nada muda.
- Cabeçalho: nome do projeto no lugar do subtítulo fixo (`·  Ensaio 25/11`, como no mockup).

- [ ] **Step 1: Testes** (pastas temporárias):
  - `create`: produz `projeto.json` e `audio/`, com 1 faixa armada de origem bateria.
  - `nextTakeDir`: duas vezes seguidas dá `take-1`, depois `take-2` (depois de criar a primeira).
  - `addRecordedTake` com `bateria.wav` e `entrada-1.wav`: o clipe da bateria cai na faixa Bateria em `timelineStart`, e é criada uma faixa `entrada1` com o outro clipe.
  - `importOldTakeFolder` de uma pasta no layout antigo: arquivos copiados e clipes em 0.
  - `open` de um projeto salvo devolve o mesmo modelo.
- [ ] **Step 2: Rodar, falhar. Step 3: Implementar. Step 4: Rodar, passar.**
- [ ] **Step 5: Commit** — `feat: projeto da timeline no app (criar, abrir, salvar, take vira clipe)`

---

### Task 6: Importar áudio

**Files:**
- Create: `src/timeline/AudioImporter.h`, `src/timeline/AudioImporter.cpp`, `tests/AudioImporterTests.cpp`
- Modify: `CMakeLists.txt`

**Interfaces:**

```cpp
namespace bb::tl {
struct ImportResult { bool ok = false; juce::String error; juce::File file; SamplePos length = 0; };
ImportResult convertToProjectWav (const juce::File& source, const juce::File& destDir, int projectRate,
                                  const std::function<bool (float)>& progress = {});   // WAV 24 bits estéreo; mono duplica; reamostra com juce::LagrangeInterpolator; nome único em destDir
}
```

Formatos: os de `AudioFormatManager::registerBasicFormats()` (WAV, AIFF, FLAC, Ogg, MP3 no Windows). Roda numa `juce::Thread` chamada pela interface (Task 8).

- [ ] **Step 1: Testes:**
  - WAV mono 44100 Hz com 44100 amostras → saída estéreo a 48000, `length` dentro de 48000 ± 2, os dois canais iguais.
  - WAV estéreo 48000 → mesma duração, amostras iguais dentro de 1e-4 (sem reamostrar).
  - Arquivo inexistente ou que não é áudio → `ok == false` com `error` não vazio.
  - Nome repetido no destino → ganha sufixo ` (2)`.
- [ ] **Step 2: Rodar, falhar. Step 3: Implementar. Step 4: Rodar, passar.**
- [ ] **Step 5: Commit** — `feat: importar áudio para o projeto`

---

### Task 7: Exportar a mixagem da timeline

**Files:**
- Create: `src/timeline/TimelineExporter.h`, `src/timeline/TimelineExporter.cpp`, `tests/TimelineExporterTests.cpp`
- Modify: `src/rec/MixExporter.h/.cpp` (extrair para função compartilhada a parte de normalizar e gravar: pico > 0 dBFS → normaliza a -1 dBFS, escreve `.tmp.wav` e move), `CMakeLists.txt`

**Interfaces:**

```cpp
namespace bb::tl {
mixexport::Result exportProject (const Project&, const juce::File& audioDir, const juce::File& outFile,
                                 float masterGain, const std::function<bool (float)>& progress = {});
// de 0 até projectEnd; ganho/mudo/solo das faixas (mesma regra de solo); clipes missing ficam fora
}
```

- [ ] **Step 1: Testes:**
  - Duas faixas, clipe 0,25 em [0,1000) e clipe 0,25 em [500,1500) → 1500 amostras, [500,1000) vale 0,5.
  - Faixa muda fica fora. Solo numa faixa → só ela.
  - Soma acima de 0 dBFS → `appliedGain < 1` e pico do arquivo ≈ -1 dBFS.
  - Projeto vazio → `ok == false` com erro claro.
  - Os testes atuais de `MixExporter` continuam passando.
- [ ] **Step 2: Rodar, falhar. Step 3: Implementar. Step 4: Rodar, passar.**
- [ ] **Step 5: Commit** — `feat: exportar a mixagem da timeline`

---

### Task 8: TimelineView e página Gravar

**Files:**
- Create: `src/ui/TimelineView.h`, `src/ui/TimelineView.cpp`
- Modify: `src/ui/MainComponent.h/.cpp`, `src/ui/TransportBar.h/.cpp`, `src/Main.cpp` (`--shot` aceita `--projeto=<pasta>` para abrir um projeto de teste), `CMakeLists.txt`

**Interfaces:**
- Consumes: `ProjectEditor`, `ProjectSession`, `PeakCache`, `AudioImporter`, `exportProject`, `AudioEngine::getPlayhead`.
- Produces: `class TimelineView : public juce::Component, public juce::FileDragAndDropTarget, private juce::ChangeListener` com `TimelineView (tl::ProjectEditor&, tl::PeakCache&)`; `std::function<tl::SamplePos()> getPlayhead`; `std::function<void (tl::SamplePos)> onSeek`; `std::function<void (juce::StringArray)> onFilesDropped`; `std::function<void (int trackIndex)> onArmChanged`.
- `TransportControl` ganha `virtual void setLoopOn (bool) = 0;`, e o `TransportSnapshot` ganha `bool loopOn` e `double playheadSeconds` (o relógio passa a mostrar o playhead). A barra ganha o botão de loop (ícone `repeat`) entre ● e o relógio, como no mockup.

Layout e interação (mockup "Gravar (timeline)"):
- Barra de ferramentas da página (52px): título `Gravar`, `N faixas · mm:ss`, botões `Projeto` (menu: Novo, Abrir…, Abrir take antigo…, Abrir pasta), `+ Faixa` (menu de origens), `Importar áudio`, `Mixer` (mostra ou esconde o painel do mixer de fontes ao vivo, com os controles de hoje: faixas ao vivo, master, saída, compensação, detalhes do metrônomo; tecla F5) e `Exportar mix` (primary).
- Régua (28px) com números de compasso. Clique = posiciona o playhead (`onSeek`). Arrastar na régua = define a região de loop (destacada em `accent-soft`).
- Cabeçalho de faixa (260px, linha de 92px): bolinha da cor da origem, nome (duplo clique renomeia), botões ● armar / M / S, origem em texto pequeno (`Entrada 1 · UMC22`), medidor, e botão `⋯` com menu (Renomear, Apagar faixa).
- Clipes: fundo da cor da origem a 12%, borda da cor, nome (`Take 3`, ou o nome do arquivo importado) e forma de onda do `PeakCache`. Clipe ausente: riscado, com o texto `L"arquivo ausente"`.
- Clique no clipe = seleciona. Arrastar o corpo = move, inclusive para outra faixa, com encaixe na batida quando `Encaixe` está ligado (padrão ligado; Alt desliga durante o arrasto). Arrastar as bordas (8px) = apara. Tecla `S` = divide o selecionado no playhead. `Delete` = apaga. Ctrl+Z / Ctrl+Y = desfazer e refazer. Toda edição passa por `ProjectEditor::apply`.
- Ctrl+roda = zoom horizontal; Shift+roda = rolar no tempo; roda = rolar entre faixas. Playhead em linha azul de 2px, seguindo durante a reprodução.
- Soltar arquivos de áudio na timeline ou usar `Importar áudio`: importa numa `juce::Thread` (progresso na linha de status) e põe o clipe no playhead, na faixa selecionada ou numa faixa `importado` nova.

- [ ] **Step 1: Implementar.**
- [ ] **Step 2: Testes** — `scripts/build.ps1 -Test` → tudo passa.
- [ ] **Step 3: Conferir na tela sem abrir janela.** Com um script de teste, crie em pasta temporária um projeto de 4 faixas (Bateria, Guitarra/entrada1, Teclado/importado, Chrome) com WAVs de seno curtos. Rode `"Backbeat Studio.exe" --shot=<png> --modo=gravar --tamanho=1440x900 --projeto=<pasta>` com `BACKBEAT_DATA` temporário, e repita em 1100x700. Leia os PNGs e compare com o mockup: nada sobreposto, formas de onda visíveis.
- [ ] **Step 4: Commit** — `feat: timeline na página Gravar`

---

### Task 9: Fechamento (docs, instalar, publicar)

**Files:**
- Modify: `CHANGELOG.md`, `README.md`, `CLAUDE.md`

- [ ] **Step 1:** No CHANGELOG (Não lançado): timeline com faixas e clipes, gravar no cursor ouvindo o que já foi gravado, importar áudio, editar com desfazer, loop, exportar a timeline, e "Tocar" que agora toca o áudio gravado em vez de refazer a bateria pelo MIDI. No README: o que o modo Gravar faz e as teclas S, Delete, Ctrl+Z/Y e F5. No CLAUDE.md: as regras novas que valem para o futuro (`TimelinePlayer` é a única ponte disco→áudio, o projeto em `projeto.json` v1 com caminhos relativos a `audio/`, `--projeto=` no `--shot`).
- [ ] **Step 2:** `scripts/build.ps1 -Test` → tudo passa.
- [ ] **Step 3:** Commit `docs: fase 2 (timeline)`.
