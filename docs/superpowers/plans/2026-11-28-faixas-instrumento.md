# Faixas de instrumento Implementation Plan

> **For agentic workers:** REQUIRED SUB-SKILL: Use superpowers:subagent-driven-development (recommended) or superpowers:executing-plans to implement this plan task-by-task. Steps use checkbox (`- [ ]`) syntax for tracking.

**Goal:** A via fixa EDRUM → SSD5 vira faixa de instrumento (entrada MIDI + plugin VST3 + perfil por faixa, plugin por faixa no motor); nada soa sem faixa configurada; "ouvir" começa desligado.

**Architecture:** `SourceKind::drums` vira `instrument`, com `Source::midiInput` e `Track::instrument`. O motor troca o plugin único e o barramento da bateria por um instrumento opcional por slot (tryLock por slot) e roteia MIDI marcado por dispositivo para os slots que o escutam. O `MidiInputRouter` abre vários dispositivos. Um `InstrumentRack` (thread de mensagens) carrega plugins por faixa, guarda o estado no projeto e calcula o mapeamento. A página Bateria edita a faixa de instrumento escolhida.

**Tech Stack:** C++20, JUCE 8.0.15, CMake, testes `juce::UnitTest` (`BackbeatTests`).

**Spec:** `docs/superpowers/specs/2026-11-28-faixas-instrumento-design.md`

## Global Constraints

- Regras do `CLAUDE.md` do repo: thread de áudio sem alocação, sem lock bloqueante (só `tryLock`), sem I/O, sem log; troca de ponteiro usado pelo áudio por handshake seq_cst ou pelo padrão `setPlugin` (tryLock + devolve o antigo para destruir fora do áudio). Janela do plugin destruída antes do plugin.
- Textos com acento: `L"..."` ou `juce::String::fromUTF8`; maiúsculas com `theme::upper()`.
- `tl::maxTracks = 16`; até `maxMidiInputs = 8` dispositivos MIDI abertos; dispositivo 0 = "pc" (teclado do PC, pads da tela, atalhos globais, botão testar).
- Nada soa sem faixa (exceto metrônomo). "Ouvir" começa desligado em toda faixa nova; `setTrackSource` não liga "ouvir".
- Faixa de instrumento recebe MIDI quando ouvindo ou armada; soa só ouvindo.
- `projeto.json` v3; v1/v2 abrem; origem bateria antiga → instrumento com `LegacyDrumSettings` de `settings.json` e `monitor = true`.
- WAV e .mid de uma faixa de instrumento alinhados amostra a amostra (padrão dos testes atuais de `RecordingSyncTest`).
- Build/teste: `powershell -NoProfile -ExecutionPolicy Bypass -File scripts/build.ps1 -Test`. Commits na `main`, sem push. Arquivos guardados com CRLF no índice (ex. `src/ui/MainComponent.cpp`): conferir `git diff --cached --stat` antes de commitar.

## Review Focus

1. Duas faixas de instrumento escutando o mesmo dispositivo: as duas tocam, cada uma com o próprio mapeamento. (Teste na Task 2.)
2. Trocar o plugin de uma faixa enquanto outra toca: a outra não para nem estala; a faixa trocada sai em silêncio no bloco ocupado. (Teste na Task 2 com plugin falso e tryLock ocupado.)
3. Dispositivo MIDI da faixa desconectado/ausente: a faixa fica vermelha, nada trava, reconectar volta a funcionar ao reabrir. (Teste puro de atribuição de índices na Task 3.)
4. Projeto v2 com faixa Bateria e `settings.json` sem plugin salvo: abre como faixa de instrumento sem plugin (vermelha), sem erro. (Teste na Task 1.)
5. Faixa de instrumento armada sem "ouvir" gravando: grava WAV e .mid, nada sai no mix. (Teste na Task 2.)

---

### Task 1: Modelo v3 (instrumento por faixa)

**Files:** `src/timeline/Project.h/.cpp`, `src/timeline/ProjectJson.h/.cpp`, `src/timeline/ProjectSession.h/.cpp` (passar `LegacyDrumSettings` no `open`), usos mínimos em `src/ui/*`, `src/rec/*` para compilar com comportamento equivalente. Tests: `tests/TimelineModelTests.cpp`, `tests/ProjectSessionTests.cpp`.

