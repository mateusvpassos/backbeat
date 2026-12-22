# Backbeat Studio

Backbeat Studio: app de música para Windows: instrumentos (teclado, bateria eletrônica, guitarra na interface, programas), tocar, gravação em timeline, looper e prática (o modo Praticar substitui o Rubato). Cada instrumento é uma entrada (MIDI, canal da interface ou programa) com um plugin VST3 (feito para o **Steven Slate Drums 5** mas aceita qualquer VST3) e uma cadeia de efeitos, e toca pelo ASIO da sua interface com o menor atraso possível. Junto, captura o áudio de programas (navegador, Spotify...) sem cabo virtual e grava tudo em faixas alinhadas amostra a amostra, prontas para abrir numa DAW.

C++20 / JUCE 8 / CMake. Interface em português do Brasil.

*Practice and recording host for Windows: project instruments (MIDI input + any VST3 + an effects chain, e.g. e-drums into a drum plugin) over ASIO, per-process browser audio capture, sample-accurate multitrack takes. The interface is in Brazilian Portuguese.*

## Baixar

[**Instalador da última versão**](https://github.com/mateusvpassos/backbeat/releases/latest) (Windows 64 bits, sem administrador). Ele não é assinado: no aviso do SmartScreen, clique em **Mais informações → Executar assim mesmo**. Seus projetos e ajustes ficam ao atualizar ou desinstalar.

## Requisitos

- Windows 10 2004 ou mais novo (a captura por processo usa o loopback do WASAPI dessa versão)
- Interface de áudio com driver **ASIO** (recomendado; sem ela, o app usa a saída do Windows, com mais atraso)
- Bateria eletrônica ou teclado com saída MIDI (USB), ou só o teclado do PC
- Opcional: um plugin **VST3** de instrumento, por exemplo de bateria (o SSD5 não acompanha o Backbeat). O Backbeat já traz dois instrumentos próprios, **Sons Backbeat** e **Bateria Backbeat**

## Recursos

- **Modos e transporte:** trilho lateral com os modos Tocar, Instrumentos, Gravar, Looper e Praticar; `Ctrl+1` a `Ctrl+5` trocam de modo. A barra de transporte (voltar, tocar, gravar, relógio, andamento, metrônomo, contagem, VU) fica fixa no rodapé em todos os modos; a seta ao lado do botão Metrônomo abre compasso, Tap e volume do clique. Latência, CPU, dispositivo, saída e ajuste fino ficam na engrenagem; o ⓘ no topo abre o Sobre.
- **Instrumentos embutidos** (sem plugin, aparecem primeiro no menu de instrumento):
  - **Sons Backbeat** (`builtin:sons`): 27 sons do Overtone (18 sintetizados + 9 gravados: pianos, órgão de tubos, violão, baixo, vibrafone, harpa, sax...), com filtro, ressonância, ataque, release, vibrato, reverb e delay sincronizado ao andamento do projeto.
  - **Bateria Backbeat** (`builtin:bateria`): 23 peças, kits Acústico, Eletrônico, 808 e Lo-fi, mapa General MIDI (a caixa fantasma é a nota 38 com força baixa).
  - Os sons gravados ficam em `samples\` ao lado do executável (CC0, ver [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md)); carregam numa thread própria e, enquanto carregam, o som toca em síntese.
- **Modo Tocar:** escolha um instrumento MIDI do projeto e toque direto nele. Lista de sons (Sons Backbeat), kits (Bateria Backbeat) ou o plugin dele, 8 knobs (Volume do instrumento e os 7 do Sons Backbeat; CC70-77 de um controlador Master25 os movem), pads em três modos (Bateria, Acordes, Funções, com instrumento próprio para os pads de bateria; começam em Bateria se o instrumento é de bateria, senão em Acordes), teclado na tela de 25 a 88 teclas e teclado do PC (`A W S E D F T G Y H U J K O L P Ç`, `Z`/`X` oitava, `1`-`8` pads) só enquanto a tela está aberta. Oitava, transpor, sustain e curva de força. O instrumento recebe as notas se está com **Ouvir** ou armado, mas só soa com **Ouvir**. Sem instrumento MIDI, o botão **Criar instrumento** monta um com o Sons Backbeat.
- **Tela Instrumentos (`Ctrl+2`):** lista de instrumentos do projeto (até 16). Cada cartão tem nome (duplo clique renomeia), **Entrada** (um dispositivo MIDI, **Teclado do PC e pads**, canais da interface mono ou estéreo, ou um programa), **Instrumento** (Sons Backbeat com som, Bateria Backbeat com kit, qualquer VST3 de instrumento; só para entrada MIDI), **Perfil** de mapeamento (**Nenhum** = as notas chegam como vieram; o teclado do PC nunca é mapeado), **Efeitos** (até 8 VST3 em ordem, cada um com ligar/desligar, abrir, subir, descer e remover), volume, **Ouvir** (liga o som ao vivo; nasce desligado) e medidor. A gravação e o Looper pegam a saída do instrumento depois dos efeitos. Recebe MIDI armado ou com **Ouvir** e só soa com **Ouvir**. Até 8 dispositivos MIDI abertos ao mesmo tempo. Nada soa sem um instrumento (só o metrônomo): projeto novo começa sem instrumentos. O estado dos plugins fica no projeto. A lista de VST3 vem de `Common Files\VST3`, da pasta VST3 do usuário e das pastas de **Adicionar pasta de VST3...**; trocar o plugin aparece no desfazer como **Trocar instrumento**. Adicionar, remover (confirma se faixas usam), renomear, trocar entrada ou plugin e mexer nos efeitos têm desfazer (`Ctrl+Z`/`Ctrl+Y` na tela) e ficam travados enquanto toca ou grava. Para instrumentos de bateria aparecem embaixo os pads de teste e o **bata num pad**.
- **Mapeamento** (janela **Mapeamento...**, do instrumento escolhido): perfil e mapeamento de pads, curva de força, teclas do PC e pedal do chimbal. Só para instrumentos MIDI com perfil.
  - **Pads:** bata num pad e escolha a peça. Com o SSD5 a lista vem do próprio kit `.ssd5kit`; com outro plugin, da tabela General MIDI. Curva de força, força mínima e pedal do chimbal (CC, inverter, faixa, calibração).
  - **Teclado:** teclas do PC tocam peças ou disparam comandos (Gravar, Tocar, Parar, Pânico, Metrônomo). Comandos podem ser **globais** e funcionar com o navegador na frente.
  - **Perfis:** novo, duplicar, renomear, excluir. O perfil inicial "Nexus (General MIDI)" corrige o que difere entre GM e SSD5 (ex.: GM 50 é tom, no SSD5 é splash).
- **Gravação:** **● Gravar** (F9), **▶ Tocar** (F10), **■ Parar** (F8). A gravação começa no cursor da timeline e cada take vira uma pasta `<projeto>\audio\take-N\` dentro do projeto aberto (projetos novos ficam em `Música\Backbeat`, pasta que pode ser trocada) com:
  - um WAV por faixa armada, com o nome da faixa (`Teclado.wav`, `Guitarra.wav`...), 24 bits, todos com o mesmo início e tamanho; a faixa grava o instrumento dela, depois dos efeitos;
  - `<nome da faixa>.mid` (uma por faixa armada cujo instrumento é MIDI): as notas que o plugin dele recebeu (já mapeadas), com o CC4 do chimbal, o andamento e o compasso do metrônomo, alinhado amostra a amostra com o WAV da faixa;
  - `sessao.json`: duração, taxa, perfil, kit, andamento e perdas (se o disco não deu conta).

  **Tocar** toca o áudio gravado na timeline (não refaz o instrumento pelo MIDI). Ao parar, o cursor volta para onde o tocar ou o gravar começou; tocar para sozinho no fim do projeto, exceto dentro do loop. Para gravar, prefira **Ritmo estável** em "Tempo das notas" (no modo **Menor latência** cada nota cai no início do bloco seguinte).
- **Captura de programas sem cabo virtual nem Voicemeeter:** loopback por processo do WASAPI, até 4 programas ao mesmo tempo (cada um num instrumento com entrada **Programa**: `chrome.exe`, `msedge.exe`, `spotify.exe`...). A captura volta sozinha se o programa reabrir. A diferença de relógio entre a interface e o Windows é corrigida por um resampler adaptativo: o atraso fica fixo em ~40 ms por horas.
  **Para não ouvir em dobro:** Configurações › Sistema › Som › Mixer de volume › Chrome › Dispositivo de saída = uma saída que você não usa. A captura pega o processo em qualquer saída.
- **Faixas:** a faixa da timeline é reprodução dos clipes e destino de gravação; o que ela grava é o **instrumento** escolhido no cabeçalho (menu: instrumentos do projeto, **Sem instrumento** e **Novo instrumento...**, que leva à tela Instrumentos e põe o novo na faixa). O cabeçalho tem nome (duplo clique renomeia), instrumento (em vermelho, com dica, se o plugin falhou ou não carregou, o dispositivo MIDI sumiu, o programa não está capturado ou o canal de entrada não existe), **Armar**, mudo, solo, volume em dB e VU. Volume, mudo e solo só mudam a reprodução dos clipes: o som ao vivo e a gravação vêm do instrumento, antes do fader da faixa. O volume master fica na barra de transporte. Durante tocar e gravar ficam bloqueados criar e apagar faixas, trocar o instrumento e desfazer/refazer; nome, volume, mudo, solo e armar continuam livres.

- **Timeline (modo Gravar):** faixas e clipes com forma de onda. Grave no cursor ouvindo o que já foi gravado (a faixa armada decide o que entra), importe áudio (botão ou soltando arquivos na timeline), mova, apare e divida clipes com desfazer/refazer, marque um trecho de loop na régua e exporte a timeline em `mixagem.wav`. **Tocar** toca o áudio gravado, não refaz o instrumento pelo MIDI. O projeto fica numa pasta com `projeto.json` e `audio/`.
- **Teclas do modo Gravar:** `S` divide o clipe selecionado no cursor, `Delete` (ou `Backspace`) apaga o clipe selecionado, `Ctrl+Z` / `Ctrl+Y` (ou `Ctrl+Shift+Z`) desfazem e refazem, `Ctrl`+roda dá zoom, `Shift`+roda rola no tempo (a roda sozinha também, na régua ou quando todas as faixas cabem na tela), `Home` volta ao início, `Alt` desliga o ímã (snap) enquanto arrasta. `S` e `Delete` agem no clipe selecionado e, nesse caso, têm prioridade sobre teclas de bateria mapeadas nas mesmas teclas.
- **Looper (`Ctrl+4`):** até 12 loops sobrepostos, cada um com um **instrumento** de origem (o sinal ao vivo dele depois dos efeitos: entrada, programa ou instrumento MIDI; não precisa estar armado nem com Ouvir). Substitui o looper do Riff (o caderno de acordes e tablaturas não vem). Gravar e tocar o loop não passam pela timeline.
  - **Primeiro loop:** apertar o botão (ou `1`) grava; apertar de novo fecha e ele passa a ser o loop mestre. **Sincronizar** arredonda o tamanho para compassos inteiros do BPM do projeto (mínimo 1 compasso; livre: mínimo 0,25 s). **Compassos** = N fecha sozinho depois de N compassos; 0 = livre. **Contagem** (a da barra de transporte) dá 1 compasso de clique antes de começar (no looper é sempre 1 compasso, mesmo com 2 na barra). **Esperar som** só começa a gravar quando a entrada passa do **limiar** (dB), mantendo 30 ms antes do pico; os dois ajustes ficam nas configurações do app, não no projeto.
  - **Outros loops:** armam e começam na próxima volta do mestre, gravam exatamente o tamanho do mestre × o **múltiplo** (1×, 2×, 4× ou 8×, escolhido com o loop vazio) e fecham sozinhos.
  - **Overdub:** apertar num loop tocando grava uma camada nova por cima (apertar de novo fecha). As camadas somam sem normalizar. `Ctrl+Z` / `Ctrl+Y` desfazem e refazem a última camada do último loop mexido (ou o último **Aparar**); camada nova limpa o refazer. Desfazer e refazer não ficam salvos no projeto.
  - **Aparar:** com todos os loops em 1× e nada gravando, escolhe o trecho que fica (início e tamanho, encaixados nos tempos com sincronizar); `Enter` corta todos os loops, `Esc` cancela. Sai do aparar ao trocar de modo.
  - **Por loop:** volume, mudo, nome (duplo clique), limpar (apaga as gravações) e remover, ambos com confirmação (não dá para desfazer). Volume geral do looper salvo no projeto.
  - **→ Timeline** manda a soma das camadas do loop para uma faixa nova (4 clipes seguidos a partir do cursor, um passo de desfazer "Loop para a timeline"); **Tudo para a timeline** faz o mesmo com todos os loops que têm camadas, uma faixa por loop. Pede o transporte parado e um projeto aberto.
  - **Teclas:** `Espaço` toca/para; `1`-`9` apertam o loop (gravar, overdub, fechar, cancelar); `Shift+1`-`9` mudo; `Ctrl+Z` / `Ctrl+Y`; `Enter` / `Esc` no aparar.
  - **Metrônomo:** com a timeline parada, segue o relógio do looper (grade dos compassos do loop, contagem inclusa).
  - **No projeto:** chave `looper` do `projeto.json` (loops, instrumento de origem, múltiplo, volume, mudo, tamanho mestre, sincronizar, compassos) e uma camada por WAV float 32 em `audio\looper\<id>-<n>.wav`; o que o **→ Timeline** manda vira `<id>-mix-<n>.wav`. Camadas que sobram no disco são apagadas ao salvar.
- **Praticar (`Ctrl+5`):** jogo de ritmo no estilo do Rubato, que ele substitui: as notas descem até a linha e você toca no instrumento MIDI do projeto que escolher.
  - **Biblioteca:** 19 músicas embutidas (12 de teclado, melodias tradicionais ou de domínio público, e 7 grooves de pads originais do Rubato, exportadas dele para `assets\songs` e instaladas em `songs\` ao lado do exe) e **Importar MIDI** (qualquer `.mid` vira fase; a cópia fica em `<dados>\pratica\musicas` e apagar manda o arquivo para a Lixeira). Filtro Todas/Teclado/Pads, busca e estrelas de cada música.
  - **Detalhe:** **Modo** (Teclado ou Pads), **Dificuldade** (Fácil, Médio, Difícil, Mestre), **Parte** (nas importadas), **Instrumento do jogador** (instrumento MIDI do projeto; o jogo recusa começar sem instrumento MIDI, espera o plugin carregar e avisa se o **Ouvir** está desligado: sem ele o jogo roda, só não toca o seu som), **Banda** (as partes que você não toca; começa **desligada**; volume e **kit** Acústico, Eletrônico, 808 ou Lo-fi), **Velocidade** (0,5, 0,75, 0,9 ou 1), **Esperar** (a música para em cada nota até você acertar), **Repetir trecho** (2, 4 ou 8 compassos), **Partida** (compasso inicial, no mapa da música) e **Pode falhar** (erros demais esvaziam a plateia e acabam a música).
  - **Jogo:** no Teclado, as notas caem sobre um teclado (a música é encaixada na extensão do seu teclado); nos Pads, em pistas em perspectiva (bumbo, caixa, chimbal, chimbal aberto, palmas, tom, cowbell e prato; no Mestre, notas ◆ pedem força). Janelas de julgamento: Perfeito ±40 ms, Ótimo ±80 ms, Bom ±130 ms (valem 100, 70 e 40 pontos); o julgamento usa a posição da música no áudio, descontando a latência de saída e o ajuste da calibração. Multiplicador até ×4 pelo combo, **Rubato** (frases douradas enchem o medidor; ative com `Espaço` para 2× pontos), energia/plateia, notas longas que pontuam enquanto você segura, e, só no Difícil e no Mestre, nota errada quebra o combo. A **contagem** é de 1 compasso, com cliques só no último compasso. `Esc` pausa (volta com 3-2-1); perder o foco ou o instrumento do jogador parar de captar também pausa.
  - **Calibração** (mede o atraso entre tocar e o jogo ouvir: 16 cliques, você bate junto; mostra a mediana e a dispersão; ajuste de −150 a 250 ms) e **assistente de extensão** (aperte a tecla mais grave e a mais aguda do seu teclado).
  - **Resultado e recordes:** estrelas (40, 55, 70, 85 e 95% de precisão), histograma de erro e recorde por música, modo, dificuldade e parte, em `<dados>\pratica\recordes.json`. Treino (velocidade abaixo de 1, esperar, repetir trecho ou partida depois do início) não grava recorde e não tem Rubato; falhar também não grava; só grava quando bate o placar (as estrelas guardam o melhor).
  - **Pads:** no modo Pads, uma nota no canal dos pads (padrão 10) vale a peça GM da pista; em outro canal, com **teclas como pads** ligado, as teclas brancas a partir da mais grave da extensão viram as pistas. Teclado do PC no jogo: `A`-`Ç` notas e `Z`/`X` oitava (Teclado), `1`-`8` pads, `Espaço` Rubato.
  - **Ajustes** `pratica.*` em `settings.json` (extensão, ajuste, tempo de queda, canal dos pads, teclas como pads, banda, volume, kit, filtro, modo, dificuldade, velocidade, esperar, laço, instrumento do jogador). Modo captura: `--shot --modo=praticar`.
- **Entradas da interface** (mic/guitarra...): um instrumento com entrada de canais da interface; ouvir pelo Backbeat (**Ouvir**) e gravar armando a faixa dele. São gravadas adiantadas pela latência de entrada + saída (com ajuste fino), para ficarem no tempo de quem tocou junto.
- **Metrônomo:** 30–300 BPM, **Tap**, compasso 2/4 a 7/4 e volume próprio (os três no menu da seta ao lado do botão Metrônomo). Andamento e compasso ficam no projeto e definem a grade e o ímã da timeline. Nunca vai para a gravação. **Contagem** de 1 ou 2 compassos antes de gravar; o take começa exatamente no tempo 1.
- **Efeitos do Backbeat:** no botão **Efeito** do instrumento, antes dos VST3: EQ (corte de graves, grave, médio com frequência, agudo), Compressor (mostra quanto abaixa), Reverb, Delay (livre ou 1/4, 1/8 pontuada, 1/8, 1/16) e Afinador (o som passa direto).
- **Editar vários clipes:** `Ctrl`+clique soma à seleção; arrastar no vazio seleciona pelo retângulo; `Ctrl+A` pega tudo. `Ctrl+C`/`Ctrl+X`/`Ctrl+V` copia, recorta e cola no cursor, `Ctrl+D` duplica logo em seguida (repetir um trecho).
- **Fades:** no clipe selecionado, arraste as bolinhas dos cantos de cima. Corte no meio do áudio já sai com um cruzamento de 3 ms.
- **Clipes de notas (MIDI):** duplo clique no vazio de uma faixa com instrumento MIDI cria um; duplo clique nele abre o **editor de notas** (piano ou peças da bateria, força, grade com tercinas, **Quantizar**). No menu ⋯ da faixa, **Gravar como notas** transforma os próximos takes em notas; num take já gravado, botão direito › **Transformar em notas**. `.mid` entra pelo Importar áudio. **Transformar em áudio** faz o caminho inverso.
- **Exportar:** WAV 24 bits, MP3 320 kbps ou uma faixa por arquivo na pasta `faixas` (mesmo início e tamanho, para abrir em outro programa).
- **Som do clipe (botão direito):** normalizar, ±3 dB, voltar ao volume original e **Aplicar efeitos de** um instrumento com efeito ligado: o trecho passa pelos efeitos com os ajustes do momento e vira `<arquivo> (efeitos).wav`; o original fica na pasta e o `Ctrl+Z` volta para ele.
- **Volume de saída:** o volume master (barra de transporte) vai de −∞ a +24 dB, por computador (`mixer.masterDb`), e um limitador segura a saída em −1 dBFS sem somar atraso. Som baixo no notebook: volume do Windows em 100% e master acima de 0 dB; se a borda do medidor ficar vermelha, o limitador está segurando 6 dB ou mais, abaixe um pouco. Não muda a gravação.
- **Exportar mixagem:** mistura as faixas da timeline em `mixagem.wav` (24 bits) com o volume, o mudo e o solo de cada faixa e o volume master; se passar de 0 dBFS, normaliza o pico em −1 dBFS.

### Teclas padrão (perfil Nexus)
| Tecla | Peça | | Tecla | Peça |
|---|---|---|---|---|
| `Z` | Kick | | `A` `S` `D` `F` | Tons 10" 12" 14" 16" |
| `X` | Snare Center | | `Q` / `W` | Crash L / Crash R |
| `C` / `V` | Chimbal fechado / aberto | | `E` / `R` | Ride / Ride Bell |
| `B` | Pedal do chimbal | | `F9` `F10` `F8` | Gravar · Tocar · Parar (globais) |
| | | | `F7` | Metrônomo liga/desliga (global) |

## Antes de abrir

Drivers ASIO costumam atender um programa por vez. Feche o que estiver usando a interface pelo ASIO (Voicemeeter, uma DAW aberta...) enquanto o Backbeat estiver aberto.

## Compilar

Pré-requisitos:
- Visual Studio 2022 ou 2026 (ou Build Tools) com **Desenvolvimento para desktop com C++** (traz MSVC, Windows SDK e CMake)
- Git

```powershell
# Opcional: clone local do JUCE (sem ele, o CMake baixa sozinho no primeiro build)
git clone --depth 1 --branch 8.0.15 https://github.com/juce-framework/JUCE.git external/JUCE

.\scripts\build.ps1 -Test     # compila (Release) e roda os testes
.\scripts\build.ps1 -Run      # compila e abre o app
```

O executável fica em `build\Backbeat_artefacts\Release\Backbeat Studio.exe` (runtime estático, roda sozinho). Se o PowerShell bloquear scripts, rode com `powershell -ExecutionPolicy Bypass -File .\scripts\build.ps1 -Test`.

O JUCE 8.0.15 já traz o **ASIO SDK da Steinberg** (GPLv3); o build só liga `JUCE_ASIO=1`, sem download separado.

### Instalar
```powershell
.\scripts\install.ps1             # compila, copia para %LOCALAPPDATA%\Programs\Backbeat Studio e cria atalhos
.\scripts\install.ps1 -NoBuild    # instala o build que já existe
.\scripts\install.ps1 -Uninstall  # remove programa e atalhos (seus dados em %APPDATA%\Backbeat ficam)
```
Atalhos em `Área de Trabalho\Programs\` e no menu Iniciar. Não precisa de administrador. Feche o Backbeat Studio antes de reinstalar.

## Dados e privacidade

O Backbeat Studio funciona offline: não tem conta, não acessa a rede e não coleta dados de uso. Tudo fica em `%APPDATA%\Backbeat\`:
- `pratica\`: músicas importadas (`musicas\`) e recordes (`recordes.json`) do modo Praticar;
- `settings.json`: dispositivo de áudio, pastas extras de VST3, saída, ajuste fino de latência, volume master, metrônomo, tempo das notas MIDI (`midi.tempo`), o instrumento escolhido na tela Instrumentos (`instrumentos.selecionado`) e as escolhas de Tocar e Praticar (`tocar.instrumento`, `pratica.instrumento`...). Os instrumentos (entrada, plugin, estado do plugin, efeitos, perfil, volume e Ouvir) e as faixas ficam no `projeto.json` (versão 4; projetos v1 a v3 migram ao abrir); `plugin.caminho`, `plugin.estados`, `midi.entrada` e `midi.perfil` só são lidos (migrar projetos antigos e escolher o perfil inicial), e as chaves antigas por faixa (`tocar.faixa`, `pratica.faixa`) migram uma vez para o instrumento;
- `perfis\*.json`: perfis de mapeamento (pads, força, chimbal, teclas);
- `backbeat.log`: tempos de inicialização e erros de dispositivo/plugin.

Para testar sem mexer nos seus dados: `$env:BACKBEAT_DATA = "C:\temp\bb-teste"`. `"Backbeat Studio.exe" --mapeamento` abre direto a janela de mapeamento.

## Contribuir e segurança

Veja [CONTRIBUTING.md](CONTRIBUTING.md) e as mudanças em [CHANGELOG.md](CHANGELOG.md). Falhas de segurança: [SECURITY.md](SECURITY.md) (não abra issue pública).

## Licença

[GNU AGPLv3](LICENSE), exigida pelo JUCE (AGPLv3) e pelo ASIO SDK (GPLv3). Fonte Geist (OFL 1.1), ícones Lucide (ISC), VST 3 SDK (MIT) e marcas citadas: ver [THIRD-PARTY-NOTICES.md](THIRD-PARTY-NOTICES.md).
