# Fase 4 — Looper Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Looper do Riff no Backbeat Studio: até 12 loops gravados do sinal ao vivo de uma faixa, esperar som, overdub com desfazer, aparar, mandar para a timeline, salvo no projeto.

**Architecture:** Lógica pura em `src/looper/LooperMath` (testável). Na thread de áudio, `engine/LooperEngine` (dono do relógio do looper) toca buffers publicados por troca atômica com handshake e manda o sinal da faixa de origem para uma fila de gravação (`AbstractFifo`) com a posição em amostras. Na thread de mensagens, `looper/LooperSession` consome a fila, monta camadas, soma, publica e grava os WAVs numa thread de disco.

**Tech Stack:** C++20, JUCE 8.0.15, `juce::UnitTest`.

**Spec:** `docs/superpowers/specs/2026-12-01-fase4-looper-design.md`

## Global Constraints

- Regras do `CLAUDE.md` do repo (thread de áudio sem alocação/lock bloqueante/I/O/log; trocas de ponteiro por handshake seq_cst; disco em thread separada; `L"..."`; `theme::upper()`; arquivos com CRLF no índice — conferir `git diff --cached --stat`).
- Até 12 loops; múltiplos 1/2/4/8; mín. 0,25 s livre / 1 compasso sincronizado; pré-rolagem 30 ms; limiar padrão −36 dB (−60..−12); fade de 256 amostras (ou n/4 se menor) só nas camadas de overdub; mudo com rampa de 10 ms; volume por loop 0..1,2 (padrão 0,9).
- Sinal gravado pelo loop = origem ao vivo da faixa antes do fader, com o mesmo descarte de começo da gravação da faixa (`recordSkipFor`).
- Build/teste: `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Test`. Commits na `main`, sem push.

## Review Focus

1. Overdub fechando no meio da volta e passando da emenda: a parte que passa soma no começo (circular) sem estalo. (Teste na Task 1, `wrapLayer`.)
2. Loop 2× gravado depois do mestre: começa na volta certa e fica alinhado (fase comum). (Teste na Task 3.)
3. Faixa de origem apagada com o loop armado/gravando: cancela sem travar; loop com camadas continua tocando. (Teste na Task 3.)
4. Projeto salvo com loops e reaberto: mesmas camadas, tamanhos, volumes, mudos e origem. (Teste na Task 3.)
5. Aparar com o looper tocando: sem pulo de fase (âncora ajustada). (Teste na Task 1 `rotateCrop` + Task 3 âncora.)

---

### Task 1: Matemática do looper (pura)

**Files:** Create `src/looper/LooperMath.h/.cpp` (CMake app + testes). Test: `tests/LooperMathTests.cpp`.

**Interfaces (Produces, `bb::looper`):**
```cpp
using Pos = std::int64_t;                                   // amostras
Pos nextBoundary (Pos after, Pos anchor, Pos length);       // anchor + ceil((after-anchor)/length)*length; after <= anchor → anchor
Pos phase (Pos t, Pos anchor, Pos length);                  // mod positivo
Pos closeFirstLength (Pos recorded, bool sync, double bpm, int beatsPerBar, double sampleRate); // sync: round(len/bar)*bar, mín 1 compasso; livre: mín 0,25 s
Pos snapTrimLength (Pos len, bool sync, double bpm, double sampleRate);                         // sync: múltiplo de tempo, mín 1 tempo; livre: mín 0,1 s
void wrapLayer (juce::AudioBuffer<float>& layer, const juce::AudioBuffer<float>& take, Pos startOffset, bool fade); // soma circular no layer (tamanho = loop); fade 256 ou n/4
juce::AudioBuffer<float> rotateCrop (const juce::AudioBuffer<float>& src, Pos start, Pos length);              // recorte circular
void remix (juce::AudioBuffer<float>& out, const std::vector<const juce::AudioBuffer<float>*>& layers);         // soma (mono → os dois canais)
int firstAbove (const float* const* ch, int numCh, int n, float thresholdLinear);  // índice do 1º |x| >= limiar, -1 se nenhum
float dbToLinear (float db);
```
- [ ] **Step 1: Testes que falham:** `nextBoundary(1000, 0, 400) == 1200`, `nextBoundary(1200, 0, 400) == 1200`, `phase(-10, 0, 400) == 390`; `closeFirstLength` a 120 BPM 4/4 48 kHz (compasso 96000): 130000 → 96000, 150000 → 192000, 10000 → 96000; livre 5000 → 12000 (0,25 s); `snapTrimLength` sync 30000 → 24000 (tempo 24000), livre 1000 → 4800; `wrapLayer` com take maior que o layer soma o excedente no começo; com fade, primeira e última amostra do take ≈ 0 e as do meio inteiras; `rotateCrop` circular (start perto do fim pega o começo); `remix` soma 2 camadas; `firstAbove` acha o índice; `dbToLinear(-36) ≈ 0,01585`.
- [ ] **Step 2:** rodar → falham. **Step 3:** implementar. **Step 4:** rodar → passam.
- [ ] **Step 5:** commit `looper: matemática (voltas, arredondar, camadas, aparar)`.

