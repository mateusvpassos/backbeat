# Fase 5 — Praticar Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Rubato dentro do Backbeat Studio: biblioteca (19 músicas + MIDI importado), jogo de teclado/pads julgando as notas de uma faixa de instrumento pelo relógio de áudio, banda opcional, treino, calibração, resultado e recordes.

**Architecture:** Lógica pura em `src/practice` (músicas, mapa de tempo, `buildChart`, julgamento/placar), testada. Na thread de áudio, `engine/PracticeEngine` (dono do relógio da música, velocidade, banda com instrumentos embutidos próprios, contagem, captura das notas do slot do jogador com a posição na música). Na thread de mensagens, `ui/PracticePage` (biblioteca, detalhe, jogo, resultado) consome as notas capturadas e julga.

**Tech Stack:** C++20, JUCE 8.0.15, Node (só para exportar as músicas uma vez), `juce::UnitTest`.

**Spec:** `docs/superpowers/specs/2026-12-02-fase5-praticar-design.md`

## Global Constraints

- Regras do `CLAUDE.md` do repo (thread de áudio sem alocação/lock bloqueante/I/O/log; trocas por handshake/SeqLock; disco fora da thread de áudio; `L"..."`; `theme::upper()`; CRLF no índice — conferir `git diff --cached --stat`; nunca reescrever arquivos com PowerShell sem UTF-8).
- Valores do Rubato exatamente como na seção Referência e no código do Rubato (`C:\dev\pessoal\projetos\rubato\renderer\chart.js`, `game.js`, `songs.js`, `midi-file.js`, `app.js`; só leitura).
- Banda começa desligada; som do jogador só pela faixa dele.
- Build/teste: `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Test`. Commits na `main`, sem push.

## Review Focus

1. Mudança de tempo no meio da música (Rei da Montanha): notas no lugar certo e julgamento correto. (Teste na Task 1, mapa de tempo; Task 3 relógio.)
2. Velocidade 50%: janelas escaladas, banda acompanha sem mudar de afinação. (Testes nas Tasks 2 e 3.)
3. Esperar nota: o relógio para na nota e a banda não avança. (Teste na Task 3.)
4. MIDI importado com canal 10 e mudança de compasso 3/4. (Teste na Task 1.)
5. Faixa do jogador apagada no meio do jogo: pausa e avisa, sem travar. (Teste na Task 5.)

---

### Task 1: Músicas, mapa de tempo, chart e MIDI (puro)

**Files:** Create `scripts/export-rubato-songs.js` (Node: `require` do `songs.js` do Rubato, grava `assets/songs/<id>.json` e `assets/songs/index.json`), `assets/songs/*.json`, `src/practice/Song.h/.cpp` (modelo + JSON + `songFromMidi` com `juce::MidiFile`), `src/practice/TempoMap.h/.cpp`, `src/practice/Chart.h/.cpp` (`buildChart`), CMake (app + testes; copiar `assets/songs` ao lado do exe no pós-build e no `install.ps1`, como `samples`). Test: `tests/PracticeChartTests.cpp` (portar `scripts/test-charts.js` do Rubato).

**Interfaces (Produces, `bb::practice`):**
```cpp
struct Note { double b, d; int n, v; };                        // tempos, nota MIDI, força
struct Part { juce::String name, preset; bool drums = false, autoPart = false; std::vector<Note> notes; };
struct TempoSeg { double b, bpm; };
struct Song { juce::String id, title, artist, kind /*keys|pads|midi*/; int meter = 4; std::vector<TempoSeg> tempo; std::vector<Part> parts; int player = 0; double lengthBeats = 0; bool builtin = true; };
std::optional<Song> songFromJson (const juce::var&); juce::var songToJson (const Song&);
std::optional<Song> songFromMidi (const juce::File&, juce::String& error);    // regras do midi-file.js
class TempoMap { public: explicit TempoMap (const std::vector<TempoSeg>&); double toSeconds (double beat) const; double toBeats (double sec) const; double bpmAt (double beat) const; };
enum class Mode { keys, pads }; enum class Difficulty { easy, medium, hard, expert };
struct ChartNote { double t, d; int lane, n, v; bool hold = false, accent = false, gold = false; int phrase = 0; };
struct Chart { std::vector<ChartNote> notes; std::vector<ChartNote> acc; /* banda */ int lowNote = 48, highNote = 72; std::vector<double> beatLines; std::vector<int> goldPhrases; double lengthSec = 0; };
Chart buildChart (const Song&, Mode, Difficulty, int partIndex, std::pair<int,int> range);  // fiel ao chart.js
std::vector<int> playableParts (const Song&, Mode); int defaultPart (const Song&, Mode);
int songLevel (const Song&);                                    // ceil(nps do difícil / 1,3), 1..5
extern const std::array<int, 8> padLaneNotes;                   // 36,38,42,46,39,45,56,49
int laneForGmDrum (int note);                                   // GM_DRUMS do chart.js; -1 = ignorado
```
- [ ] **Step 1: Testes que falham** (portar `test-charts.js`): toda música embutida termina em compasso e nenhuma parte passa do tamanho; para cada música × modo × dificuldade × extensões [48,72], [36,96], [21,108]: >8 notas, tempos finitos, notas dentro da extensão, pistas válidas, sem duplicata pista+tempo; Fácil ≤ Médio ≤ Difícil; mapa de tempo ida e volta (incluindo segmentos); MIDI sintético (3/4, running status, faixa no canal 10, 10 notas a 120 BPM) vira Song com parte de bateria e compasso 3.
- [ ] **Step 2:** rodar → falham. **Step 3:** implementar (rodar o script Node uma vez; commitar os JSON). **Step 4:** rodar → passam.
- [ ] **Step 5:** commit `praticar: músicas, mapa de tempo, chart e MIDI`.

