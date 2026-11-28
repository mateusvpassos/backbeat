# Faixas de instrumento — design

Data: 2026-11-28. Continua `2026-11-28-faixas-genericas-design.md`. Pedido do usuário ao ver que a bateria soava sempre: "deixar o programa genérico ... tudo que eu quero ouvir eu tenho que configurar, cada MIDI, cada instrumento/entrada nas interfaces". Desenho confirmado pelo usuário ("isso mesmo").

## Intenção

Nada soa sozinho. Hoje a EDRUM → SSD5 é uma via fixa do motor (barramento da bateria, um plugin só, uma entrada MIDI só). Ela vira uma faixa como qualquer outra. Só toca o que uma faixa configurada pelo usuário manda tocar.

## Metas

- Dois tipos de faixa:
  - **Áudio**: origem Entrada (mono/estéreo), Programa ou Nenhuma (como hoje).
  - **Instrumento**: **entrada MIDI** (qualquer dispositivo MIDI aberto pelo nome, "Teclado do PC e pads", ou nenhuma) + **instrumento** (qualquer plugin VST3; os sons próprios entram na fase 3) + **perfil de mapeamento** opcional (o mapeamento da EDRUM vira opção da faixa).
- Cada faixa de instrumento tem a **própria instância** do plugin. Várias tocam ao mesmo tempo (ex.: EDRUM → SSD5 e Master25 → piano).
- Uma faixa de instrumento recebe MIDI quando "ouvir" está ligado ou quando está armada; soa só com "ouvir" ligado.
- Gravar faixa de instrumento grava o áudio dela (WAV, vira clipe) e as notas (`<nome>.mid` no take).
- **"Ouvir" começa desligado em toda faixa nova**, de qualquer tipo (vale também para Programa, mudando o padrão anterior).
- Página Bateria passa a editar a **faixa de instrumento escolhida** (seletor de faixa no topo): instrumento (escolher/abrir plugin, salvar estado), entrada MIDI, perfil/mapeamento, pads, teclado do PC.
- Estado do plugin salvo **no projeto**, por faixa.
- Projetos atuais: a faixa de origem Bateria vira faixa de instrumento com a entrada MIDI, o plugin, o estado e o perfil que estavam nas configurações (`settings.json`), com "ouvir" ligado (para continuar soando como antes).

## Não-metas

- Sons próprios (fase 3), piano roll, editar MIDI gravado, MIDI por canal (a faixa escuta todos os canais do dispositivo), efeitos por faixa.
- Saída MIDI para dispositivos externos.

## Anti-metas

- Algo soar sem faixa configurada (exceto o metrônomo, que tem botão próprio).
- Estalo ao trocar/carregar plugin de uma faixa enquanto outras tocam.
- Perder a precisão atual: MIDI x WAV alinhados amostra a amostra, `MidiTiming` (menor latência / estável), mapeamento da EDRUM com chimbal.

## Restrições

- Regras de tempo real do `CLAUDE.md`. Plugin trocado só pela thread de mensagens, protegido por `tryLock` por faixa (bloco sai em silêncio se ocupado).
- `tl::maxTracks = 16`. Até 8 dispositivos MIDI abertos ao mesmo tempo (escolha do Claude).
- Projeto vira `projeto.json` v3; v1 e v2 continuam abrindo.

## Abordagens

| | Abordagem | Troca | Decisão |
|---|---|---|---|
| A | Instrumento como tipo de faixa, plugin por faixa no motor, MIDI marcado por dispositivo e roteado por faixa | Genérico de verdade, igual DAW | **Escolhida** (confirmada pelo usuário) |
| B | Manter a via fixa da bateria e só deixá-la desligável | Pouco trabalho; continua "fixo", contra o pedido | Descartada |

## Desenho

### Modelo

