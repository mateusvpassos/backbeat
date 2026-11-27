# Backbeat Studio — Fase 1 (Casca) Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Transformar o Backbeat na casca do Backbeat Studio: janela com trilho de modos à esquerda, barra de transporte fixa embaixo, tela atual dividida nos modos Bateria e Gravar, e o app renomeado.

**Architecture:** O motor não muda. O `MainComponent` continua dono do núcleo e dos widgets, mas passa a ter um `Mode` ativo: o `resized()` desenha cabeçalho (40px), `ModeRail` (76px) e `TransportBar` (64px) e só mostra os widgets da página do modo ativo. A lógica pura (modos, atalhos, formatação de tempo) fica em `ui/ShellModel` sem dependência de interface, testada no `BackbeatTests`. A `TransportBar` conversa com o app só pela interface `TransportControl`.

**Tech Stack:** C++20, JUCE 8.0.15, CMake, testes `BackbeatTests` (juce::UnitTest).

**Spec:** `docs/superpowers/specs/2026-11-26-backbeat-studio-design.md` (seção Fases, item 1). Mockups: https://claude.ai/artifact/JoABFjqpLKkTuoWjJ7Gytp (tela "Gravar (timeline)" para a casca: cabeçalho, trilho, transporte).

## Global Constraints

- Todas as regras do `CLAUDE.md` do Backbeat (thread de áudio, `L"..."` para acento, `theme::upper`, bit 0x10000 das F-keys, `BACKBEAT_DATA` isolado nos testes de tela).
- Interface 100% JUCE nativa, em português do Brasil, tokens de `ui/Theme.h`, accent `#5b9dff`.
- Ordem dos modos no trilho: **Tocar, Bateria, Gravar, Looper, Praticar**. Nesta fase só Bateria e Gravar funcionam; os outros aparecem apagados com dica "Em breve".
- Medidas: cabeçalho 40px, trilho 76px, transporte 64px.
- Trocar de modo nunca para, reinicia ou reconfigura o motor.
- Pasta de dados continua `%APPDATA%\Backbeat` (e `BACKBEAT_DATA`): configurações atuais valem sem migração. **Escolha do Claude.**
- Sem botão de loop nesta fase: o motor não tem loop (YAGNI; volta na fase 2).
- Mudanças no `CHANGELOG.md`, seção Não lançado.

## Review Focus

1. Trocar de modo durante a gravação ou a contagem: a gravação continua e o WAV não perde amostras (Task 4, passo de conferência).
2. Uma tecla do perfil do teclado do PC com Ctrl+número: o perfil ganha do atalho de modo (Task 4).
3. `ui.modo` salvo com valor desconhecido ou de modo ainda indisponível: abre em Bateria (Task 1, teste).
4. Janela pequena (1100×700): trilho, cabeçalho e transporte ficam inteiros; nada sobrepõe (Task 4, limite mínimo + print).
5. Atualizar por cima da instalação antiga: some `Programs\Backbeat` e os atalhos `Backbeat.lnk`, ficam os dados em `%APPDATA%\Backbeat` (Task 5).

---

### Task 1: ShellModel (modos, atalhos, formatação)

**Files:**
- Create: `src/ui/ShellModel.h`, `src/ui/ShellModel.cpp`
- Create: `tests/ShellModelTests.cpp`
- Modify: `CMakeLists.txt` (adicionar `src/ui/ShellModel.cpp` aos dois alvos e `tests/ShellModelTests.cpp` ao `BackbeatTests`)