### Task 2: Julgamento e placar (puro)

**Files:** Create `src/practice/Judge.h/.cpp`. Test: `tests/PracticeJudgeTests.cpp`.

**Interfaces (Produces, `bb::practice`):**
```cpp
enum class Grade { perfect, great, good, miss, wrong };
struct GameOptions { Difficulty diff; double speed = 1; bool wait = false, canFail = false, practice = false; };
struct HitResult { Grade grade; int noteIndex; double errorMs; int points; };
class Game {
public:
    Game (const Chart&, const GameOptions&);
    std::optional<HitResult> press (int lane, int velocity, double songSec);   // nota mais próxima pendente na pista dentro de 130 ms × fator; senão wrong
    void release (int lane, double songSec);                                  // fim de nota longa
    std::vector<HitResult> advance (double songSec);                          // perdidas + pontos de notas longas
    bool activateRubato (double songSec);                                     // medidor ≥ 0,5, não em treino
    double waitPoint() const;                                                 // tempo onde o relógio deve parar (esperar nota) ou -1
    int score() const; int combo() const; int maxCombo() const; int multiplier() const; double energy() const; double rubatoMeter() const; bool rubatoActive (double songSec) const; bool failed() const; bool finished() const;
    struct Summary { int score, perfect, great, good, miss, wrong, total, maxCombo, stars; double accuracy, meanErrorMs; bool fullCombo, failed, practice; std::vector<double> errorsMs; };
    Summary summary() const;
};
int starsFor (double accuracy, bool failed);   // limiares 40/55/70/85/95
```
- [ ] **Step 1: Testes que falham:** erro 39 ms → Perfeito, 79 → Ótimo, 129 → Bom, 131 → errada; a 50% de velocidade, erro real 70 ms (35 ms escalado) → Perfeito; multiplicador 1 com combo 9, 2 com 10, 4 com 30+ e 8 no Rubato; nota longa segurada 1 s soma 60×mult; frase dourada completa enche +0,25; Rubato só com ≥0,5, dura 16 tempos, janelas 1,4×; energia: Perfeito +0,03, erro −0,07, errada −0,03 só Difícil/Mestre; falha com "pode falhar" a 0; Mestre: acentuada com força 80 vira Bom; esperar nota: `waitPoint` = tempo da próxima nota e acordes completam com qualquer ordem; precisão e estrelas (40/55/70/85/95).
- [ ] **Step 2–4:** implementar, rodar. **Step 5:** commit `praticar: julgamento e placar`.

### Task 3: PracticeEngine (thread de áudio)

**Files:** Create `src/engine/PracticeEngine.h/.cpp`; Modify `src/engine/AudioEngine.*` (possui o `PracticeEngine`, chama depois dos canais de faixa somando no `mixBus`; captura note-on/off do slot do jogador — MIDI que esse slot recebeu no bloco — com a posição da música na amostra do evento). Test: `tests/PracticeEngineTests.cpp`.