- `SourceKind` ganha `instrument` e perde `drums`.
- `Source` ganha `juce::String midiInput` (identificador do dispositivo; `"pc"` = teclado do PC e pads; vazio = nenhuma) e `juce::String midiInputName` (para mostrar quando o dispositivo não está conectado).
- `Track` ganha `Instrument instrument { juce::String pluginPath; juce::String stateBase64; juce::String profile; }` (vale só para faixa de instrumento).
- `addTrack`: `monitor = false` sempre. `setTrackSource` não liga "ouvir".
- v3 grava `"midi"` na origem e `"instrumento": { "plugin", "estado", "perfil" }`. Leitura de v1/v2: origem bateria → instrumento com `LegacyDrumSettings { midiInput, midiInputName, pluginPath, stateBase64, profile }` passado por quem abre o projeto (vem do `settings.json`) e `monitor = true`.

### Motor

- Cada slot de faixa tem um instrumento opcional: plugin, buffer próprio, `SpinLock` usado só com `tryLock`. `setTrackInstrument (slot, unique_ptr<AudioPluginInstance>)` devolve o anterior para ser destruído fora do áudio (padrão do `setPlugin`). O plugin único, o barramento da bateria e `setDrumBusGain` saem.
- MIDI: cada evento das filas leva o índice do dispositivo (0 = teclado do PC/pads; 1..8 = dispositivos abertos). Cada slot de instrumento publica (atômico) o índice que escuta e uma `MappingTable` (`SeqLock` por slot). No bloco, os eventos do dispositivo vão para os slots que o escutam e estão ouvindo ou armados, passando pelo mapeamento do slot. `MidiTiming` continua valendo.
- Saída do plugin do slot = origem ao vivo do slot (`kind instrument`): soma com "ouvir", grava quando armado, medidor como as outras origens.
- Gravação: WAV da saída do plugin e as notas recebidas, com a posição em amostras, marcadas pelo slot (fila de MIDI gravado com o slot). Latência do plugin compensada por faixa (WAV e .mid alinhados como hoje).
- Pânico/All Notes Off vale para todos os slots.

### Entradas MIDI

- `MidiInputRouter` abre o conjunto de dispositivos usados por alguma faixa (fechar o que ninguém usa) e marca cada mensagem com o índice. Monitor da UI (última nota) por dispositivo.
- Teclado do PC, pads da tela e atalhos globais mandam para o dispositivo 0 ("pc").

### Instrumentos (thread de mensagens)

- Um gerenciador carrega/descarrega o plugin de cada faixa de instrumento conforme o projeto (carregar é assíncrono ao clicar; ao abrir projeto, carrega um por um), aplica o estado salvo, devolve o estado atual para salvar no projeto (ao salvar o projeto e ao fechar a janela do plugin), abre a janela do plugin da faixa e calcula a `MappingTable` (perfil + catálogo do plugin: SSD5 = .ssd5kit, outros = GM).

### Interface

- "Nova faixa": menu com Áudio (Entrada ▸ / Programa ▸ / Nenhuma) e Instrumento.
- Cabeçalho da faixa de instrumento: botão de origem mostra "MIDI · instrumento" (ex.: "EDRUM · SSD5"), menu com Entrada MIDI ▸ (dispositivos + Teclado do PC e pads + Nenhuma), Instrumento ▸ (plugins VST3 encontrados + Escolher arquivo...), Abrir instrumento. "Ouvir" disponível. Vermelho se o dispositivo MIDI não está conectado ou o plugin não carregou.
- Página Bateria: seletor "Faixa" (faixas de instrumento do projeto; sem nenhuma, mensagem "Crie uma faixa de instrumento no Gravar" e botão para criar). O resto da página atual (plugin, MIDI, perfil, mapeamento, pads) passa a agir sobre a faixa escolhida. Volume = o da faixa. Sai o volume da bateria.
- Metrônomo continua no transporte/página Bateria.

## Fica com o builder

- Estrutura interna dos slots de instrumento, tamanho das filas, como marcar o dispositivo no evento.
- Compensação de latência entre faixas na gravação (cada WAV alinhado ao próprio .mid é obrigatório; alinhamento entre faixas segue a regra de hoje).
- Onde o seletor de faixa da página Bateria guarda a última escolha.
- Testes no padrão do Backbeat (motor com dispositivo e plugin falsos).