**Interfaces:**
- Produces (namespace `bb`, só `juce_core`):
  - `enum class Mode { tocar, bateria, gravar, looper, praticar };`
  - `constexpr std::array<Mode, 5> allModes` na ordem acima.
  - `juce::String modeId (Mode)` → `"tocar"`, `"bateria"`, `"gravar"`, `"looper"`, `"praticar"`.
  - `juce::String modeLabel (Mode)` → `"Tocar"`, `"Bateria"`, `"Gravar"`, `"Looper"`, `"Praticar"`.
  - `bool modeIsAvailable (Mode)` → true só para `bateria` e `gravar`.
  - `Mode modeFromId (const juce::String&)` → modo disponível correspondente; qualquer outro valor → `Mode::bateria`.
  - `std::optional<Mode> modeForShortcut (int keyCode, bool ctrl, bool shift, bool alt)` → Ctrl (sem Shift/Alt) + `'1'..'5'` = `allModes[n-1]`; ignora se o bit `0x10000` estiver ligado.
  - `juce::String formatClock (double seconds)` → `"mm:ss.d"`, minutos sem limite, negativo vira `"00:00.0"`.
  - `juce::String formatBarBeat (double seconds, double bpm, int beatsPerBar)` → `"compasso.tempo"`, 1-based, `tempo = floor(seconds*bpm/60)`.

- [ ] **Step 1: Escrever os testes**

```cpp
// tests/ShellModelTests.cpp — class ShellModelTests : juce::UnitTest ("ShellModel")
expectEquals (modeId (Mode::gravar), juce::String ("gravar"));
expect (modeFromId ("gravar") == Mode::gravar);
expect (modeFromId ("tocar") == Mode::bateria);     // indisponível nesta fase
expect (modeFromId ("lixo") == Mode::bateria);
expect (modeFromId ("") == Mode::bateria);
expect (modeForShortcut ('1', true, false, false) == Mode::tocar);
expect (modeForShortcut ('3', true, false, false) == Mode::gravar);
expect (modeForShortcut ('5', true, false, false) == Mode::praticar);
expect (! modeForShortcut ('6', true, false, false).has_value());
expect (! modeForShortcut ('2', false, false, false).has_value());
expect (! modeForShortcut ('2', true, true, false).has_value());
expect (! modeForShortcut (0x10000 | '1', true, false, false).has_value());
expectEquals (formatClock (0.0), juce::String ("00:00.0"));
expectEquals (formatClock (42.34), juce::String ("00:42.3"));
expectEquals (formatClock (3725.06), juce::String ("62:05.0"));
expectEquals (formatClock (-1.0), juce::String ("00:00.0"));
expectEquals (formatBarBeat (0.0, 120.0, 4), juce::String ("1.1"));
expectEquals (formatBarBeat (2.5, 120.0, 4), juce::String ("2.2"));
expectEquals (formatBarBeat (1.99, 120.0, 3), juce::String ("2.1"));
```

- [ ] **Step 2: Rodar e ver falhar**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Test`
Expected: erro de compilação (`ShellModel.h` não existe).

- [ ] **Step 3: Implementar `src/ui/ShellModel.h/.cpp`** com as assinaturas acima.

- [ ] **Step 4: Rodar e ver passar**

Run: `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Test`
Expected: todos os testes passam, incluindo `ShellModel`.

- [ ] **Step 5: Commit** — `feat: modelo da casca do Studio (modos, atalhos, tempo)`

---

### Task 2: ModeRail

**Files:**
- Create: `src/ui/ModeRail.h`, `src/ui/ModeRail.cpp`
- Modify: `src/ui/Icons.cpp` (ícones Lucide `piano`, `repeat`, `target`), `CMakeLists.txt` (alvo `Backbeat`)

**Interfaces:**
- Consumes: `Mode`, `allModes`, `modeLabel`, `modeIsAvailable` (Task 1); ícones existentes `drum`, `record`, `gear`.
- Produces:
  - `class ModeRail : public juce::Component` com `void setActiveMode (Mode)`, `std::function<void (Mode)> onModeSelected`, `std::function<void()> onSettings`.
  - Ícones por modo: Tocar `piano`, Bateria `drum`, Gravar `record`, Looper `repeat`, Praticar `target`; engrenagem `gear` no fim.

- [ ] **Step 1: Implementar.** Um botão por modo (60px de largura, ícone 20px + rótulo 10.5px peso 500, raio 9), ativo = `accent-soft` + borda `accent-line` + texto `accent-text`, como no mockup. Indisponível: `setEnabled(false)`, cor `dim`, tooltip `"Em breve"`. Linha de 1px `border` à direita.
- [ ] **Step 2: Compilar** — `scripts/build.ps1 -Test`, Expected: compila e testes passam (o componente ainda não aparece na tela).
- [ ] **Step 3: Commit** — `feat: trilho de modos`

---

### Task 3: TransportBar

**Files:**
- Create: `src/ui/TransportBar.h`, `src/ui/TransportBar.cpp`
- Modify: `CMakeLists.txt` (alvo `Backbeat`)

**Interfaces:**
- Consumes: `formatClock`, `formatBarBeat` (Task 1); `LevelMeter`, `BeatIndicator`.
- Produces:

```cpp
struct TransportSnapshot
{
    bool recording = false, playing = false, countingIn = false;
    double positionSeconds = 0.0;
    double bpm = 120.0;
    int beatsPerBar = 4;
    bool metronomeOn = false;
    int countInBars = 0;
    float peakL = 0.0f, peakR = 0.0f;   // já consumidos (take*Peak)
    std::int64_t beat = 0;              // AudioEngine::getMetronomeBeat
};