**Interfaces (Produces, `bb::PracticeEngine`):**
```cpp
struct BandEvent { double sec; std::uint8_t part, note, velocity; bool on; };   // ordenado por sec
// thread de mensagens
void load (std::shared_ptr<const std::vector<BandEvent>> events, std::vector<juce::String> partPresets, std::vector<bool> partIsDrums, juce::String kit); // instrumentos da banda criados/preparados aqui (embutidos)
void setBandOn (bool); void setBandGain (float);
void start (double fromSec, double countInSec, double speed);   // contagem de cliques antes (acento no 1º), relógio = (amostras/taxa) × velocidade
void pause(); void resume(); void stop();
void setHoldAt (double sec);                                     // esperar nota: relógio para ao chegar em sec (−1 = livre)
void setLoop (double fromSec, double toSec);                     // repetir trecho (toSec <= 0 = sem)
void setPlayerSlot (int slot);
double songPosition() const noexcept;                            // atômico
struct PlayerNote { double sec; std::uint8_t note, velocity; bool on; };
bool popPlayerNote (PlayerNote&);                               // SPSC, consumidor = thread de mensagens
// thread de áudio
void render (juce::AudioBuffer<float>& mixBus, int numSamples) noexcept;
void capture (const juce::MidiBuffer& slotMidi, int numSamples) noexcept; // chamado pelo AudioEngine com o MIDI do slot do jogador no bloco
```
Regras: eventos da banda tocados amostra a amostra na posição certa (velocidade escala só o relógio, não a afinação); pausa/hold param o relógio e a banda (note-off das notas soando ao pausar); laço volta ao início do trecho com contagem de 1 compasso; instrumentos da banda nunca criados na thread de áudio; captura com `songPosition` no deslocamento do evento.
- [ ] **Step 1: Testes que falham** (motor com dispositivo falso; instrumentos da banda substituíveis por um plugin falso nos testes): evento da banda em 1,0 s soa na amostra 48000 (velocidade 1) e 96000 (velocidade 0,5); banda desligada = silêncio; `setHoldAt(2.0)` congela `songPosition` em 2,0 e retoma; laço volta; nota do slot do jogador capturada com a posição certa; contagem toca cliques antes de `fromSec`; mapa de tempo com mudança de BPM (eventos já em segundos).
- [ ] **Step 2–4:** implementar, rodar. **Step 5:** commit `praticar: motor (relógio, banda, captura)`.

### Task 4: Tela Praticar — biblioteca e detalhe

**Files:** Create `src/ui/PracticePage.h/.cpp` (contêiner das etapas), `src/ui/PracticeLibrary.h/.cpp`, `src/practice/PracticeStore.h/.cpp` (músicas embutidas de `<exe>/songs`, importadas em `%APPDATA%\Backbeat\pratica\musicas` — importar copia, apagar vai para a Lixeira —, recordes em `%APPDATA%\Backbeat\pratica\recordes.json` com escrita atômica, ajustes `pratica.*`). Modify `src/ui/MainComponent.*` (modo Praticar = Ctrl+5, `--modo=praticar`). Test: `tests/PracticeStoreTests.cpp` (recordes: só grava sem treino e sem falha quando bate o placar; estrelas guardam o melhor).

Biblioteca: lista com busca, filtro (todas/teclado/pads), cor por tipo (teclado verde `#9be15d`, pads laranja `#ff8a4c`, MIDI ciano `#22c3e6`), nível (1–5 pontos), melhores estrelas, ↑/↓. Detalhe: modo, dificuldade (com descrição e melhor placar), parte, faixa do jogador (faixas de instrumento; sem: aviso + criar faixa com Sons Backbeat e ouvir ligado), som da banda (liga/desliga, volume, kit), velocidade (50/75/90/100), esperar nota, repetir trecho (desligado/2/4/8), mapa da música (clicar escolhe compasso inicial), pode falhar, botões Calibrar, Extensão do teclado, Importar MIDI, Apagar (importadas), **Jogar** (Enter).
- [ ] **Step 1–4:** testes do store; implementar; `build.ps1 -Test`; `--shot --modo=praticar` (biblioteca com música selecionada); ler PNG.
- [ ] **Step 5:** commit `interface: Praticar (biblioteca e detalhe)`.

### Task 5: Tela Praticar — jogo, resultado, calibração

**Files:** Create `src/ui/PracticeStage.h/.cpp` (desenho e HUD), `src/ui/PracticeResult.h/.cpp`, `src/ui/PracticeCalibration.h/.cpp`, `src/ui/RangeWizard.h/.cpp`; Modify `PracticePage`. Test: lógica pura de calibração (mediana, IQR, ≥6 batidas) e de pista do teclado (`fitShift`/`fold` se não vieram na Task 1) em `tests/PracticeJudgeTests.cpp`.

