# Instrumentos do projeto Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** Instrumentos do projeto (entrada + cadeia de plugins com efeitos + perfil + volume/ouvir) separados das faixas; faixas, Looper, Tocar e Praticar usam instrumentos; tela Instrumentos no lugar da Bateria; app sem nada "de bateria" fora do lugar.

**Architecture:** Modelo `tl::Instrument` no projeto (v4) e `Track::instrumentId`. No motor, canais de instrumento (entrada ao vivo → plugin de instrumento → efeitos → volume/ouvir → mixBus) separados dos slots de reprodução das faixas; gravação, looper e praticar capturam o canal do instrumento depois dos efeitos. `InstrumentRack` carrega instrumento + efeitos por canal. Tela `InstrumentsPage` substitui a página Bateria.

**Tech Stack:** C++20, JUCE 8.0.15, `juce::UnitTest`.

**Spec:** `docs/superpowers/specs/2026-12-03-instrumentos-design.md`

## Global Constraints

- Regras do `CLAUDE.md` do repo (thread de áudio sem alocação/lock bloqueante/I/O/log; troca de plugin só pela thread de mensagens com `tryLock` e o antigo destruído fora do áudio; janela antes do plugin; `L"..."`; `theme::upper()`; CRLF no índice — conferir `git diff --cached --stat`; nunca abrir janela visível; prints só por `--shot`).
- Limites: 16 instrumentos (`tl::maxInstruments`), 16 faixas (`tl::maxTracks`), 8 efeitos por instrumento (`tl::maxEffects`).
- Nada soa sem instrumento configurado com "ouvir" ligado (exceto metrônomo); "ouvir" começa desligado.
- Gravação = saída do instrumento depois dos efeitos; latência total (instrumento + efeitos) entra no `recordSkipFor`; WAV e `.mid` alinhados amostra a amostra (testes atuais de `RecordingTests` continuam valendo, portados).
- Build/teste: `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Test`. Commits na `main`, sem push.

## Review Focus

1. Duas faixas usando o mesmo instrumento: o som ao vivo sai uma vez só; as duas gravam o mesmo sinal. (Teste na Task 2.)
2. Efeito trocado/removido/desligado com o instrumento tocando: sem estalo grande nem leitura de plugin liberado. (Teste na Task 2/3.)
3. Projeto v3 com faixa EDRUM→SSD5, faixa Entrada 1 e faixa Chrome abre como 3 instrumentos + 3 faixas, mesmos plugins/estado/perfil/ouvir/volume. (Teste na Task 1.)
4. Instrumento apagado com faixa armada/loop/tela Tocar/Praticar usando: tudo para de usar sem travar; faixa fica sem origem. (Testes nas Tasks 1 e 5.)
5. Latência de um efeito VST entra na compensação: WAV da faixa alinhado ao `.mid`. (Teste na Task 2 com plugin falso com latência.)

---

### Task 1: Modelo v4 (instrumentos no projeto)

**Files:** `src/timeline/Project.h/.cpp`, `src/timeline/ProjectJson.cpp`, `src/timeline/ProjectEditor.*` (setters sem desfazer do estado de plugins dos instrumentos, como hoje), testes `tests/TimelineModelTests.cpp`, `tests/ProjectSessionTests.cpp`; usos mínimos no resto para compilar (comportamento equivalente via um adaptador provisório, se preciso).

