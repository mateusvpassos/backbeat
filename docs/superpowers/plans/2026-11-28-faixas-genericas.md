# Faixas genéricas Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Faixa da timeline com nome livre e origem escolhida (Nenhuma, Bateria, Entrada mono/estéreo, Programa), e cada faixa sendo o próprio canal do mixer (volume, mudo, solo, ouvir, medidor); painel Mixer fixo sai.

**Architecture:** `tl::Origin` vira `tl::Source`. O motor troca os 4 canais fixos (`TrackId`) por `tl::maxTracks` canais de faixa indexados como os slots do `TimelinePlayer`; o player passa a entregar cada slot cru num barramento de slots e o motor soma reprodução + origem ao vivo com o ganho da faixa. A bateria ao vivo soa sempre por um barramento próprio. Captura por processo vira um gerenciador de até 4 programas. Gravação vira um `DiskWriter` por faixa armada.

**Tech Stack:** C++20, JUCE 8.0.15, CMake, testes `juce::UnitTest` em `tests/` (alvo `BackbeatTests`).

**Spec:** `docs/superpowers/specs/2026-11-28-faixas-genericas-design.md`

## Global Constraints

- Regras do `CLAUDE.md` do repo valem integralmente: thread de áudio sem alocação, sem lock bloqueante, sem I/O, sem log; troca de ponteiro usado pelo áudio por handshake seq_cst (padrão `setChromeStream`/`setTimelinePlayer`).
- Textos com acento: `L"..."` ou `juce::String::fromUTF8`. Títulos em maiúsculas com `theme::upper()`.
- `tl::maxTracks = 16`; até `maxAppSources = 4` programas capturados ao mesmo tempo.
- `projeto.json` sobe para v2; v1 continua abrindo (bateria→drums, chrome→app `chrome.exe`, entrada1→input canal 0 mono, entrada2→input canal 1 mono, importado→none).
- Índice de entrada no modelo = índice do canal em `device->getInputChannelNames()` (todos os canais). A conversão para o índice entre canais ativos (o que chega no callback) é feita na thread de mensagens ao publicar para o motor; canal inativo/inexistente = origem indisponível (silêncio, gravação grava silêncio).
- "Ouvir" padrão: ligado para Programa, desligado para Entrada; Bateria e Nenhuma não têm "ouvir".
- Build/teste: `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Test` (Git Bash). Todos os testes passando ao fim de cada task.
- Commits na `main`, mensagem em português, sem push até a revisão final. Repo tem `autocrlf=true`: não reescrever arquivos inteiros só por fim de linha.

## Review Focus

1. Trocar a origem de uma faixa (ou apagar uma faixa do meio) com a reprodução rodando: nada de estalo nem leitura de slot errado; faixa i do modelo sempre = canal i do motor = slot i do player depois do sync. (Teste na Task 2: mudar origem/ganho de um slot entre blocos não afeta os outros.)
2. Faixa de Entrada cujo canal deixou de estar ativo / dispositivo com menos canais: silêncio no monitor, gravação ainda gera WAV do tamanho certo (silêncio). (Teste na Task 3.)
3. Duas faixas armadas com a mesma origem: dois WAVs iguais, com nomes distintos, cada um vira clipe na sua faixa. (Testes nas Tasks 3 e 4.)
4. Projeto v1 aberto e salvo de novo: origem, nomes, clipes e ganhos preservados, arquivo sai v2. (Teste na Task 1.)
5. Solo numa faixa sem som com a bateria tocando ao vivo: o barramento da bateria continua soando; as outras faixas calam. (Teste na Task 2.)

---

### Task 1: Modelo `Source` e projeto v2

**Files:**
- Modify: `src/timeline/Project.h`, `src/timeline/Project.cpp`, `src/timeline/ProjectJson.cpp`, `src/timeline/ProjectSession.h/.cpp` (tipo `TakeFiles`, take antigo), `src/timeline/TimelineExporter.cpp` (se usar origin), e os usos de `Origin` em `src/ui/*` e `src/rec/*` só o mínimo para compilar (comportamento igual ao de hoje).
- Test: `tests/TimelineModelTests.cpp`, `tests/ProjectSessionTests.cpp`