**Interfaces (Produces, `bb::tl`):**
```cpp
enum class SourceKind { none, input, app, instrument };
struct Source { SourceKind kind; int inputLeft = -1, inputRight = -1; juce::String appExe; juce::String midiInput, midiInputName; /* == compara tudo menos midiInputName */ };
Source instrumentSource (const juce::String& midiInput = {}, const juce::String& midiInputName = {});
struct Instrument { juce::String pluginPath, stateBase64, profile; };
struct Track { ...; Source source; Instrument instrument; bool monitor = false; ... };
struct LegacyDrumSettings { juce::String midiInput, midiInputName, pluginPath, stateBase64, profile; };
// ProjectJson: leitura recebe const LegacyDrumSettings& (default vazio); v3 grava origem.tipo "instrumento", origem.midi, origem.midiNome, e "instrumento": {plugin, estado, perfil}.
// ProjectSession::open (folder, error, const LegacyDrumSettings& legacy = {})
```
`sourceDefaultName (instrument)` = nome do plugin sem extensão se houver, senão "Instrumento" (recebe a faixa ou o pluginPath — escolha do implementador, testada). `sourceColour (instrument)` = laranja atual da bateria. `canMonitor()` true para input/app/instrument; `isStereo()` true para app/instrument. `addTrack` → `monitor = false` para qualquer origem.

- [ ] **Step 1: Testes que falham:** `addTrack` de app e de instrumento → `monitor == false`; JSON v3 ida e volta de faixa instrumento (midi "edrum-id", nome "EDRUM", plugin "C:/x/SSD5.vst3", estado "QUJD", perfil "Nexus") igual e `versao == 3`; v2 com origem bateria + `LegacyDrumSettings` preenchido → instrumento com os 5 campos e `monitor == true`; v2 bateria com legacy vazio → instrumento sem plugin, sem erro; v1 bateria idem; take antigo `bateria.wav` (import) vira clipe numa faixa instrumento.
- [ ] **Step 2:** rodar → falham.
- [ ] **Step 3:** implementar; onde a UI/Recorder usava `drums`, usar `instrument` com o comportamento de hoje (a faixa instrumento continua ligada ao plugin único e à entrada MIDI única até a Task 2/4). MainComponent passa `LegacyDrumSettings` montado de `settings.json` (`midi.entrada`, `midi.entradaNome`, `plugin.caminho`, estado em `plugin.estados` desse caminho, `midi.perfil`) ao abrir projeto.
- [ ] **Step 4:** rodar → passam.
- [ ] **Step 5:** commit `timeline: faixa de instrumento (entrada MIDI + plugin + perfil), projeto.json v3`.

### Task 2: Instrumento por slot no motor

**Files:** `src/engine/AudioEngine.h/.cpp`, `src/engine/MidiEvent.h`, `src/ui/MainComponent.cpp` (só o necessário para compilar e manter a faixa instrumento tocando: carrega o plugin atual no slot da 1ª faixa instrumento), `src/rec/Recorder.*` (MIDI gravado por slot). Tests: `tests/RecordingTests.cpp`, `tests/TimelineEngineTests.cpp`, `tests/MetronomeTests.cpp` (adaptar).

**Interfaces (Produces, `bb::AudioEngine`):**
```cpp
constexpr int maxMidiInputs = 8;          // índices 1..8 = dispositivos; 0 = pc
struct MidiEvent { ...; std::uint8_t device = 0; };   // índice do dispositivo
struct TimedMidi { ...; std::uint8_t slot = 0; };      // slot que recebeu (gravação)
std::unique_ptr<juce::AudioPluginInstance> setTrackInstrument (int slot, std::unique_ptr<juce::AudioPluginInstance>); // prepara se o dispositivo estiver aberto; devolve o antigo
juce::AudioPluginInstance* getTrackInstrument (int slot) const noexcept;
void setTrackMidiInput (int slot, int device) noexcept;          // -1 = nenhum
void setTrackMapping (int slot, const MappingTable&) noexcept;    // SeqLock por slot
int getTrackLatency (int slot) const noexcept;
```
Saem: `setPlugin/getPlugin`, `setDrumBusGain/takeDrumBusPeak/takeDrumBusClip`, `drumBuffer` fixo. `LiveSource::kind instrument` = saída do plugin do slot. `pushMidi/pushUiMidi` continuam (pushUiMidi força `device = 0`). `panic()` manda CC123 para todos os slots. `RecordTargets::pluginLatency` vira por slot: cada writer de instrumento descarta a latência do próprio plugin (WAV alinhado ao .mid do slot); entradas descartam `inputCompensation` + a maior latência entre os slots de instrumento gravando (mantém a regra "como ouvido"); programas descartam essa mesma maior latência.