Jogo: consome `popPlayerNote` (nota→pista: teclado = nota após `fitShift`/`fold`; pads = `laneForGmDrum` ou mapa de pads), tempo de julgamento = `sec − (latência de saída + ajuste)`, chama `Game`; desenha a 60 fps a pista (Teclado: colunas das teclas brancas, pretas 0,62 e mais escuras, teclado embaixo com altura clamp(86,150,H×0,18), nota caindo y = hitY − (t−agora)/(queda×velocidade)×(hitY−topo), cor por classe de nota hsl(pc×30+90,85%,62%), dourada `#ffd166`, linha verde `#9be15d`/dourada no Rubato; Pads: trapézio com s = 1/(1+2,4z), alvos elípticos com as cores das 8 pistas, bumbo como barra), faíscas (16 no Perfeito, 9 nos outros), textos de julgamento, faixas de "Rubato!", HUD. Esc/perder foco pausa (3-2-1 ao voltar); faixa do jogador apagada → pausa com aviso. Esperar nota liga `setHoldAt(game.waitPoint())`. Fim → resultado (placar, estrelas, contagens, precisão, combo máx., histograma adiantado/atrasado, dica de calibrar se |média| > 18 ms, recorde/FC/treino/falhou; Enter joga de novo, Esc volta). Calibração e assistente de extensão como na spec. Espaço = Rubato; teclado do PC: 1–8 pads, A..Ç notas, Z/X oitava (enviados à faixa do jogador por `pushTargetedNote`, que chegam ao `capture`).
- [ ] **Step 1–4:** testes puros; implementar; `build.ps1 -Test`; `--shot --modo=praticar` com um estado de jogo de exemplo (ex.: flag oculta `--pratica-demo` que congela o jogo em t = 5 s numa música) para Teclado e Pads, e o resultado; ler PNGs.
- [ ] **Step 5:** commit `interface: Praticar (jogo, resultado, calibração)`.

### Task 6: Documentação

**Files:** `README.md`, `CHANGELOG.md`, `CLAUDE.md`, `THIRD-PARTY-NOTICES.md` (músicas: domínio público/tradicionais e grooves originais do Rubato).
- [ ] **Step 1:** atualizar conferindo o código. **Step 2:** `build.ps1 -Test`. **Step 3:** commit `docs: fase 5 (Praticar)`.

---

## Referência (Rubato)

- Janelas ±40/80/130 ms (100/70/40), erro = (t − nota)/velocidade×1000; nota errada = sem pendente na pista dentro de 130 ms. Multiplicador min(4, 1+combo/10), ×2 Rubato. Pop-up de combo a cada 50; "Combo perdido" se ≥10.
- Nota longa: ≥1,4 tempos e ≥0,6 s; 60 pts/s × mult segurando.
- Frases: 4 compassos; índice % 3 == 1 com ≥4 notas = dourada; completa = +0,25 no medidor; ativar ≥0,5 (Espaço, CC64, CC1>100); 2× pontos, janelas 1,4×, 16 tempos drenando linear; não em treino.
- Energia 0,5 inicial; Perfeito +0,03, outros +0,02, perdida −0,07, errada −0,03 (Difícil/Mestre); "pode falhar" termina em 0.
- Dificuldades: Fácil acorde máx 1, intervalo 1 tempo, pads só bumbo/caixa/chimbal/prato, fantasmas (<60) fora, chimbal aberto→chimbal, palmas/tom→caixa, cowbell→chimbal; Médio 2 / 0,5 tempo, pads bumbo/caixa/chimbal/aberto/tom/prato, palmas→caixa, cowbell→chimbal; Difícil 6, todas as pistas, mão esquerda das embutidas se extensão ≥36; Mestre 10 + acentuadas (≥105) exigem força ≥90 (senão Bom, "Mais forte!").
- Precisão = (100P + 70O + 40B)/(total×100); estrelas = limiares 40/55/70/85/95%; falhou = 0; FC = estrelas brancas. Nível = ceil(nps do Difícil / 1,3).
- Treino = velocidade < 1, esperar, laço ou compasso inicial > 0: sem recorde e sem Rubato. Contagem de 1 compasso (cliques, acento no 1). Antecedência = max(queda×velocidade + 0,25, compasso×tempo + 0,15). Queda padrão 2,2 s (1–4).
- Calibração: 16 cliques a 600 ms, 4 de entrada, batida casada com o clique mais próximo em 300 ms, mediana, ≥6 batidas, mostra IQR; ajuste −150..250 ms.
- Extensão padrão [48,72]; `fitShift` em [−48..+48] de 12 em 12 com mais notas dentro; `fold` dobra por oitavas; visível = notas usadas arredondadas para oitavas, mín. 24 semitons.
- Cores das pistas de pads: bumbo `#ff8a4c`, caixa `#ff5d6c`, chimbal `#5ef0b0`, aberto `#22c3e6`, palmas `#f472b6`, tom `#b18cff`, cowbell `#e3f05a`, prato `#6f8bff`.
- Ajustes padrão: range [48,72], offset 0, queda 2,2, canal dos pads 10, volume banda 0,7, kit acústico, modo teclado, dificuldade fácil, velocidade 1, esperar desligado, laço 0, teclas como pads ligado.