**Interfaces (Produces, `bb::tl`):**
```cpp
constexpr int maxInstruments = 16, maxEffects = 8;
enum class InputKind { none, midi, audio, app };
struct InstrumentInput { InputKind kind = InputKind::none; juce::String midiInput, midiInputName; int left = -1, right = -1; juce::String appExe; };
struct PluginRef { juce::String path, stateBase64; bool bypass = false; };
struct Instrument { juce::String id, name; InstrumentInput input; PluginRef plugin; /* instrumento (só MIDI) */ std::vector<PluginRef> effects; juce::String profile; float gainDb = 0; bool monitor = false; };
struct Track { juce::String id, name; juce::String instrumentId; /* "" = sem origem */ float gainDb = 0; bool mute = false, solo = false, armed = false; std::vector<Clip> clips; };
struct Project { ...; std::vector<Instrument> instruments; std::vector<Track> tracks; ... };
juce::String addInstrument (Project&, const InstrumentInput&, const juce::String& name);   // "" no limite
bool removeInstrument (Project&, const juce::String& id);   // faixas que usam ficam sem origem
const Instrument* findInstrument (const Project&, const juce::String& id); Instrument* findInstrument (Project&, const juce::String& id);
juce::String instrumentDefaultName (const InstrumentInput&, const PluginRef&);   // "Teclado"/nome do som/plugin, "Entrada 1", "Entrada 1+2", "chrome"
bool isDrumInstrument (const Instrument&);   // Bateria Backbeat, SSD5 (PluginHost::isSsd5 via caminho) ou perfil não vazio
```
Migração (leitura v1–v3): cada faixa com origem vira instrumento (MIDI: plugin/estado/perfil/entrada; Entrada N: áudio com canais; Programa: app) e a faixa passa a apontar para ele; `monitor` e `gainDb` da faixa vão para o instrumento e a faixa fica com ganho 0 dB; faixas com origem idêntica compartilham o instrumento. Projeto novo: sem instrumentos e sem faixas. JSON v4: chave `instrumentos` (lista) e `faixas[].instrumento` (id).

- [ ] **Step 1: Testes que falham:** add/remove/limite (16; remover limpa `instrumentId` das faixas); ida e volta JSON v4 de 3 instrumentos (MIDI com plugin+2 efeitos um bypass, áudio estéreo, app) e faixas apontando; v3 com faixa EDRUM→SSD5 (estado, perfil, ouvir, −3 dB), faixa Entrada 1 e faixa Chrome → 3 instrumentos com esses dados e 3 faixas a 0 dB; duas faixas v3 de mesma origem → 1 instrumento; `isDrumInstrument`; `instrumentDefaultName`.
- [ ] **Step 2–4:** implementar, rodar.
- [ ] **Step 5:** commit `projeto: instrumentos do projeto (v4)`.

### Task 2: Canais de instrumento no motor

**Files:** `src/engine/AudioEngine.h/.cpp` (canais de instrumento: entrada ao vivo [MIDI→plugin / canais / app] → cadeia de efeitos → ganho/ouvir/medidor → mixBus; faixas: só reprodução dos clipes + armar apontando para um canal de instrumento), `src/rec/Recorder.*`, `src/engine/LooperEngine.*`/`PracticeEngine.*` (origem = canal de instrumento), testes `tests/RecordingTests.cpp`, `tests/TimelineEngineTests.cpp`, `tests/LooperEngineTests.cpp`, `tests/PracticeEngineTests.cpp`.

