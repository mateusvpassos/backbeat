# Faixas genéricas — design

Data: 2026-11-28. Continuação da fase 2 (timeline). Pedido do usuário depois de testar: "tem umas coisas FIXAS ... deixar mais profissional e genérico, você escolher a entrada, renomear ... igual ali Chrome fixo, Bateria fixo".

## Intenção

Hoje a faixa da timeline tem uma origem de uma lista fixa (Bateria, Chrome, Entrada 1, Entrada 2, Importado), que não muda depois de criada. "Entrada 1/2" são sempre os canais 1 e 2 da interface, e "Chrome" é um programa só, configurado longe da faixa. O mixer (painel separado) tem 4 canais fixos por fonte, então volume, mudo e solo existem em dois lugares.

O usuário quer faixas como num DAW (Reaper/Audacity): cria a faixa, dá nome, escolhe de onde ela grava e troca isso quando quiser. Cada faixa é o próprio canal do mixer.

## Metas

- Faixa com nome livre (edição direto no cabeçalho) e origem escolhida num menu na própria faixa, trocável a qualquer momento (parado):
  - **Nenhuma** (faixa só de clipes importados/movidos);
  - **Bateria** (saída do plugin de bateria);
  - **Entrada da interface**: qualquer canal ativo do dispositivo, pelo nome real, em **mono** ou **par estéreo**;
  - **Programa**: áudio de qualquer programa aberto (captura por processo, a mesma do Chrome hoje), escolhido numa lista de programas abertos, ou digitando o nome do .exe.
- **Mixer nas faixas (escolha do usuário: opção A).** Cada faixa tem volume, mudo, solo, "ouvir" (monitorar a origem ao vivo) e medidor no cabeçalho. O painel Mixer com canais fixos some.
- Várias faixas podem ter a mesma origem.

## Não-metas

- Pan, efeitos por faixa, sends, automação.
- Cor escolhida pelo usuário (cor segue o tipo de origem).
- Gravar MIDI em faixa (o `bateria.mid` continua só como registro do take).

## Anti-metas

- Estalo ou dropout ao trocar origem, criar ou apagar faixa.
- Ficar com dois lugares para o mesmo volume.
- Perder o que o app já fazia: ouvir a bateria tocando em qualquer modo, capturar o Chrome, gravar entradas compensadas na latência, medidor de saída.

## Restrições

- Regras de tempo real do `CLAUDE.md` (sem alocação/lock/I/O na thread de áudio; troca de recursos por handshake seq_cst; `SpscQueue`, atômicos).
- `tl::maxTracks = 16`.
- Projetos v1 continuam abrindo.

## Abordagens

| | Abordagem | Troca | Decisão |
|---|---|---|---|
| A | Mixer nas faixas: cada faixa da timeline é um canal (reprodução + origem ao vivo), painel Mixer some | Um lugar só, igual DAW; refaz os canais fixos do motor (`TrackId`) | **Escolhida pelo usuário** |
| B | Faixas escolhem origem/nome, mixer continua com canais por fonte | Menos trabalho; volume duplicado, fica "não profissional" | Descartada |

## Desenho (decidido)

### Modelo (`src/timeline`)

- `Origin` vira `Source { kind: none | drums | input | app; int inputLeft = -1, inputRight = -1 /* -1 = mono */; juce::String appExe; }`. Índices de entrada = canal do dispositivo (índice entre todos os canais de entrada do dispositivo, como `getInputChannelNames()`), para não mudar de sentido se o usuário ativar outros canais.
- `Track` ganha `bool monitor` ("ouvir"); `gainDb/mute/solo` já existem e passam a valer de verdade para a origem ao vivo também.
- `projeto.json` v2 grava a origem nova. Leitura de v1: bateria→drums, chrome→app `chrome.exe`, entrada1→input canal 0 mono, entrada2→input canal 1 mono, importado→none.
- Trocar origem e "ouvir" são operações com desfazer (como renomear).
- Nome padrão ao criar: o rótulo da origem ("Bateria", "Entrada 1", "Entrada 1+2", "chrome", "Faixa 3" para nenhuma).