### Task 2: LooperEngine (thread de áudio)

**Files:** Create `src/engine/LooperEngine.h/.cpp`; Modify `src/engine/AudioEngine.h/.cpp` (possui o `LooperEngine`, chama `render` depois dos canais de faixa somando no `mixBus`, entrega a origem ao vivo pré-fader do slot pedido para gravação com o descarte `recordSkipFor`, metrônomo segue o relógio do looper quando a timeline está parada e o looper tocando). Test: `tests/LooperEngineTests.cpp`.

**Interfaces (Produces, `bb::LooperEngine`):**
```cpp
constexpr int maxLoops = 12;
// thread de mensagens
void publish (int loop, std::shared_ptr<const juce::AudioBuffer<float>> mix, looper::Pos loopLength); // troca atômica; devolve/solta o antigo só depois do handshake
void setLoopGain (int loop, float linear); void setLoopMute (int loop, bool);   // mudo com rampa 10 ms
void setMasterGain (float);
void requestPlay (looper::Pos atClock = -1);  void requestStop();   // aplicado no começo do bloco
void setMasterLength (looper::Pos);   void shiftAnchor (looper::Pos delta);  // aparar sem pulo
looper::Pos clock() const noexcept;  looper::Pos anchor() const noexcept;  bool isPlaying() const noexcept;
void setRecordSource (int slot);      // -1 = nenhum; a gravação do looper captura o sinal desse slot
struct Chunk { looper::Pos clock; int numSamples; int numChannels; };   // na fila com as amostras
bool popRecorded (juce::AudioBuffer<float>& dest, Chunk& info);           // consumidor (thread de mensagens); FIFO de 2 s estéreo
// thread de áudio (chamado pelo AudioEngine)
void render (juce::AudioBuffer<float>& mixBus, int numSamples, const float* const* recordSource, int recordChannels) noexcept;
```
Regras: relógio do looper anda só tocando (ou gravando o primeiro loop — gravar o primeiro loop também liga o relógio); cada loop toca `mix[(clock-anchor) mod (masterLength×mult)]` (o tamanho do buffer já é masterLength×mult); a fila de gravação recebe o sinal do slot de origem sempre que há fonte e o consumidor pediu (`setRecording (bool)`), com a posição de relógio de cada bloco; buffers soltos fora da thread de áudio.

- [ ] **Step 1: Testes que falham** (motor com `FakeDevice` dos testes atuais): buffer publicado de 400 amostras com rampa toca na fase certa depois de `requestPlay`; dois loops (400 e 800) alinhados pela mesma âncora; mudo leva ~10 ms a zerar (sem salto > 0,05 por amostra); `shiftAnchor` mantém a amostra tocada contínua; fila de gravação devolve o sinal da entrada do slot de origem com o `clock` certo e tamanho total igual ao renderizado; metrônomo segue o looper com a timeline parada.
- [ ] **Step 2:** rodar → falham. **Step 3:** implementar. **Step 4:** rodar → passam.
- [ ] **Step 5:** commit `looper: motor (relógio, reprodução, fila de gravação)`.

### Task 3: LooperSession (estados, camadas, projeto)