**Interfaces:**
- Produces (namespace `bb::tl`):
  ```cpp
  enum class SourceKind { none, drums, input, app };
  struct Source {
      SourceKind kind = SourceKind::none;
      int inputLeft = -1, inputRight = -1;   // canal do dispositivo; inputRight -1 = mono
      juce::String appExe;                   // ex. "chrome.exe" (minúsculas)
      bool operator== (const Source&) const;
      bool isStereo() const;                 // drums/app sempre; input se inputRight >= 0
      bool canRecord() const;                // kind != none
      bool canMonitor() const;               // input ou app
  };
  Source drumsSource(); Source inputSource (int left, int right = -1); Source appSource (const juce::String& exe);
  juce::String sourceDefaultName (const Source&);   // "Bateria", "Entrada 1", "Entrada 1+2", "chrome", "Faixa"
  std::uint32_t sourceColour (SourceKind);           // mesmas cores das origens de hoje (drums=laranja, app=cor do chrome, input=cor das entradas, none=cor do importado)
  struct Track { juce::String id, name; Source source; float gainDb = 0; bool mute = false, solo = false, armed = false, monitor = false; std::vector<Clip> clips; };
  juce::String addTrack (Project&, const Source&, const juce::String& name);  // monitor = source.kind == app
  bool setTrackSource (Project&, const juce::String& trackId, const Source&); // ajusta monitor ao padrão da origem nova; desarma se kind none
  ```
  `Origin`, `originId/Label/Colour` são removidos.
- `ProjectSession::TakeFiles` vira `std::vector<std::pair<Source, juce::File>>` só para o take antigo (bateria.wav→drums, chrome.wav→app chrome.exe, entrada-N.wav→input N-1 mono); `placeCopiedTake` coloca na 1ª faixa com a mesma `Source` (cria uma com `sourceDefaultName` se não houver).

- [ ] **Step 1: Testes que falham** em `TimelineModelTests.cpp`:
  - `addTrack (p, appSource ("chrome.exe"), "x")` → `monitor == true`; com `inputSource (0)` → `monitor == false`.
  - `setTrackSource` para `Source{}` numa faixa armada → `armed == false`; para `appSource` → `monitor == true`.
  - `sourceDefaultName (inputSource (0, 1)) == "Entrada 1+2"`, `inputSource (2) → "Entrada 3"`, `appSource ("spotify.exe") → "spotify"`.
  - JSON ida e volta: faixa `inputSource (2, 3)` com `monitor`, `gainDb = -6`, `solo` → igual depois de salvar/ler; arquivo tem `"versao": 2`.
  - Leitura de v1 (string JSON literal no teste com as 5 origens antigas `bateria/chrome/entrada1/entrada2/importado`) → as 5 `Source` da migração; salvar de novo sai v2 com nomes, clipes e ganhos iguais.
  - Em `ProjectSessionTests.cpp`: take antigo com `entrada-2.wav` vira clipe numa faixa `inputSource (1)`.
- [ ] **Step 2:** Rodar `scripts/build.ps1 -Test` → falha de compilação/asserção nos testes novos.
- [ ] **Step 3:** Implementar o modelo e o JSON v2. Formato no JSON: objeto `"origem": { "tipo": "nenhuma|bateria|entrada|programa", "esq": n, "dir": n, "exe": "..." }`, campo `"ouvir"`. Adaptar usos na UI/Recorder mapeando para o comportamento atual (ex.: onde a UI testava `Origin::entrada1`, testar `kind == input && inputLeft == 0`), sem mudar a interface ainda.
- [ ] **Step 4:** `scripts/build.ps1 -Test` → todos passam.
- [ ] **Step 5:** Commit `timeline: origem genérica por faixa (Source) e projeto.json v2`.

### Task 2: Canais de faixa no motor (reprodução, ouvir, solo, barramento da bateria)

**Files:**
- Modify: `src/engine/AudioEngine.h/.cpp`, `src/engine/TimelinePlayer.h/.cpp`, `src/ui/MainComponent.cpp` (só para compilar: sync mínimo das faixas para os canais, ver abaixo)
- Test: `tests/RecordingTests.cpp` (MixerTest), `tests/TimelineEngineTests.cpp`, `tests/TimelinePlayerTests.cpp`

**Interfaces:**
- Produces (`bb::AudioEngine`, thread de mensagens):
  ```cpp
  struct LiveSource { tl::SourceKind kind = tl::SourceKind::none; int left = -1, right = -1; /* índice entre canais ATIVOS; -1 = indisponível */ int appSlot = -1; };
  void setTrackSource (int slot, const LiveSource&) noexcept;   // atômicos por campo; o áudio lê no começo do bloco
  void setTrackGain (int slot, float linear) noexcept;
  void setTrackMute (int slot, bool) noexcept;
  void setTrackSolo (int slot, bool) noexcept;
  void setTrackMonitor (int slot, bool) noexcept;
  float takeTrackPeak (int slot) noexcept;  bool takeTrackClip (int slot) noexcept;
  void setDrumBusGain (float linear) noexcept;  float takeDrumBusPeak() noexcept;
  void setMasterGain (float) noexcept;  // já existe
  ```
  `TrackId`/`numTracks`/`numInputTracks`/`setInputMonitor`/`setInputChannel` saem.