### Motor (`AudioEngine`)

- Os canais fixos (`trackDrums/Chrome/Input1/Input2`) dão lugar a `maxTracks` canais de faixa no motor, indexados como os slots do `TimelinePlayer` (faixa i = slot i). Cada canal tem atômicos: ganho, mudo, solo, ouvir, tipo de origem, canais de entrada (L/R), slot de programa, picos.
- Som de um canal = reprodução dos clipes (slot do player) + origem ao vivo se "ouvir" ligado. Volume/mudo/solo valem para os dois. Solo é entre faixas.
- **Bateria ao vivo** (escolha do Claude): o plugin continua soando sempre, por um barramento próprio "Bateria" com volume na página Bateria, em qualquer modo, haja ou não faixa Bateria (tocar a bateria não pode depender de criar faixa). Por isso faixa com origem Bateria não tem "ouvir" (já se ouve); ela só grava. Solo de faixa não cala o barramento da bateria.
- **Programas** (escolha do Claude): até 4 capturas ao mesmo tempo (uma por .exe distinto usado por alguma faixa). `ChromeCapture` vira um gerenciador de capturas por processo; cada captura tem seu `LoopbackStream` + `DriftResampler` num slot fixo do motor (handshake seq_cst como `setChromeStream`). A captura liga sozinha quando alguma faixa usa aquele programa e desliga quando nenhuma usa; some o toggle "Capturar o áudio do Chrome" e o campo do .exe.
- "Ouvir" padrão: ligado para Programa (como o Chrome hoje, sempre misturado), desligado para Entrada (evita microfonia).
- Medidor da faixa: nível da origem ao vivo antes do fader quando armada ou ouvindo (o que vai para a gravação); senão, reprodução depois do fader.

### Gravação

- Um `DiskWriter` por faixa armada (com origem diferente de Nenhuma), arquivo `audio/take-N/<nome-da-faixa-sanitizado>.wav` (sufixo se repetir). Mono para entrada mono, estéreo para o resto.
- Entradas mantêm a compensação de latência (`inputCompensation`); Bateria e Programa mantêm o descarte da latência do plugin como hoje.
- `bateria.mid` gravado quando há faixa Bateria armada.
- Ao parar, cada arquivo vira clipe na sua faixa em `timelineStart` (como hoje, mas por faixa em vez de por origem).

### Interface

- Cabeçalho da faixa: nome editável (duplo clique), botão de origem com o texto da origem ("Entrada 1+2 · UMC22", "chrome.exe", "Bateria · SSD5") que abre o menu (Nenhuma / Bateria / Entrada ▸ mono e pares / Programa ▸ abertos + "Outro..."), armar, M, S, ouvir (fone; só Entrada/Programa), volume (slider compacto), medidor. Menu "⋯" continua com renomear/apagar.
- "Nova faixa": abre o mesmo menu de origem.
- Painel Mixer e botão "Mixer" saem. Para onde vai o que tinha lá:
  - volume master → barra de transporte, ao lado do medidor de saída;
  - ajuste fino da compensação das entradas e status das capturas de programa → Configurações (engrenagem).
- Origem indisponível (canal que não existe mais, programa fechado) aparece em vermelho no botão de origem, sem apagar nada.

## Fica com o builder

- Formato interno dos canais no motor, como publicar origem/canais para a thread de áudio (atômicos por campo ou SeqLock por faixa), e limite de canais de entrada.
- Como listar programas abertos (janelas visíveis → exe).
- Migração de `settings.json` (`mixer.*`, `chrome.*`): pode ignorar; master pode vir de `mixer.masterDb`.
- Testes: padrão do Backbeat (motor com dispositivo/plugin falsos, amostra a amostra), cobrindo origem por faixa, solo entre faixas, várias faixas com a mesma origem, entrada estéreo, leitura de projeto v1.
