# Changelog

Mudanças de cada versão do Backbeat. Formato baseado em [Keep a Changelog](https://keepachangelog.com/pt-BR/1.1.0/); as versões seguem [Versionamento Semântico](https://semver.org/lang/pt-BR/).

## [Não lançado]

## [2.0.0] - 2026-12-22

O Backbeat virou **Backbeat Studio**: de gravador de bateria a estúdio completo, com instrumentos do projeto, Tocar, Gravar com timeline, Looper e Praticar num app só. Primeira versão com instalador.

### Adicionado
- **Clipes de notas (MIDI):** a faixa toca as notas pelo instrumento, então dá para corrigir o que foi tocado e trocar de som depois. Duplo clique no vazio de uma faixa MIDI cria um clipe; no menu ⋯ da faixa, **Gravar como notas** faz os próximos takes virarem notas; num take já gravado, botão direito › **Transformar em notas**. Arquivos `.mid` entram pelo Importar áudio ou arrastando.
- **Editor de notas:** duplo clique no clipe. Piano ou as peças da bateria, criar, mover, esticar, apagar, duplicar (`Ctrl+D`), força embaixo, grade de 1/4 a 1/32 com tercinas, **Quantizar** e **Quantizar 50%**. Tudo com `Ctrl+Z`, e a mudança soa na hora.
- **Transformar em áudio** (botão direito no clipe de notas) e exportação das notas junto com o resto, em WAV, MP3 e faixas separadas.
- **Efeitos do Backbeat:** EQ, Compressor, Reverb, Delay (livre ou no andamento do projeto) e Afinador, no botão **Efeito** de cada instrumento, sem precisar de VST3.
- **Pan** em cada faixa e em cada instrumento (duplo clique: centro).
- **Vários clipes de uma vez:** `Ctrl`+clique ou arrastar um retângulo no vazio seleciona; mover, dividir, apagar, volume e normalizar valem para todos. `Ctrl+C`, `Ctrl+X`, `Ctrl+V` (no cursor, na faixa selecionada), `Ctrl+D` (duplica em seguida) e `Ctrl+A`.
- **Fades:** bolinhas nos cantos de cima do clipe selecionado. Cortes no meio do áudio ganham um cruzamento de 3 ms sozinhos: sem estalo.
- **Exportar** virou menu: mixagem em WAV, mixagem em MP3 (320 kbps, pelo codificador do Windows) ou uma faixa por arquivo, todas alinhadas.
- **Menu do clipe (botão direito):** normalizar o volume (pico em −1 dB), aumentar ou abaixar 3 dB, dividir, apagar e **Aplicar efeitos de** um instrumento no áudio já gravado (vira um arquivo novo; `Ctrl+Z` volta o original).
- **Mais volume sem estourar:** o volume master vai até +24 dB (antes +6) e a saída tem um limitador em −1 dBFS que não soma atraso. Serve para tocar direto pela saída do notebook, sem o knob da interface. A gravação não muda.
- **Gravação segura:** se o app cair no meio de uma gravação, o take volta sozinho para a timeline, no lugar certo, na próxima vez que o projeto abrir (`Ctrl+Z` tira). O WAV fica legível durante a gravação (cabeçalho atualizado a cada 2 s) e as notas MIDI também são recuperadas.
- **Disco cheio:** a gravação para e avisa quanto foi salvo, em vez de dizer "Gravação salva" com o áudio cortado. Com menos de 1 minuto de espaço ela não começa; com menos de 10, avisa.
- **Sinal baixo:** ao terminar, avisa se uma entrada da interface gravou com pico abaixo de −24 dB.
- **Remover loop:** botão direito na régua da timeline.
- **Tela Instrumentos (`Ctrl+2`)** no lugar da página Bateria: lista de instrumentos do projeto, cada um com nome (duplo clique renomeia), entrada (MIDI, entrada da interface ou programa), instrumento (Sons Backbeat com som, Bateria Backbeat com kit, qualquer VST3), perfil de mapeamento, cadeia de até 8 efeitos (ligar/desligar, abrir, subir, descer, remover), volume, ouvir e medidor. Embaixo, os pads de teste e o "bata num pad" aparecem só para instrumentos de bateria. Adicionar, remover (confirma se faixas usam), renomear, trocar entrada ou plugin e mexer nos efeitos têm desfazer (`Ctrl+Z`/`Ctrl+Y`); tudo travado enquanto toca ou grava. Instrumento sem faixa continua no projeto.
- **Instrumentos MIDI:** cada um tem a sua entrada (dispositivo MIDI, **Teclado do PC e pads** ou nenhuma), o seu plugin VST3 (uma instância por instrumento, estado salvo no projeto) e o seu perfil de mapeamento; recebe MIDI armado ou com **Ouvir** e só soa com **Ouvir** (que nasce desligado). Até 8 dispositivos MIDI abertos ao mesmo tempo. O **testar** do mapeamento toca no instrumento escolhido; perfil e mapeamento ficam travados enquanto grava; renomear um perfil renomeia em todos os instrumentos que o usam. Dispositivo MIDI que volta em outra porta USB é reencontrado pelo nome; **Atualizar** reabre um dispositivo desconectado e religado. O `sessao.json` traz plugin, perfil e kit de cada instrumento gravado.
- **Faixas, Looper, Tocar e Praticar usam os instrumentos do projeto:** o cabeçalho da faixa escolhe o instrumento (ou "Sem instrumento" / "Novo instrumento...", que leva à tela Instrumentos e põe o instrumento criado na faixa) e só mostra armar, M, S, volume e medidor; o botão Faixa lista os instrumentos; a origem de cada loop é um instrumento; Tocar e Praticar escolhem entre os instrumentos MIDI (pads começam em Bateria se o instrumento é de bateria, senão em Acordes; kit só na Bateria Backbeat; Volume = volume do instrumento). Escolhas antigas por faixa (Tocar, Looper, Praticar) migram sozinhas. Praticar recusa jogar sem instrumento MIDI; sem "ouvir" o jogo roda, só não toca o seu som.
- Gravar recusa começar se o plugin ou efeito de um instrumento armado ainda está carregando, e avisa quando um plugin falhou; ao gravar o rack também mantém o instrumento (não só os efeitos) como estava.
- **Sons Backbeat direto no menu da faixa:** Instrumento ▸ Sons Backbeat ▸ (e o Trocar plugin da página Bateria) lista as categorias e os 27 sons; escolher um som numa faixa que já usa o Sons só troca o som, em outra faixa é um "Trocar instrumento" (com desfazer) que já abre o Sons nesse som. A legenda da faixa mostra o som (ex.: "Sons Backbeat · Piano elétrico").
- **Knobs do teclado MIDI em qualquer tela:** CC70–77 do dispositivo do instrumento da tela Tocar (ex.: os 8 knobs do AMW Master25) mexem em Volume, Filtro, Ressonância, Ataque, Release, Reverb, Delay e Vibrato mesmo com outra tela aberta; sem instrumento escolhido, vale o primeiro instrumento MIDI daquele dispositivo.
- **Pads do teclado MIDI na tela Tocar:** notas do canal 10 do teclado do instrumento tocam os pads da tela no modo atual (Bateria, Acordes ou Funções); a primeira batida de cada pad liga a nota ao próximo pad livre (**Reaprender** recomeça). Com **Pads do teclado MIDI** ligado, o instrumento não recebe essas notas direto (sem som duplo).
- Janela nova com trilho de modos (Tocar, Instrumentos, Gravar, Looper e Praticar), barra de transporte fixa embaixo e **Ctrl+1–5** para trocar de modo.
- **Instrumento › Adicionar pasta de VST3...** (menu do instrumento na tela Instrumentos): pastas extras (ex.: `D:\VST3`) entram na lista de plugins e ficam salvas; **Remover pasta** tira da lista.
- **Timeline no modo Gravar:** faixas e clipes com forma de onda, gravar no cursor ouvindo o que já foi gravado, importar áudio, editar com desfazer/refazer, loop e exportar a timeline. **Tocar** agora toca o áudio gravado em vez de refazer a bateria pelo MIDI.
- **Teclas do modo Gravar:** `S` divide o clipe selecionado no cursor, `Delete` apaga o clipe selecionado, `Ctrl+Z` / `Ctrl+Y` desfazem e refazem, `Ctrl`+roda dá zoom, `Shift`+roda rola no tempo (a roda sozinha também, na régua ou quando todas as faixas cabem na tela), `Home` volta ao início, `Alt` desliga o ímã (snap) enquanto arrasta. `S` e `Delete` agem no clipe selecionado e, nesse caso, têm prioridade sobre teclas de bateria mapeadas nas mesmas teclas.
- Licença GNU AGPLv3, avisos de terceiros, guia de contribuição, política de segurança e modelos de issue.
- **Faixas e instrumentos:** a faixa da timeline é reprodução e destino de gravação; o que se toca é o instrumento do projeto (entrada MIDI, entrada da interface mono/estéreo ou programa). Cabeçalho da faixa: nome, instrumento, armar, mudo, solo, volume dos clipes e VU; o nome do instrumento fica vermelho (com dica) se o plugin falhou ou não carregou, o dispositivo MIDI sumiu, o programa não está capturado ou o canal de entrada não existe. Até 16 instrumentos, 16 faixas e 4 programas capturados ao mesmo tempo. Armar grava a saída do instrumento depois dos efeitos: um WAV por faixa armada, com o nome da faixa, e `<nome da faixa>.mid` quando o instrumento é MIDI.
- Volume master na barra de transporte; compasso, Tap e volume do clique no menu (seta) do botão Metrônomo; dispositivo, latência, CPU, canais de saída, ajuste fino e estado da captura no diálogo da engrenagem. O botão Sobre (ⓘ) fica no topo, em todas as telas.
- Modo captura: `--configuracoes` (com `--shot`) tira print do diálogo da engrenagem.
- **Praticar (`Ctrl+5`)**, no lugar do Rubato: jogo de ritmo com teclado ou pads, sobre o instrumento MIDI do projeto que você escolher.
  - Biblioteca com 19 músicas embutidas (12 de teclado e 7 grooves de pads, exportadas do Rubato para `assets/songs`) e **Importar MIDI** (cópia em `<dados>\pratica\musicas`; apagar manda para a Lixeira); estrelas por música; recordes em `<dados>\pratica\recordes.json` (só valem sem treino e sem falha, e só quando bate o placar).
  - Detalhe: modo, dificuldade (Fácil a Mestre), parte, instrumento do jogador, banda (começa desligada, com volume e kit Acústico, Eletrônico, 808 ou Lo-fi), velocidade (0,5 a 1), esperar nota, repetir trecho (2, 4 ou 8 compassos), compasso inicial e pode falhar.
  - Jogo: notas caindo sobre o teclado ou pistas de pads em perspectiva, janelas de ±40/80/130 ms, julgamento pela posição da música no áudio (com a latência de saída e o ajuste da calibração), multiplicador, combo, medidor do Rubato (Espaço), energia, notas longas, HUD, contagem de 1 compasso com cliques só no último, pausa com 3-2-1 (Esc, perder o foco ou o instrumento do jogador parar de captar), resultado com estrelas, histograma e recorde.
  - Calibração do atraso e assistente de extensão do teclado. Pads: nota no canal dos pads (padrão 10) = peça GM da pista; em outro canal, as teclas brancas viram pads. Teclado do PC: A–Ç notas, Z/X oitava, 1–8 pads, Espaço = Rubato.
  - Ajustes `pratica.*`; modo captura `--shot --modo=praticar`.


- **Sons Backbeat** e **Bateria Backbeat**, instrumentos embutidos (`builtin:sons`, `builtin:bateria`), listados primeiro no menu de instrumento (Sons Backbeat ▸ com categorias e sons). Sons: 27 sons do Overtone (18 sintetizados + 9 gravados), knobs de filtro, ressonância, ataque, release, vibrato, reverb e delay sincronizado ao andamento. Bateria: 23 peças em 4 kits (Acústico, Eletrônico, 808, Lo-fi), mapa GM, caixa fantasma na nota 38.
- Amostras CC0 (VCSL e FreePats) em `assets/samples`, copiadas para `samples\` ao lado do exe pelo build e pelo `install.ps1`; carregadas na memória numa thread própria, com síntese enquanto carregam.
- **Modo Tocar:** escolha o instrumento MIDI e toque direto nele (sem passar pela entrada MIDI dele): lista de sons do Sons Backbeat por categoria, kits da Bateria Backbeat ou **Abrir plugin** (VST3), 8 knobs (Volume do instrumento, e Filtro, Ressonância, Ataque, Release, Reverb, Delay e Vibrato do Sons Backbeat; CC70–77 do dispositivo do instrumento os movem), pads em três modos (Bateria, Acordes, Funções), teclado na tela de 25 a 88 teclas e teclado do PC (`A W S E D F T G Y H U J K O L P Ç` notas, `Z`/`X` oitava, `1`–`8` pads), com oitava, transpor, sustain e curva de força. Som, kit e knobs ficam salvos no projeto.

- **Looper (`Ctrl+4`):** até 12 loops sobrepostos que gravam o sinal ao vivo de um instrumento (depois dos efeitos; o instrumento MIDI recebe notas mesmo sem armar ou ouvir). Primeiro loop com **sincronizar** (compassos inteiros do BPM) ou **compassos** (fecha sozinho), **contagem** e **esperar som** com limiar (começa 30 ms antes do pico; `looper.esperarSom` e `looper.limiarDb` nas configurações); demais loops armam e fecham sozinhos em 1×, 2×, 4× ou 8× do mestre; **overdub** em camadas com desfazer/refazer; **aparar** todos os loops de uma vez; volume e mudo por loop e volume geral; limpar e remover com confirmação. **→ Timeline** e **Tudo para a timeline** mandam a soma das camadas para uma faixa nova (4 clipes seguidos a partir do cursor, um passo de desfazer). Teclas: `Espaço`, `1`-`9`, `Shift+1`-`9`, `Ctrl+Z`/`Ctrl+Y`, `Enter`/`Esc`. Substitui o looper do Riff. Salvo na chave `looper` do `projeto.json` e em `audio\looper\*.wav` (float 32). Modo captura: `--shot --modo=looper`.
- **Ordem dos instrumentos:** ↑/↓ no cartão ("Mover instrumento", com desfazer); os plugins trocam de canal sem recarregar. Remover um instrumento também avisa os loops que o usam.
- O metrônomo segue o relógio do looper quando a timeline está parada (com contagem antes do primeiro loop).
- Ainda não: looper MIDI do Overtone, cenas, step sequencer, editor de sons, arpejador, trava de escala e clock MIDI.

### Alterado
- Menu de entrada: "Entrada de áudio (microfone, interface)" mostra o dispositivo de entrada atual e tem **Escolher microfone ou interface...**, que abre as configurações de áudio.
- Nada soa sem um instrumento configurado (só o metrônomo): projeto novo começa sem instrumentos e todo instrumento novo nasce com Ouvir desligado. Sai o barramento da bateria e o plugin único: a bateria virou um instrumento como outro qualquer.
- `projeto.json` passa para a versão 4 (chave `instrumentos` com entrada, plugin, estado, efeitos, perfil, volume e ouvir; a faixa só aponta o instrumento). Projetos v1, v2 e v3 migram na leitura: cada faixa com origem vira um instrumento (a bateria antiga, com o plugin, estado, entrada e perfil das configurações e ouvir ligado) e uma faixa que o usa; origens idênticas compartilham o instrumento, e o ouvir e o volume da faixa vão para ele. `bateria.mid` dá lugar a `<nome da faixa>.mid`; sai `bateria.volumeDb`.
- Configurações antigas migram sozinhas: `ui.modo` "bateria" abre a tela Instrumentos; `tocar.faixa/faixaPads` e `pratica.faixa` viram o instrumento da faixa (`tocar.instrumento/instrumentoPads`, `pratica.instrumento`); a chave `faixa` dos loops do `projeto.json` vira `instrumento`. `plugin.caminho/estados`, `midi.entrada` e `midi.perfil` só são lidos para migrar.
- Sai o painel Mixer, o botão do Chrome e os canais fixos (Bateria, Chrome, Entrada 1/2): viraram faixas. **F5** deixa de ter função (antes mostrava o mixer). Durante tocar e gravar ficam bloqueados criar e apagar faixas, trocar o instrumento da faixa e desfazer/refazer; nome, volume, mudo, solo e armar continuam livres.
- Renomeado para **Backbeat Studio** (exe, instalação e atalhos; o `install.ps1` remove a instalação e os atalhos antigos "Backbeat"; seus dados em `%APPDATA%\Backbeat` continuam).
- Cor do app: azul `#5b9dff` no lugar do laranja, que era quase igual à do Orfeu (ícone incluído). A cor de faixa dos instrumentos MIDI continua laranja.
- Visual alinhado ao guia da família: barra de título escura em todas as janelas, títulos de painel com ícone e linha (como o `.panel-head`), botões de 30 px com ícones Lucide, diálogo **Áudio...** em português.
- README reescrito para quem chega de fora (requisitos, recursos, compilar).
- `build.ps1` usa o Visual Studio instalado (2022 ou 2026), não só o 2026.
- `install.ps1` cria o atalho em `Área de Trabalho\Programs` em vez de solto na área de trabalho.
- Interface sem nomes do equipamento do autor (Behringer, EDRUM, Songsterr); a primeira execução sem o SSD5 pede para escolher um VST3.

### Corrigido
- Um clique com a mão tremida na régua não cria mais um loop minúsculo (precisa arrastar 12 pixels).
- **Voltar ao início** na timeline: o botão ⏮ levava o cursor ao começo, mas a tela continuava parada onde estava. Agora a vista acompanha o cursor também para trás.
- Instrumento com Sons Backbeat (melódico) não é mais tratado como bateria por ter um perfil de mapeamento antigo: perfil e Mapeamento somem do cartão, as notas chegam sem mapear e a área de pads de bateria não aparece.
- O menu **Faixa** não cria mais a pasta do projeto se for fechado sem escolher; a tela Tocar sem instrumento abre os pads em Acordes e esconde o seletor de instrumento dos pads, e o aviso de Ouvir desligado acompanha o modo inicial dos pads.
- As mensagens de exportar e de gravação salva usam vírgula decimal nos segundos e nos dB, como o resto do app.

- Sem dispositivo de áudio, a tela Instrumentos mostra só a dica da engrenagem, sem repetir o aviso.
- A grade e o ímã da timeline seguem o andamento e o compasso do metrônomo, que agora ficam salvos no projeto.
- Parar (ou terminar uma gravação) volta o cursor para onde o tocar/gravar começou, e tocar para sozinho no fim do projeto (exceto dentro do loop): gravar e depois tocar não toca mais silêncio.
- Um engasgo na leitura do disco não atrasa mais a timeline pelo resto da reprodução.
- `projeto.json` é salvo de forma atômica; se só sobrar o `projeto.json.tmp`, ele é aberto.
- Um dispositivo escolhido em **Áudio...** (ex.: WASAPI) não volta mais para o ASIO toda vez que o app abre.
- Sem driver ASIO, ou com o ASIO ocupado por outro programa, o app usa a saída do Windows em vez de ficar sem áudio. Com o ASIO ocupado, essa troca vale só para a sessão: na próxima abertura ele tenta o ASIO de novo.

## [1.0.0] - 2026-11-10

Versão de uso pessoal, publicada como código aberto em 2026-11-11.

### Adicionado
- Host de VST3 com ASIO: toca a bateria eletrônica (MIDI) num plugin de bateria (feito para o SSD5, aceita qualquer VST3), com estado salvo por plugin.
- Mapeamento de pads, curva de força, pedal do chimbal e teclas do PC (com atalhos globais), em perfis.
- Gravação sincronizada amostra a amostra: `bateria.mid`, `bateria.wav`, entradas da interface e `chrome.wav`.
- Captura do áudio de um processo (Chrome, Edge, Spotify...) pelo loopback do WASAPI, com correção de deriva de relógio.
- Mixer com volume, mudo e solo; compensação de latência nas entradas gravadas.
- Metrônomo, contagem antes de gravar e exportação da mixagem.
- Tela **Sobre** com versão, atalhos e licenças.

[Não lançado]: https://github.com/mateusvpassos/backbeat/compare/v2.0.0...HEAD
[2.0.0]: https://github.com/mateusvpassos/backbeat/releases/tag/v2.0.0
[1.0.0]: https://github.com/mateusvpassos/backbeat/commits/main