- `TimelinePlayer::render (juce::AudioBuffer<float>& slotBus, int numSamples) noexcept` escreve o slot i nos canais `2i, 2i+1` de `slotBus` (sem ganho, sem somar); `setSlotGain/Mute/Solo/takeSlotPeak` saem. O motor aloca `slotBus` (2 × `tl::maxTracks` canais) em `allocateBuffers`.

Regras no bloco (thread de áudio):
- Ganho do canal = 0 se mudo, ou se há solo em algum canal e este não está em solo; senão `gain`.
- Canal i soma em `mixBus`: `slotBus[i] * ganho` + (se `monitor` e `kind` input/app) origem ao vivo × ganho. Entrada mono vai igual para L e R.
- Bateria ao vivo: saída do plugin × `drumBusGain` direto no `mixBus`, independente de solo/mudo das faixas.
- Pico do canal: origem ao vivo antes do fader se `monitor` ou armada-gravando (Task 3); senão reprodução depois do fader.
- Programa ao vivo nesta task: usa o fluxo/`DriftResampler` existente do Chrome como `appSlot 0` (Task 3 generaliza para 4).
- MainComponent (mínimo para compilar e manter o app funcionando): função `syncEngineTracks()` chamada onde hoje roda o sync de `setSlotGain` (≈ linha 2113) que, para cada slot i < `p.tracks.size()`, publica `LiveSource` (convertendo canal do dispositivo → índice ativo), ganho (`dbToGain (gainDb)`), mudo, solo, monitor; slots sem faixa recebem `LiveSource{}` e ganho 0. Bateria do mixer antigo passa a alimentar `setDrumBusGain`.

- [ ] **Step 1: Testes que falham** (motor com `FakeDevice`, sem plugin onde possível; reaproveitar helpers de `TestHelpers.h`, estendendo `FakeDevice` com nomes/máscara de entradas se precisar):
  - `MixerTest` "entrada mono ouvida no canal 3": slot 3 com `LiveSource{input, 0, -1}`, monitor on, ganho 0.5 → saída L e R = entrada × 0.5 × master.
  - "entrada estéreo": `LiveSource{input, 0, 1}` → L = in0×g, R = in1×g.
  - "solo entre faixas": slots 0 e 1 ouvindo entradas diferentes, solo no 1 → só o 1 na saída.
  - "solo não cala a bateria": plugin falso tocando + solo num slot vazio → saída = bateria × drumBusGain.
  - "monitor desligado não soma origem ao vivo" e "canal indisponível (left = -1) = silêncio".
  - `TimelineEngineTests`: clipe no slot 2 com ganho 0.25 e mudo no slot 0 → saída = clipe × 0.25; trocar a origem do slot 5 entre blocos não muda a saída do slot 2.
  - `TimelinePlayerTests`: adaptar para ler `slotBus` (canais 2i/2i+1) em vez do mix.
- [ ] **Step 2:** `scripts/build.ps1 -Test` → falham.
- [ ] **Step 3:** Implementar no motor/player/MainComponent conforme acima.
- [ ] **Step 4:** `scripts/build.ps1 -Test` → todos passam.
- [ ] **Step 5:** Commit `motor: canal por faixa (reprodução + origem ao vivo), barramento da bateria`.

### Task 3: Gravação por faixa e até 4 programas no motor

**Files:**
- Modify: `src/engine/AudioEngine.h/.cpp`, `src/rec/Recorder.h/.cpp`, `src/capture/ChromeCapture.h/.cpp` → renomear para `src/capture/AppCaptures.h/.cpp` (CMakeLists.txt), `src/ui/MainComponent.cpp` (só para compilar/usar a API nova)
- Test: `tests/RecordingTests.cpp`