**Interfaces (Produces, `bb::AudioEngine`):**
```cpp
// canal de instrumento c (0..maxInstruments-1)
void setInstrumentInput (int c, const LiveSource&);                         // tipo + canais ativos/app slot (como hoje)
std::unique_ptr<juce::AudioPluginInstance> setInstrumentPlugin (int c, std::unique_ptr<juce::AudioPluginInstance>);
std::unique_ptr<juce::AudioPluginInstance> setInstrumentEffect (int c, int index, std::unique_ptr<juce::AudioPluginInstance>); // 0..maxEffects-1
void setInstrumentEffectBypass (int c, int index, bool) noexcept;
void setInstrumentGain (int c, float) noexcept; void setInstrumentMonitor (int c, bool) noexcept;
void setInstrumentMidiInput (int c, int device) noexcept; void setInstrumentMapping (int c, const MappingTable&) noexcept;
float takeInstrumentPeak (int c) noexcept; int getInstrumentLatency (int c) const noexcept;  // instrumento + efeitos ativos
// faixa t: reprodução + gravação
void setTrackRecordSource (int t, int instrumentChannel) noexcept;          // -1 = nenhum
void setTrackGain/Mute/Solo/Armed (int t, ...) noexcept;                   // valem para a reprodução (armar só medidor/gravação)
```
Regras: canal de instrumento recebe MIDI se ouvindo, ou armado por alguma faixa, ou fonte do looper/praticar/Tocar endereçado; soa só com "ouvir"; efeitos processados em série in-place com `tryLock` por plugin (ocupado = passa direto, sem estalo maior que o bloco); efeito em bypass = pula; pânico/mapeamento/blocked-channels por canal de instrumento (como hoje por slot); `pushTargetedNote/Message` e `auditionNote` passam a mirar canal de instrumento; gravação de faixa = sinal do canal depois dos efeitos e antes do ganho/ouvir; `recordSkipFor` usa `getInstrumentLatency`; solo das faixas vale para a reprodução, não para o som ao vivo.

- [ ] **Step 1: Testes que falham** (portar os atuais): duas faixas armadas no mesmo instrumento → dois WAVs iguais, som ao vivo uma vez; efeito falso (ganho ×0,5, latência 32) na cadeia → WAV = saída × 0,5 e alinhado ao `.mid` (latência total); bypass do efeito; troca de efeito com o lock ocupado → passa direto naquele bloco; looper e praticar gravam/capturam o canal de instrumento; solo de faixa não cala o som ao vivo.
- [ ] **Step 2–4:** implementar, rodar.
- [ ] **Step 5:** commit `motor: canais de instrumento com cadeia de efeitos`.

### Task 3: InstrumentRack com cadeia de efeitos

**Files:** `src/engine/InstrumentRack.*`, `src/ui/PluginWindow.*`, `src/ui/MainComponent.cpp` (sync das entradas MIDI/apps a partir dos instrumentos; `syncEngine*`), testes `tests/InstrumentRackTests.cpp`.

**Interfaces:** `void sync (const tl::Project&)` carrega o plugin de instrumento e os efeitos de cada instrumento no canal (índice do instrumento), um por volta do laço, sem recarregar o que não mudou (chave = instrumento id + posição + caminho), cache de estado ao vivo por (instrumento id, posição, caminho), `captureStates`/`captureStateOf (instrumentId)`, `openWindow (instrumentId, index /* -1 = instrumento */)`, `isLoaded (instrumentId, index)`, `loadError (...)`, `mappingFor (instrumentId)`, `catalogFor (pluginPath)`. Efeitos aceitam qualquer VST3 (lista de `findInstalledVst3`; marcar instrumento x efeito pela `PluginDescription` quando disponível).

- [ ] **Step 1: Testes que falham** (fábrica falsa): instrumento com plugin + 2 efeitos carrega 3; mover efeito (reordenar) não recarrega, só troca de posição; remover efeito descarrega só ele; estado ao vivo sobrevive a desfazer remoção; instrumento apagado descarrega tudo (janelas antes).
- [ ] **Step 2–4:** implementar, rodar. **Step 5:** commit `instrumentos: rack com cadeia de efeitos`.

### Task 4: Tela Instrumentos (substitui a Bateria)

**Files:** Create `src/ui/InstrumentsPage.h/.cpp` (+ `InstrumentCard`); Modify `src/ui/MainComponent.*` (modo `instrumentos` = `Ctrl+2` no lugar de `bateria`; mover para cá perfil/mapeamento/pads/teclado-do-PC-como-pads/"bata num pad"/tempo das notas da página Bateria; tirar a página Bateria), `src/ui/ShellModel.*` (modo e rótulo), `--shot --modo=instrumentos`, testes de lógica pura (legendas, nomes padrão) em `tests/ShellModelTests.cpp`.