class TransportControl
{
public:
    virtual ~TransportControl() = default;
    virtual TransportSnapshot transportSnapshot() = 0;
    virtual void togglePlay() = 0;
    virtual void toggleRecord() = 0;
    virtual void stopTransport() = 0;
    virtual void setBpm (double) = 0;
    virtual void setMetronomeOn (bool) = 0;
    virtual void setCountInBars (int) = 0;
};

class TransportBar : public juce::Component
{
public:
    explicit TransportBar (TransportControl&);
    void refresh();   // chamado pelo timer do MainComponent
};
```

- [ ] **Step 1: Implementar.** Da esquerda para a direita, como no mockup: ⏮ (`stopTransport`), ▶ (`togglePlay`, ícone `play`/`stop` conforme o estado), ● (`toggleRecord`, estilo `danger` quando gravando ou contando), relógio `formatClock` em `--mono` 22px tabular, `"compasso " + formatBarBeat` 12px `muted`, separador, rótulo `BPM` + campo numérico 40–300 (arrastar/rolar/digitar), compasso `"4/4"` vindo de `beatsPerBar`, toggle `Metrônomo` (`onColour` accent), combo `Contagem` (Sem contagem / 1 compasso / 2 compassos), `BeatIndicator`, e à direita medidor de saída L/R (dois `LevelMeter` horizontais, 180px). Fundo `panel`, borda superior `border`.
- [ ] **Step 2: Compilar** — `scripts/build.ps1 -Test`, Expected: compila e testes passam.
- [ ] **Step 3: Commit** — `feat: barra de transporte`

---

### Task 4: Janela da casca no MainComponent

**Files:**
- Modify: `src/ui/MainComponent.h`, `src/ui/MainComponent.cpp`, `src/Main.cpp`

**Interfaces:**
- Consumes: `ModeRail` (Task 2), `TransportBar` + `TransportControl` (Task 3), `modeFromId`, `modeId`, `modeForShortcut` (Task 1).
- Produces: `MainComponent : TransportControl`; `void setMode (Mode)`; configuração `ui.modo` (string de `modeId`).

- [ ] **Step 1: Cabeçalho de 40px.** Troca a barra de 48px: logo 18px, `"Backbeat Studio"` (13.5px, 600), `·`, e à direita o texto de status do dispositivo (o que hoje vai no `deviceLabel`/`latencyLabel`, em `--mono` 11.5px). Os botões do topo atual (Áudio, Abrir/Trocar plugin, Salvar estado, Pânico, Sobre) descem para a página Bateria, exceto Áudio, que vira a engrenagem do trilho (`onSettings` → `showAudioSettings`), e Sobre, que fica no rodapé da página Bateria.
- [ ] **Step 2: Transporte.** `MainComponent` implementa `TransportControl` com os métodos que já existem (`togglePlay`, `toggleRecord`, `stopTransport`) e com os valores de hoje (BPM, metrônomo, contagem, picos do master, `getMetronomeBeat`). Remove do `MainComponent` os widgets duplicados (`recordButton`, `playButton`, `stopButton`, `timeLabel`, `metronomeToggle`, `bpmSlider`, `countInCombo`); `saveMetronomeSettings`/`loadMetronomeSettings` passam a ler e escrever pelos setters, com as mesmas chaves de configuração de hoje. `TransportBar::refresh()` no `timerCallback`.
- [ ] **Step 3: Páginas.** `setMode` guarda em `ui.modo`, atualiza o trilho e chama `resized()`. Página **Bateria**: painéis de dispositivo, MIDI, plugin, perfil/mapeamento e Chrome. Página **Gravar**: mixer (faixas + master + saída + compensação), detalhes do metrônomo (compasso, volume, tap), pasta de gravação, abrir pasta do take, exportar mixagem. Widgets da página inativa ficam `setVisible(false)`. A linha de status fica logo acima do transporte. Abre no modo salvo (`modeFromId`).
- [ ] **Step 4: Teclas.** Em `keyPressed`: primeiro as teclas do perfil (como hoje), depois `modeForShortcut`; modo indisponível é ignorado. Comandos de F-key que pertencem a uma página levam a ela: mixer/metrônomo/exportar → Gravar, mapeamento → Bateria; gravar/tocar/parar funcionam em qualquer modo sem trocar de página.
- [ ] **Step 5: Janela.** Limite mínimo 1100×700 em `Main.cpp`; título da janela `"Backbeat Studio"`.
- [ ] **Step 6: Testes** — `scripts/build.ps1 -Test`, Expected: tudo passa.
- [ ] **Step 7: Conferir na tela** (sem abrir janela enquanto o usuário usa o PC: só se ele estiver livre, ou peça). Com `BACKBEAT_DATA` temporário e `gravacao.pasta` temporária: print em Bateria e em Gravar a 1440×900 e a 1100×700; comparar com o mockup.
- [ ] **Step 8: Conferir a gravação com troca de modo.** Gravar 10 s trocando Ctrl+2/Ctrl+3 várias vezes no meio (e uma vez durante a contagem): WAVs do take com a mesma duração entre faixas e sem lacuna.
- [ ] **Step 9: Commit** — `feat: janela do Studio com trilho, transporte e páginas Bateria/Gravar`

---

### Task 5: Renomear para Backbeat Studio

**Files:**
- Modify: `CMakeLists.txt` (`PRODUCT_NAME "Backbeat Studio"`; alvo CMake continua `Backbeat`), `scripts/install.ps1`, `src/ui/AboutWindow.cpp`, `README.md`, `CHANGELOG.md`, `CLAUDE.md`

**Interfaces:**
- Consumes: nada novo.
- Produces: `build\Backbeat_artefacts\Release\Backbeat Studio.exe`; instalação em `%LOCALAPPDATA%\Programs\Backbeat Studio\Backbeat Studio.exe`; atalhos `Backbeat Studio.lnk` em `OneDrive\Área de Trabalho\Programs\` e no Menu Iniciar (WorkingDirectory = pasta do app, ícone `<exe>,0`).

- [ ] **Step 1:** Trocar `PRODUCT_NAME` e todos os caminhos/nomes de processo do `install.ps1` (`Get-Process 'Backbeat Studio'`). Na instalação, se existir `Programs\Backbeat` ou atalhos `Backbeat.lnk` antigos (área de trabalho velha, `Programs` da área de trabalho, Menu Iniciar), remover; `%APPDATA%\Backbeat` nunca é tocado. `-Uninstall` remove os dois nomes.
- [ ] **Step 2:** Sobre, README e CLAUDE.md: nome Backbeat Studio, descrição "app de música: bateria, gravação e, nas próximas fases, teclado, looper e prática". CHANGELOG (Não lançado): janela nova com modos, transporte fixo, renomeado.
- [ ] **Step 3: Testes** — `scripts/build.ps1 -Test`, Expected: tudo passa.
- [ ] **Step 4: Instalar** — `scripts/install.ps1 -NoBuild` (app fechado). Expected: `Programs\Backbeat Studio\Backbeat Studio.exe` existe, `Programs\Backbeat` e `Backbeat.lnk` sumiram, atalhos novos abrem o app com as configurações de antes.
- [ ] **Step 5: Commit + push na `main`** — `feat: renomeia para Backbeat Studio`