**Interfaces:**
- Produces:
  ```cpp
  constexpr int maxAppSources = 4;
  struct RecordTargets {
      DiskWriter* trackWriters[tl::maxTracks] {};   // nulo = faixa não grava
      int pluginLatency = 0, inputCompensation = 0, countInBeats = 0;
      tl::SamplePos timelineStart = 0;
  };
  void AudioEngine::setAppStream (int appSlot, LoopbackStream*) noexcept;   // handshake seq_cst por slot
  const DriftResampler& AudioEngine::getAppResampler (int appSlot) const noexcept;
  // Recorder
  struct TrackRecordSpec { juce::String trackId, fileStem; int slot = 0; tl::Source source; };
  // Recorder::Metadata: sai recordChrome/chromeProcess/recordInput/inputName; entra std::vector<TrackRecordSpec> tracks.
  // Recorder::Take::files vira std::vector<std::pair<juce::String /*trackId*/, juce::File>>.
  // AppCaptures (thread de mensagens):
  class AppCaptures { public: explicit AppCaptures (AudioEngine&);
      void setWanted (const juce::StringArray& exes);   // até 4 distintos (minúsculas); o resto fica sem slot
      int slotFor (const juce::String& exe) const;      // -1 sem slot
      bool isCapturing (const juce::String& exe) const; juce::String statusFor (const juce::String& exe) const;
      void poll(); void restart(); };
  juce::StringArray listRunningApps();                   // exes com janela visível, sem duplicatas, ordenados (Win32 EnumWindows)
  ```
- Regras de gravação (thread de áudio): writer da faixa recebe a origem ao vivo do slot antes do fader, travada no início da gravação; input descarta `inputCompensation` amostras no começo; drums/app descartam `pluginLatency` (como hoje bateria/Chrome); sempre escreve (silêncio se origem indisponível ou sem plugin) para todos os WAVs terem o mesmo início e tamanho; mono = 1 canal.
- Recorder: um `DiskWriter` por spec, arquivo `<takeDir>/<fileStem>.wav`; `fileStem` vem sanitizado e único da UI (Task 5), mas o Recorder recusa stems repetidos. `bateria.mid` quando alguma spec é drums. `sessao.json` lista as faixas gravadas.
- `AppCaptures` mantém a lógica de reconexão do `ChromeCapture` (tenta a cada 2 s, reinicia ao mudar taxa) por slot; a alocação de slots é estável (exe que continua desejado mantém o slot).

- [ ] **Step 1: Testes que falham** em `RecordingTests.cpp` (adaptar `RecordingSyncTest`/`MixerTest` à API nova):
  - Duas faixas armadas com drums (slots 0 e 4) → dois WAVs idênticos amostra a amostra, alinhados com o .mid (o teste de latência existente roda por faixa).
  - Entrada mono adiantada pela compensação e com o tamanho da bateria (teste existente, via `trackWriters`).
  - Entrada estéreo `{0,1}` → WAV de 2 canais = in0/in1.
  - Entrada indisponível (`left = -1`) armada → WAV de silêncio com o mesmo tamanho dos outros.
  - App no slot 2 do motor (`setAppStream (2, stream)`) gravado numa faixa → igual ao teste do chrome.wav de hoje.
  - Teste puro de `AppCaptures` só da alocação de slots, se ela for separável sem COM (função livre `assignAppSlots (const juce::StringArray& current, const juce::StringArray& wanted)` → slots estáveis, máximo 4).
- [ ] **Step 2:** `scripts/build.ps1 -Test` → falham.
- [ ] **Step 3:** Implementar motor, Recorder, AppCaptures; MainComponent passa a montar `Metadata::tracks` das faixas armadas (stems provisórios = id da faixa até a Task 5) e chama `AppCaptures::setWanted` com os exes das faixas.
- [ ] **Step 4:** `scripts/build.ps1 -Test` → todos passam.
- [ ] **Step 5:** Commit `gravação: um arquivo por faixa armada; captura de até 4 programas`.

### Task 4: Take vira clipes por faixa

**Files:**
- Modify: `src/timeline/ProjectSession.h/.cpp`
- Test: `tests/ProjectSessionTests.cpp`

**Interfaces:**
- Consumes: `Recorder::Take::files` (trackId → arquivo) da Task 3.
- Produces: `int ProjectSession::addRecordedTake (const Recorder::Take&)`: cada arquivo vira clipe em `take.timelineStart` na faixa com aquele id; faixa apagada durante a gravação → cria faixa nova com a origem `Nenhuma` e o nome do arquivo. Um passo de desfazer ("Gravar"). Devolve quantos ficaram fora (limite de faixas).

- [ ] **Step 1: Testes que falham:** take com 2 arquivos para 2 faixas da mesma origem → cada clipe na sua faixa, em `timelineStart`; take com id inexistente → faixa nova; um Ctrl+Z desfaz os dois clipes.
- [ ] **Step 2:** Rodar → falham.
- [ ] **Step 3:** Implementar.
- [ ] **Step 4:** Rodar → passam.
- [ ] **Step 5:** Commit `projeto: take gravado vira clipe na faixa que gravou`.

### Task 5: Cabeçalho da faixa (origem, ouvir, volume, nome) e fim do painel Mixer