Tela: barra com "Adicionar instrumento" (menu: MIDI ▸ dispositivos/Teclado do PC; Entrada da interface ▸ mono/pares; Programa ▸ abertos/Outro...); lista de cartões. Cartão: nome (duplo clique renomeia), entrada (botão com menu), cadeia (instrumento: botão com Sons Backbeat ▸ categorias/sons, Bateria Backbeat ▸ kits, VST3 ▸, Escolher arquivo...; efeitos: lista com ligar/desligar, abrir, ↑, ↓, remover, "+ Efeito"), perfil de mapeamento (só MIDI; "Mapeamento..." abre a janela atual), volume, ouvir, medidor, remover (confirma se usado, lista onde). Seleção de um cartão mostra embaixo a área de bateria (pads de teste, "bata num pad", teclado do PC como pads) só se `isDrumInstrument`. Travas ao tocar/gravar como hoje (trocar entrada/plugin/efeitos). Desfazer: adicionar/remover/renomear/trocar entrada/trocar plugin/adicionar-remover-mover efeito (sim); estado de plugin, bypass e volume do instrumento ao soltar (como faixa).

- [ ] **Step 1–4:** testes puros; implementar; `build.ps1 -Test`; `--shot --modo=instrumentos` (projeto com Teclado/Sons, Bateria/Bateria Backbeat com perfil, Guitarra/Entrada 1 com 2 efeitos, Chrome) e vazio; ler PNGs.
- [ ] **Step 5:** commit `interface: tela Instrumentos`.

### Task 5: Faixas, Looper, Tocar e Praticar usando instrumentos

**Files:** `src/ui/TimelineView.*` (cabeçalho: origem = instrumento [menu com os instrumentos + "Nenhuma" + "Novo instrumento..." que leva à tela Instrumentos], armar, M, S, volume/medidor da reprodução; tira entrada MIDI/plugin/ouvir do cabeçalho), `src/ui/MainComponent.cpp`, `src/looper/LooperSession.*` + `ui/LooperPage/LoopCard` (origem = instrumento), `src/ui/PlayPage.*` (seletor = instrumento MIDI; pads começam em Bateria se `isDrumInstrument`, senão Acordes; kit só se instrumento de bateria; Volume do knob = volume do instrumento; CC70–77/pads do Master25 pelo instrumento), `src/ui/Practice*` (jogador = instrumento MIDI), testes correspondentes.

- [ ] **Step 1: Testes que falham:** faixa com instrumento apagado fica sem origem e desarmada; loop com instrumento apagado cancela/fica tocando o que tem; `PlayModel`: modo inicial dos pads por tipo de instrumento; praticar recusa jogar sem instrumento MIDI.
- [ ] **Step 2–4:** implementar; `build.ps1 -Test`; prints de gravar/tocar/looper/praticar.
- [ ] **Step 5:** commit `faixas, looper, tocar e praticar usam instrumentos`.

### Task 6: Coesão e documentação

**Files:** `src/ui/MainComponent.*` (painel Áudio → diálogo da engrenagem; metrônomo: compasso/Tap/volume num menu do botão Metrônomo do transporte, `src/ui/TransportBar.*`), revisão de textos em todas as telas (Instrumento, Entrada, Faixa, Ouvir, Armar; nada de "bateria" fora de bateria; nomes padrão), `README.md`, `CHANGELOG.md`, `CLAUDE.md` (reescrever as regras de instrumento/slot/página Bateria/Tocar para o modelo novo).
- [ ] **Step 1:** prints de todas as telas (`--shot` em cada modo + engrenagem) com um projeto de exemplo; listar o que destoa; corrigir.
- [ ] **Step 2:** `build.ps1 -Test`; prints de novo; ler.
- [ ] **Step 3:** commit `interface: coesão (áudio na engrenagem, metrônomo no transporte, termos)` e `docs: instrumentos do projeto`.