Regras no bloco: coletar MIDI das filas uma vez (como hoje, com `MidiTiming`); para cada slot com instrumento, `device` escutado ≥ 0 e (ouvindo ou armado): copiar os eventos desse device para o buffer MIDI do slot aplicando o `MappingTable` do slot (descartados ficam fora); `tryLock` do slot → `processBlock`; ocupado → silêncio. Gravando e armado: notas que o plugin recebeu vão para a fila de MIDI gravado com `slot`.

- [ ] **Step 1: Testes que falham** (plugins falsos já existentes em `TestHelpers.h`/`RecordingTests.cpp`, um por slot): dois slots ouvindo o device 1 com mapeamentos diferentes (36→38 e 36→42) → cada plugin recebe a sua nota; slot ouvindo device 2 não recebe evento do device 1; slot sem "ouvir" e desarmado não recebe MIDI e não soa; slot armado sem "ouvir" gravando → WAV + MIDI gravado com `slot` certo, alinhados amostra a amostra (portar o teste de latência existente para slot), mix sem nada dele; `pushUiMidi` chega no slot que escuta device 0; trocar o instrumento do slot 3 com o slot 1 tocando (segurar o lock do slot 3 num bloco) → slot 1 intacto, slot 3 silêncio naquele bloco; `panic` chega a todos.
- [ ] **Step 2:** rodar → falham.
- [ ] **Step 3:** implementar.
- [ ] **Step 4:** rodar → passam.
- [ ] **Step 5:** commit `motor: instrumento por faixa e MIDI roteado por dispositivo`.

### Task 3: Várias entradas MIDI e .mid por faixa

**Files:** `src/engine/MidiInputRouter.h/.cpp`, `src/rec/Recorder.h/.cpp`, `src/ui/MainComponent.cpp` (uso), `src/input/GlobalHotkeys.*` se precisar. Tests: `tests/RecordingTests.cpp` (ou arquivo novo `tests/MidiRoutingTests.cpp` no CMake).

**Interfaces (Produces):**
```cpp
// MidiInputRouter (thread de mensagens)
void setWanted (const juce::StringArray& identifiers);   // abre os usados (até 8), fecha o resto; índices estáveis
int indexFor (const juce::String& identifier) const;      // 1..8, -1 se não aberto; "pc" -> 0
bool isOpen (const juce::String& identifier) const;
bool popMonitorEvent (MidiEvent&) noexcept;               // evento cru com .device
// função pura testável:
std::array<juce::String, maxMidiInputs> assignMidiSlots (const std::array<juce::String, maxMidiInputs>& current, const juce::StringArray& wanted);
// Recorder: TrackRecordSpec de instrumento grava também "<fileStem>.mid" com as notas do slot (canal original), no lugar de bateria.mid.
```
O mapeamento sai do router (vai por slot no motor). `findPreferredDevice` deixa de abrir a EDRUM sozinha.

- [ ] **Step 1: Testes que falham:** `assignMidiSlots` estável (quem continua mantém o índice), máximo 8, ignora "pc" e vazio; gravação com duas faixas de instrumento → `a.mid` e `b.mid` cada um só com as notas do seu slot, tempos iguais aos do WAV.
- [ ] **Step 2:** rodar → falham.
- [ ] **Step 3:** implementar; MainComponent chama `midiRouter.setWanted` com os `midiInput` das faixas de instrumento e publica `setTrackMidiInput (slot, indexFor (...))` no `syncEngineTracks`.
- [ ] **Step 4:** rodar → passam.
- [ ] **Step 5:** commit `midi: várias entradas abertas pelas faixas; .mid por faixa`.

### Task 4: InstrumentRack (plugins por faixa, estado no projeto)

**Files:** Create `src/engine/InstrumentRack.h/.cpp` (CMakeLists), Modify `src/ui/MainComponent.*`, `src/ui/PluginWindow.*`, `src/timeline/ProjectSession.*` (hook para pegar estados antes de salvar). Tests: `tests/InstrumentRackTests.cpp` (só a parte pura) ou nos existentes.