**Files:**
- Modify: `src/ui/TimelineView.h/.cpp`, `src/ui/TimelineInteraction.cpp` (se o cabeçalho mudar de largura), `src/ui/MainComponent.h/.cpp`, `src/ui/TransportBar.h/.cpp`, `src/ui/ChannelStrip.*` (remover se ficar sem uso), `src/ui/Icons.cpp` (ícone de fone se faltar: Lucide `headphones`)
- Test: `tests/ShellModelTests.cpp` (funções puras novas), conferência visual por `--shot`

**Interfaces:**
- Produces (funções puras, testáveis, em `src/ui/ShellModel.h/.cpp` ou arquivo novo `src/ui/TrackSourceMenu.h/.cpp`):
  ```cpp
  juce::String sourceCaption (const tl::Source&, const juce::StringArray& inputNames, const juce::String& pluginName); // "Entrada 1+2 · In 1 / In 2", "Bateria · SSD5", "chrome.exe"
  juce::String uniqueFileStem (const juce::String& trackName, const juce::StringArray& taken);   // sanitiza (sem \/:*?"<>|), vazio→"faixa", repete→"nome-2"
  ```
- Cabeçalho (altura atual mantida ou o mínimo para caber): linha 1 = nome (Label editável no duplo clique, edição vira `renameTrack`), "⋯"; linha 2 = botão de origem (texto `sourceCaption`, vermelho `theme::danger` se indisponível: canal fora de `inputNames`/inativo, programa sem captura ativa) que abre o menu; armar, M, S, ouvir (fone, só se `canMonitor()`), slider de volume compacto (−60..+6 dB, duplo clique = 0 dB), medidor (`engine.takeTrackPeak (slot)`).
- Menu de origem (também usado por "Nova faixa"): `Nenhuma` / `Bateria` / submenu `Entrada` (cada canal ativo mono pelo nome, depois pares consecutivos 1+2, 3+4...) / submenu `Programa` (`listRunningApps()` + "Outro..." que pede o nome do .exe num `AlertWindow`). Trocar origem só parado (botão desabilitado gravando/tocando); passa por `ProjectEditor::apply (L"Trocar origem", setTrackSource)`. Nova faixa: `addTrack (p, source, sourceDefaultName (source))`.
- Painel Mixer, botão "Mixer", toggle "Capturar o áudio do Chrome" e campo do .exe saem. Volume master → `TransportBar` (slider compacto ao lado do medidor, persistido em `mixer.masterDb`). Volume da bateria → página Bateria (persistido em `bateria.volumeDb`, padrão = `mixer.drumsDb` antigo se existir). Ajuste fino da compensação e status das capturas (`AppCaptures::statusFor` de cada programa em uso) → seção de configurações de áudio existente.
- Stems de gravação = `uniqueFileStem (nome da faixa, já usados no take)`.

- [ ] **Step 1: Testes que falham** (`ShellModelTests.cpp`): `sourceCaption` dos 4 tipos (incluindo canal fora da lista → texto com "indisponível"); `uniqueFileStem ("Voz: 1", {})` → `"Voz 1"` ou `"Voz_1"` (escolher um e testar), `("Voz", {"Voz"})` → `"Voz-2"`, `("", {})` → `"faixa"`.
- [ ] **Step 2:** Rodar → falham.
- [ ] **Step 3:** Implementar UI conforme acima.
- [ ] **Step 4:** `scripts/build.ps1 -Test` → passam. Conferir tela: projeto de teste com 4 faixas (Bateria, Entrada 1+2, chrome.exe, Nenhuma) criado num `BACKBEAT_DATA` temporário, `"build/.../Backbeat Studio.exe" --shot=<scratchpad>/gravar.png --modo=gravar --tamanho=1400x800 --projeto=<pasta>`; ler o PNG; também `--modo=bateria`. Nada cortado, origem legível.
- [ ] **Step 5:** Commit `interface: origem, ouvir e volume no cabeçalho da faixa; sai o painel Mixer`.

### Task 6: Documentação

**Files:** `README.md`, `CHANGELOG.md` (Não lançado), `CLAUDE.md` (regras de Mixer/Chrome/Timeline/Projeto atualizadas para canal por faixa, `AppCaptures`, `Source`, v2).

- [ ] **Step 1:** Atualizar os três; remover menções a "Mixer (F5)" com canais fixos e ao toggle do Chrome. Se F5 abria o mixer, decidir: F5 sem função ou foca a timeline (registrar no CHANGELOG).
- [ ] **Step 2:** `scripts/build.ps1 -Test` → passam.
- [ ] **Step 3:** Commit `docs: faixas genéricas`.
