# Changelog

Mudanças de cada versão do Backbeat. Formato baseado em [Keep a Changelog](https://keepachangelog.com/pt-BR/1.1.0/); as versões seguem [Versionamento Semântico](https://semver.org/lang/pt-BR/).

## [Não lançado]

### Adicionado
- Janela nova com trilho de modos (Bateria, Gravar e os próximos), barra de transporte fixa embaixo e **Ctrl+1–5** para trocar de modo.
- **Trocar plugin › Adicionar pasta de VST3...**: pastas extras (ex.: `D:\VST3`) entram na lista de plugins e ficam salvas; **Remover pasta** tira da lista.
- **Timeline no modo Gravar:** faixas e clipes com forma de onda, gravar no cursor ouvindo o que já foi gravado, importar áudio, editar com desfazer/refazer, loop e exportar a timeline. **Tocar** agora toca o áudio gravado em vez de refazer a bateria pelo MIDI.
- **Teclas do modo Gravar:** `S` divide o clipe selecionado no cursor, `Delete` apaga o clipe selecionado, `Ctrl+Z` / `Ctrl+Y` desfazem e refazem, `F5` mostra ou esconde o painel do mixer, `Ctrl`+roda dá zoom, `Shift`+roda rola no tempo, `Alt` desliga o ímã (snap) enquanto arrasta. `S` e `Delete` agem no clipe selecionado e, nesse caso, têm prioridade sobre teclas de bateria mapeadas nas mesmas teclas.
- `bateria.wav` é sempre gravado como referência de duração do take, mesmo com a faixa Bateria desarmada; nesse caso ele não vira clipe.
- Licença GNU AGPLv3, avisos de terceiros, guia de contribuição, política de segurança e modelos de issue.

### Alterado
- Renomeado para **Backbeat Studio** (exe, instalação e atalhos; o `install.ps1` remove a instalação e os atalhos antigos "Backbeat"; seus dados em `%APPDATA%\Backbeat` continuam).
- Cor do app: azul `#5b9dff` no lugar do laranja, que era quase igual à do Orfeu (ícone incluído). A faixa Bateria do mixer continua laranja.
- Visual alinhado ao guia da família: barra de título escura em todas as janelas, títulos de painel com ícone e linha (como o `.panel-head`), botões de 30 px com ícones Lucide, diálogo **Áudio...** em português.
- README reescrito para quem chega de fora (requisitos, recursos, compilar).
- `build.ps1` usa o Visual Studio instalado (2022 ou 2026), não só o 2026.
- `install.ps1` cria o atalho em `Área de Trabalho\Programs` em vez de solto na área de trabalho.
- Interface sem nomes do equipamento do autor (Behringer, EDRUM, Songsterr); a primeira execução sem o SSD5 pede para escolher um VST3.

### Corrigido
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

[Não lançado]: https://github.com/mateusvpassos/backbeat/compare/v1.0.0...HEAD
[1.0.0]: https://github.com/mateusvpassos/backbeat/commits/main