**Files:** Create `src/looper/LooperSession.h/.cpp`, `src/looper/LooperProject.h/.cpp` (modelo + JSON da chave `looper`); Modify `src/timeline/ProjectJson.*` / `ProjectSession.*` (ler/gravar a chave `looper`; WAVs em `audio/looper/<loopId>-<n>.wav` float 32, escritos numa thread de disco; arquivos sem uso apagados ao salvar). Test: `tests/LooperSessionTests.cpp`.

**Interfaces (Produces, `bb::looper`):**
```cpp
enum class LoopState { empty, armed, recording, overdub, playing };
struct LoopInfo { juce::String id, name; juce::Colour colour; juce::String sourceTrackId; int mult = 1; float gain = .9f; bool muted = false; int layers = 0; LoopState state; };
class LooperSession {
public:
    LooperSession (LooperEngine&, ...);            // + acesso ao projeto e às faixas (slot da faixa por id)
    int addLoop(); void removeLoop (int); void clearLoop (int); void clearAll();
    void setSource (int loop, const juce::String& trackId); void setMult (int, int); void setGain (int, float); void setMute (int, bool); void rename (int, const juce::String&);
    void press (int loop);                         // gravar / overdub / fechar / cancelar conforme o estado (regras do spec)
    void togglePlay();
    bool undo(); bool redo();                      // camada do último loop mexido; aparar se foi a última ação
    void setSync (bool); void setBars (int);       // 0 = livre
    void setWaitForSound (bool, float db);
    bool beginTrim(); void setTrim (Pos start, Pos length); bool applyTrim(); void cancelTrim();
    void poll();                                   // ~60 Hz: consome a fila, detecta som, fecha/arma nas voltas, publica
    std::vector<LoopInfo> loops() const; Pos masterLength() const; bool playing() const;
    juce::AudioBuffer<float> mixOf (int loop) const;   // para "→ Timeline" e forma de onda
    std::function<void()> onChanged;
};
```
Regras do spec (primeiro loop: segundo toque fecha, `bars` fecha sozinho, sync arredonda; outros: arma até a próxima volta e grava uma volta de mestre×mult; overdub com fade; esperar som com pré-rolagem 30 ms e limiar; contagem de 1 compasso antes do primeiro se a contagem do transporte estiver ligada; parar descarta o primeiro loop em gravação e overdub em andamento; faixa de origem apagada cancela armado/gravando).

- [ ] **Step 1: Testes que falham** (motor com dispositivo falso e entrada sintética no slot de origem): primeiro loop livre de 1 s fecha com 48000 amostras e passa a tocar; sync 120 BPM arredonda; `setBars(1)` fecha sozinho em 1 compasso; segundo loop 2× arma, começa na próxima volta e fecha com 2× o mestre, alinhado; overdub adiciona camada e `undo` volta à anterior, `redo` refaz; desfazer a única camada do único loop zera o mestre; esperar som: silêncio e depois pulso → a gravação começa 30 ms antes do pulso (±1 bloco); aparar com tocando muda o tamanho e ajusta a âncora; faixa de origem apagada com loop armado → volta a vazio; salvar/reabrir (JSON + WAVs numa pasta temporária) restaura tudo.
- [ ] **Step 2:** rodar → falham. **Step 3:** implementar. **Step 4:** rodar → passam.
- [ ] **Step 5:** commit `looper: sessão (estados, camadas, desfazer, aparar, projeto)`.

### Task 4: Tela Looper

**Files:** Create `src/ui/LooperPage.h/.cpp`, `src/ui/LoopCard.h/.cpp`; Modify `src/ui/MainComponent.*` (modo Looper = Ctrl+4; atalhos Espaço/1–9/Shift+1–9/Ctrl+Z/Y/Enter/Esc com a tela aberta; `--modo=looper`; timer chama `session.poll()`). Test: lógica pura nova (ex.: textos de estado) em `tests/ShellModelTests.cpp`; `--shot`.

Layout (família visual + Riff): barra no topo com Tocar/Parar, tamanho (compassos + segundos), barra de progresso com marcas de tempo, "Sincronizar com o BPM", "Compassos" (Livre, 1–16, 24, 32), "Esperar som" + limiar, volume geral, "Tudo para a timeline", "Limpar" (confirma). Grade de cartões (mín. 300 px de largura, até 12 + "+ Loop"): cabeçalho (número, nome com duplo clique para renomear, seletor da faixa de origem — faixas com origem ao vivo —, aparar/desfazer/limpar/remover), forma de onda com cursor + texto de estado ("Gravando · 1,23 s", "Esperando som… toque", "Contagem… 3", "Armado") + nº de camadas, rodapé (botão gravar/overdub, mudo, 1×/2×/4×/8×, volume, → Timeline). Aparar troca o rodapé por tamanho + Cancelar/Cortar e mostra alças na forma de onda.