**Interfaces (Produces, `bb::InstrumentRack`, thread de mensagens):**
```cpp
explicit InstrumentRack (AudioEngine&, PluginHost&);
void sync (const tl::Project&);                       // carrega/descarrega por slot conforme pluginPath; aplica stateBase64 ao carregar; nunca recarrega se o caminho não mudou
juce::String captureState (int slot);                 // estado atual (para salvar no projeto)
bool isLoaded (int slot) const; juce::String loadError (int slot) const;
void openWindow (int slot); void closeWindow (int slot); // janela antes do plugin
MappingTable mappingFor (int slot, const juce::String& profile) const; // catálogo: SSD5 = .ssd5kit do kit carregado, outros = DrumCatalog::builtInGm
std::function<void()> onChanged;
```
Projeto: antes de salvar (e ao fechar a janela do plugin), `track.instrument.stateBase64 = rack.captureState (i)` via `ProjectEditor::setMeta` (não entra no desfazer). Trocar o plugin de uma faixa é operação com desfazer ("Trocar instrumento"). Settings `plugin.caminho/estados` passam a ser usados só para a migração (Task 1).

- [ ] **Step 1: Testes que falham** (partes testáveis sem abrir VST3): `sync` com caminho vazio não carrega e não erra; mesmo caminho em duas chamadas não recarrega (contador de loads via fábrica injetável `std::function<std::unique_ptr<AudioPluginInstance>(const juce::File&, juce::String& err)>`); trocar caminho descarrega o antigo e devolve-o fora do áudio; apagar a faixa descarrega; `mappingFor` com perfil vazio = identidade.
- [ ] **Step 2:** rodar → falham.
- [ ] **Step 3:** implementar e ligar no MainComponent (substitui `loadDrumPlugin/savePluginState/togglePluginWindow` de plugin único).
- [ ] **Step 4:** rodar → passam.
- [ ] **Step 5:** commit `instrumentos: plugin por faixa com estado no projeto`.

### Task 5: Interface (cabeçalho de instrumento e página Bateria por faixa)

**Files:** `src/ui/TimelineView.*`, `src/ui/MainComponent.*`, `src/ui/ShellModel.*` (legendas puras), `src/ui/PadsPage.*`, `src/ui/KeysPage.*`, `src/ui/MappingWindow.*` se dependerem do plugin único. Tests: `tests/ShellModelTests.cpp`; `--shot`.

**Interfaces:** `juce::String sourceCaption (...)` cobre instrumento: "EDRUM · SSD5", "Sem MIDI · SSD5", "EDRUM · sem instrumento", "Teclado do PC · SSD5"; `sourceAvailable` instrumento = dispositivo aberto (ou "pc"/vazio) e plugin carregado.
- "Faixa": menu Áudio (Entrada ▸ / Programa ▸ / Nenhuma) e Instrumento (cria faixa instrumento sem MIDI e sem plugin, nome "Instrumento").
- Cabeçalho de instrumento: botão de origem abre Entrada MIDI ▸ (dispositivos de `MidiInputRouter::availableDevices()` + "Teclado do PC e pads" + "Nenhuma"), Instrumento ▸ (VST3 de `findInstalledVst3` + "Escolher arquivo..."), "Abrir instrumento". "Ouvir" visível. Bloqueios de edição durante tocar/gravar como hoje.
- Página Bateria: seletor "Faixa" no topo (faixas de instrumento; guarda a última em `bateria.faixa` por id); sem faixa de instrumento: texto "Crie uma faixa de instrumento" + botão "Criar faixa de instrumento". Plugin (abrir/trocar/salvar estado), entrada MIDI, perfil, mapeamento, pads e teclado do PC agem na faixa escolhida (teclado/pads mandam no device 0; a faixa escolhida passa a escutar "pc" só se o usuário escolher essa entrada — não mudar sozinho). Volume da página = volume da faixa (com desfazer ao soltar). Sai o volume da bateria (`bateria.volumeDb`).
- [ ] **Step 1: Testes que falham:** as 4 legendas acima e `sourceAvailable` de instrumento (dispositivo fechado → false; plugin não carregado → false).
- [ ] **Step 2:** rodar → falham.
- [ ] **Step 3:** implementar.
- [ ] **Step 4:** rodar → passam; `--shot` gravar (projeto com 2 faixas instrumento + 1 entrada) e bateria (com e sem faixa instrumento); ler os PNGs.
- [ ] **Step 5:** commit `interface: faixa de instrumento no cabeçalho e página Bateria por faixa`.

### Task 6: Documentação

**Files:** `README.md`, `CHANGELOG.md`, `CLAUDE.md` (regras de plugin, mapeamento, MIDI, projeto v3, barramento da bateria removido).
- [ ] **Step 1:** atualizar conferindo o código.
- [ ] **Step 2:** `build.ps1 -Test` passa.
- [ ] **Step 3:** commit `docs: faixas de instrumento`.
