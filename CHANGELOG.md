# Changelog

Mudanças de cada versão do Backbeat. Formato baseado em [Keep a Changelog](https://keepachangelog.com/pt-BR/1.1.0/); as versões seguem [Versionamento Semântico](https://semver.org/lang/pt-BR/).

## [Não lançado]

### Adicionado
- **Tela Instrumentos (`Ctrl+2`)** no lugar da página Bateria: lista de instrumentos do projeto, cada um com nome (duplo clique renomeia), entrada (MIDI, entrada da interface ou programa), instrumento (Sons Backbeat com som, Bateria Backbeat com kit, qualquer VST3), perfil de mapeamento, cadeia de até 8 efeitos (ligar/desligar, abrir, subir, descer, remover), volume, ouvir e medidor. Embaixo, os pads de teste e o "bata num pad" aparecem só para instrumentos de bateria. Adicionar, remover (confirma se faixas usam), renomear, trocar entrada ou plugin e mexer nos efeitos têm desfazer (`Ctrl+Z`/`Ctrl+Y`); tudo travado enquanto toca ou grava. Instrumento sem faixa continua no projeto.
- **Faixas, Looper, Tocar e Praticar usam os instrumentos do projeto:** o cabeçalho da faixa escolhe o instrumento (ou "Nenhuma" / "Novo instrumento...") e só mostra armar, M, S, volume e medidor; o botão Faixa lista os instrumentos; a origem de cada loop é um instrumento; Tocar e Praticar escolhem entre os instrumentos MIDI (pads começam em Bateria se o instrumento é de bateria, senão em Acordes; kit só na Bateria Backbeat; Volume = volume do instrumento). Escolhas antigas por faixa (Tocar, Looper, Praticar) migram sozinhas. Praticar recusa jogar sem instrumento MIDI; sem "ouvir" o jogo roda, só não toca o seu som.
- Gravar recusa começar se o plugin ou efeito de um instrumento armado ainda está carregando, e avisa quando um plugin falhou; ao gravar o rack também mantém o instrumento (não só os efeitos) como estava.
- **Sons Backbeat direto no menu da faixa:** Instrumento ▸ Sons Backbeat ▸ (e o Trocar plugin da página Bateria) lista as categorias e os 27 sons; escolher um som numa faixa que já usa o Sons só troca o som, em outra faixa é um "Trocar instrumento" (com desfazer) que já abre o Sons nesse som. A legenda da faixa mostra o som (ex.: "Sons Backbeat · Piano elétrico").
- **Knobs do teclado MIDI em qualquer tela:** CC70–77 do dispositivo da faixa da tela Tocar (ex.: os 8 knobs do AMW Master25) mexem em Volume, Filtro, Ressonância, Ataque, Release, Reverb, Delay e Vibrato mesmo com outra tela aberta; sem faixa escolhida, vale a primeira faixa de instrumento daquele dispositivo.
- **Pads do teclado MIDI na tela Tocar:** notas do canal 10 do teclado da faixa tocam os pads da tela no modo atual (Bateria, Acordes ou Funções); a primeira batida de cada pad liga a nota ao próximo pad livre (**Reaprender** recomeça). Com **Pads do teclado MIDI** ligado, o instrumento não recebe essas notas direto (sem som duplo).
- Janela nova com trilho de modos (Bateria, Gravar e os próximos), barra de transporte fixa embaixo e **Ctrl+1–5** para trocar de modo.
- **Trocar plugin › Adicionar pasta de VST3...**: pastas extras (ex.: `D:\VST3`) entram na lista de plugins e ficam salvas; **Remover pasta** tira da lista.
- **Timeline no modo Gravar:** faixas e clipes com forma de onda, gravar no cursor ouvindo o que já foi gravado, importar áudio, editar com desfazer/refazer, loop e exportar a timeline. **Tocar** agora toca o áudio gravado em vez de refazer a bateria pelo MIDI.
- **Teclas do modo Gravar:** `S` divide o clipe selecionado no cursor, `Delete` apaga o clipe selecionado, `Ctrl+Z` / `Ctrl+Y` desfazem e refazem, `Ctrl`+roda dá zoom, `Shift`+roda rola no tempo, `Alt` desliga o ímã (snap) enquanto arrasta. `S` e `Delete` agem no clipe selecionado e, nesse caso, têm prioridade sobre teclas de bateria mapeadas nas mesmas teclas.
- Licença GNU AGPLv3, avisos de terceiros, guia de contribuição, política de segurança e modelos de issue.
- **Faixas genéricas:** cada faixa da timeline é um canal de mixagem com origem Nenhuma, Bateria, Entrada (mono ou estéreo) ou Programa; nome editável no cabeçalho, com ouvir, volume, mudo, solo e VU. Até 4 programas capturados ao mesmo tempo. A gravação gera um WAV por faixa armada, com o nome da faixa.
- Volume master na barra de transporte; metrônomo na página Bateria; canais de saída, ajuste fino e estado da captura no diálogo da engrenagem.
- Modo captura: `--configuracoes` (com `--shot`) tira print do diálogo da engrenagem.
- **Praticar (`Ctrl+5`)**, no lugar do Rubato: jogo de ritmo com teclado ou pads, sobre a faixa de instrumento que você escolher.
  - Biblioteca com 19 músicas embutidas (12 de teclado e 7 grooves de pads, exportadas do Rubato para `assets/songs`) e **Importar MIDI** (cópia em `<dados>\pratica\musicas`; apagar manda para a Lixeira); estrelas por música; recordes em `<dados>\pratica\recordes.json` (só valem sem treino e sem falha, e só quando bate o placar).
  - Detalhe: modo, dificuldade (Fácil a Mestre), parte, faixa do jogador, banda (começa desligada, com volume e kit Acústico, Eletrônico, 808 ou Lo-fi), velocidade (0,5 a 1), esperar nota, repetir trecho (2, 4 ou 8 compassos), compasso inicial e pode falhar.
  - Jogo: notas caindo sobre o teclado ou pistas de pads em perspectiva, janelas de ±40/80/130 ms, julgamento pela posição da música no áudio (com a latência de saída e o ajuste da calibração), multiplicador, combo, medidor do Rubato (Espaço), energia, notas longas, HUD, contagem de 1 compasso com cliques só no último, pausa com 3-2-1 (Esc, perder o foco ou a faixa do jogador parar de captar), resultado com estrelas, histograma e recorde.
  - Calibração do atraso e assistente de extensão do teclado. Pads: nota no canal dos pads (padrão 10) = peça GM da pista; em outro canal, as teclas brancas viram pads. Teclado do PC: A–Ç notas, Z/X oitava, 1–8 pads, Espaço = Rubato.
  - Ajustes `pratica.*`; modo captura `--shot --modo=praticar`.

- **Faixas de instrumento:** tipo de faixa Áudio ou Instrumento. A de instrumento tem entrada MIDI (dispositivo, Teclado do PC e pads ou nenhuma), plugin VST3 próprio (uma instância por faixa, estado salvo no projeto; troca pelo **Trocar plugin** da página Bateria ou pelo **Instrumento ▸** do menu da faixa, com desfazer) e perfil de mapeamento próprio. Recebe MIDI armada ou com ouvir e só soa com ouvir. Até 8 dispositivos MIDI abertos ao mesmo tempo; a gravação gera WAV + `<nome da faixa>.mid` por faixa de instrumento armada.
- Página Bateria com seletor de faixa: edita a entrada MIDI, o plugin, o perfil, o mapeamento, os pads e o teclado do PC da faixa escolhida. O **testar** do mapeamento toca na faixa escolhida, qualquer que seja a entrada dela; perfil e mapeamento ficam travados enquanto grava; renomear um perfil renomeia em todas as faixas que o usam. Dispositivo MIDI que volta em outra porta USB é reencontrado pelo nome; **Atualizar** reabre um dispositivo desconectado e religado. O `sessao.json` traz plugin, perfil e kit de cada faixa de instrumento gravada.

- **Sons Backbeat** e **Bateria Backbeat**, instrumentos embutidos (`builtin:sons`, `builtin:bateria`), listados primeiro no **Instrumento ▸**. Sons: 27 sons do Overtone (18 sintetizados + 9 gravados), knobs de filtro, ressonância, ataque, release, vibrato, reverb e delay sincronizado ao andamento. Bateria: 23 peças em 4 kits (Acústico, Eletrônico, 808, Lo-fi), mapa GM, caixa fantasma na nota 38.
- Amostras CC0 (VCSL e FreePats) em `assets/samples`, copiadas para `samples\` ao lado do exe pelo build e pelo `install.ps1`; carregadas na memória numa thread própria, com síntese enquanto carregam.
- **Modo Tocar:** escolha a faixa de instrumento e toque direto nela (sem passar pela entrada MIDI da faixa): lista de sons do Sons Backbeat por categoria, kits da Bateria Backbeat ou **Abrir plugin** (VST3), 8 knobs (Volume da faixa, e Filtro, Ressonância, Ataque, Release, Reverb, Delay e Vibrato do Sons Backbeat; CC70–77 do dispositivo da faixa os movem), pads em três modos (Bateria, Acordes, Funções), teclado na tela de 25 a 88 teclas e teclado do PC (`A W S E D F T G Y H U J K O L P Ç` notas, `Z`/`X` oitava, `1`–`8` pads), com oitava, transpor, sustain e curva de força. Som, kit e knobs ficam salvos no projeto.

- **Looper (`Ctrl+4`):** até 12 loops sobrepostos que gravam o sinal ao vivo de uma faixa (antes do fader; faixa de instrumento recebe MIDI mesmo sem armar ou ouvir). Primeiro loop com **sincronizar** (compassos inteiros do BPM) ou **compassos** (fecha sozinho), **contagem** e **esperar som** com limiar (começa 30 ms antes do pico; `looper.esperarSom` e `looper.limiarDb` nas configurações); demais loops armam e fecham sozinhos em 1×, 2×, 4× ou 8× do mestre; **overdub** em camadas com desfazer/refazer; **aparar** todos os loops de uma vez; volume e mudo por loop e volume geral; limpar e remover com confirmação. **→ Timeline** e **Tudo para a timeline** mandam a soma das camadas para uma faixa nova (4 clipes seguidos a partir do cursor, um passo de desfazer). Teclas: `Espaço`, `1`-`9`, `Shift+1`-`9`, `Ctrl+Z`/`Ctrl+Y`, `Enter`/`Esc`. Substitui o looper do Riff. Salvo na chave `looper` do `projeto.json` e em `audio\looper\*.wav` (float 32). Modo captura: `--shot --modo=looper`.
- O metrônomo segue o relógio do looper quando a timeline está parada (com contagem antes do primeiro loop).
- Ainda não: looper MIDI do Overtone, cenas, step sequencer, piano roll, editor de sons, arpejador, trava de escala, clock MIDI e efeitos por faixa.

### Alterado
- Nada soa sem uma faixa configurada (só o metrônomo): projeto novo começa sem faixas e toda faixa nova nasce com ouvir desligado. Sai o barramento da bateria e o plugin único: a bateria virou faixa de instrumento.
- `projeto.json` passa para a versão 3 (tipo da faixa, entrada MIDI, plugin, estado e perfil); projetos v1 e v2 migram na leitura (a faixa Bateria antiga vira faixa de instrumento com o plugin, estado, entrada e perfil das configurações, com ouvir ligado). `bateria.mid` dá lugar a `<nome da faixa>.mid`; sai `bateria.volumeDb` (o volume é o da faixa).
- `projeto.json` passa para a versão 2 (origem da faixa); projetos v1 são migrados na leitura.
- Sai o painel Mixer, o botão do Chrome e os canais fixos (Bateria, Chrome, Entrada 1/2): viraram faixas. **F5** deixa de ter função (antes mostrava o mixer). Durante tocar e gravar ficam bloqueados criar e apagar faixas, trocar a origem e desfazer/refazer; nome, volume, mudo, solo, ouvir e armar continuam livres.
- Renomeado para **Backbeat Studio** (exe, instalação e atalhos; o `install.ps1` remove a instalação e os atalhos antigos "Backbeat"; seus dados em `%APPDATA%\Backbeat` continuam).
- Cor do app: azul `#5b9dff` no lugar do laranja, que era quase igual à do Orfeu (ícone incluído). A origem Bateria continua laranja.
- Visual alinhado ao guia da família: barra de título escura em todas as janelas, títulos de painel com ícone e linha (como o `.panel-head`), botões de 30 px com ícones Lucide, diálogo **Áudio...** em português.
- README reescrito para quem chega de fora (requisitos, recursos, compilar).
- `build.ps1` usa o Visual Studio instalado (2022 ou 2026), não só o 2026.
- `install.ps1` cria o atalho em `Área de Trabalho\Programs` em vez de solto na área de trabalho.
- Interface sem nomes do equipamento do autor (Behringer, EDRUM, Songsterr); a primeira execução sem o SSD5 pede para escolher um VST3.

### Corrigido
- As mensagens de exportar e de gravação salva usam vírgula decimal nos segundos e nos dB, como o resto do app.

- Sem dispositivo de áudio, a página Bateria mostra só a dica da engrenagem, sem repetir o aviso.
- A grade e o ímã da timeline seguem o andamento e o compasso do metrônomo, que agora ficam salvos no projeto.
- Parar (ou terminar uma gravação) volta o cursor para onde o tocar/gravar começou, e tocar para sozinho no fim do projeto (exceto dentro do loop): gravar e depois tocar não toca mais silêncio.
- Um engasgo na leitura do disco não atrasa mais a timeline pelo resto da reprodução.
- `projeto.json` é salvo de forma atômica; se só sobrar o `projeto.json.tmp`, ele é aberto.
- Um dispositivo escolhido em **Áudio...** (ex.: WASAPI) não volta mais para o ASIO toda vez que o app abre.
- Sem driver ASIO, ou com o ASIO ocupado por outro programa, o app usa a saída do Windows em vez de ficar sem áudio. Com o ASIO ocupado, essa troca vale só para a sessão: na próxima abertura ele tenta o ASIO de novo.

## [1.0.0] - 2026-11-10

Versão de uso pessoal, publicada como código aberto em 2026-11-11.

### Adicionado
- **Tela Instrumentos (`Ctrl+2`)** no lugar da página Bateria: lista de instrumentos do projeto, cada um com nome (duplo clique renomeia), entrada (MIDI, entrada da interface ou programa), instrumento (Sons Backbeat com som, Bateria Backbeat com kit, qualquer VST3), perfil de mapeamento, cadeia de até 8 efeitos (ligar/desligar, abrir, subir, descer, remover), volume, ouvir e medidor. Embaixo, os pads de teste e o "bata num pad" aparecem só para instrumentos de bateria. Adicionar, remover (confirma se faixas usam), renomear, trocar entrada ou plugin e mexer nos efeitos têm desfazer (`Ctrl+Z`/`Ctrl+Y`); tudo travado enquanto toca ou grava. Instrumento sem faixa continua no projeto.
- Gravar recusa começar se o plugin ou efeito de um instrumento armado ainda está carregando, e avisa quando um plugin falhou; ao gravar o rack também mantém o instrumento (não só os efeitos) como estava.
- Host de VST3 com ASIO: toca a bateria eletrônica (MIDI) num plugin de bateria (feito para o SSD5, aceita qualquer VST3), com estado salvo por plugin.
- Mapeamento de pads, curva de força, pedal do chimbal e teclas do PC (com atalhos globais), em perfis.
- Gravação sincronizada amostra a amostra: `bateria.mid`, `bateria.wav`, entradas da interface e `chrome.wav`.
- Captura do áudio de um processo (Chrome, Edge, Spotify...) pelo loopback do WASAPI, com correção de deriva de relógio.
- Mixer com volume, mudo e solo; compensação de latência nas entradas gravadas.
- Metrônomo, contagem antes de gravar e exportação da mixagem.
- Tela **Sobre** com versão, atalhos e licenças.

[Não lançado]: https://github.com/mateusvpassos/backbeat/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/mateusvpassos/backbeat/commits/main