- [ ] **Step 1: Testes que falham** para a lógica pura de texto/estado que a tela usar.
- [ ] **Step 2–4:** implementar; `build.ps1 -Test`; `--shot --modo=looper` (projeto com 3 loops: um tocando com 2 camadas, um vazio, um armado — usar estado salvo no projeto) e sem loops; ler os PNGs.
- [ ] **Step 5:** commit `interface: tela Looper`.

### Task 5: Para a timeline

**Files:** Modify `src/looper/LooperSession.*` ou `src/timeline/ProjectSession.*` (escrever a soma como `audio/looper/<loopId>-mix-<n>.wav` e criar faixa + clipe), `src/ui/LooperPage.*` (botões). Test: `tests/LooperSessionTests.cpp`.

**Interfaces:** `bool sendToTimeline (const std::vector<int>& loops, tl::SamplePos cursor, int repeats = 4, juce::String& error)`: para cada loop com camadas, WAV da soma, faixa nova (origem Nenhuma, nome do loop), clipe de `repeats × tamanho do loop` (um clipe por repetição, Claude) a partir do cursor; tudo num passo de desfazer ("Loop para a timeline").
- [ ] **Step 1: Testes que falham:** 2 loops → 2 faixas novas com 4 clipes cada, início no cursor, tamanhos certos; um Ctrl+Z desfaz tudo; loop vazio é ignorado; limite de faixas devolve erro.
- [ ] **Step 2–4:** implementar, rodar.
- [ ] **Step 5:** commit `looper: mandar loops para a timeline`.

### Task 6: Documentação

**Files:** `README.md`, `CHANGELOG.md`, `CLAUDE.md` (looper: arquitetura, regras de tempo real, chave `looper` no projeto, `--modo=looper`).
- [ ] **Step 1:** atualizar conferindo o código. **Step 2:** `build.ps1 -Test`. **Step 3:** commit `docs: fase 4 (Looper)`.

---

## Referência (Riff)

Fonte: `C:\dev\pessoal\projetos\riff\renderer\looper.js` (núcleo), `audio.js`, `app.js` (atalhos), `index.html`/`style.css` (layout). Em dúvida, o código do Riff manda (melhorando o que lá era aproximado por ser WebAudio: aqui tudo é amostra a amostra).
- Primeiro loop: começa 30 ms à frente (ou depois de 1 compasso de contagem + 80 ms no Riff; aqui, ao fim da contagem do transporte). Fechar: sync → round(len/compasso)×compasso (mín. 1 compasso); livre mín. 0,25 s. `bars` > 0 fecha sozinho depois de N compassos a partir do início.
- Outros loops: armam até `nextBoundary`, gravam exatamente mestre×mult e fecham sozinhos; múltiplo só com o loop vazio e nunca no primeiro.
- Overdub: começa na hora, segundo toque fecha; camada nova = take embrulhado no tamanho do loop (`wrapLayer`) com fade 256 amostras (máx n/4); soma de camadas sem normalizar. Desfazer: tira a última camada para a pilha de refazer do loop; camada nova limpa o refazer.
- Esperar som: limiar = 10^(dB/20) sobre |amostra| instantânea; início = posição do pico − pré-rolagem 30 ms (a latência já está descontada pelo `recordSkipFor` da origem).
- Aparar: só com todos 1× e nada gravando/armado; região circular {início, tamanho}; tamanho encaixa em tempos (sync, mín. 1 tempo) ou mín. 0,1 s; aplicar = `rotateCrop` de todas as camadas, mestre = tamanho, âncora += início; desfazer aparar guarda mestre/âncora/camadas anteriores.
- Parar: descarta primeiro loop em gravação e overdub em andamento; armados cancelam; tocar de novo recomeça da fase 0. Apertar gravar num loop que toca com o looper parado começa a tocar.
- Cores: paleta de 8 cores da família por ordem de criação.
