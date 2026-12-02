# Fase 5 — Praticar (design)

Data: 2026-12-02. Fase 5 do `2026-11-26-backbeat-studio-design.md`. O usuário pediu para seguir as fases sem parar; escolhas marcadas "(Claude)" são do builder. Rubato deixa de ser necessário quando esta fase ficar pronta.

## Intenção

Trazer o Rubato (jogo de ritmo estilo Synthesia para teclado MIDI e pads) para o Backbeat Studio, usando o motor único: o jogador toca numa **faixa de instrumento configurada** (a regra "nada soa sem faixa" continua) e o jogo julga as notas dessa faixa contra a música, com o relógio de áudio como mestre (mais preciso que o Rubato, que usava o relógio de parede).

## Metas

- Tela **Praticar** (Ctrl+5) com três etapas: **Biblioteca** → **Jogo** → **Resultado**.
- **Biblioteca**: as 19 músicas do Rubato (12 de teclado, 7 de pads), exportadas uma vez do `songs.js` do Rubato para JSON em `assets/songs/` (Claude), mais MIDI importados (cópia em `%APPDATA%\Backbeat\pratica\musicas`, apagar manda para a Lixeira). Busca, filtro (todas/teclado/pads), nível 1–5 (notas/s do difícil ÷ 1,3, arredondado para cima), melhores estrelas.
- **Detalhe da música**: modo (Teclado/Pads), dificuldade (Fácil/Médio/Difícil/Mestre, com o melhor placar de cada), parte (qual parte o jogador toca), **faixa do jogador** (faixa de instrumento do projeto; sem faixa: aviso + "Criar faixa de instrumento"), velocidade (50/75/90/100%), esperar nota, repetir trecho (2/4/8 compassos) a partir do compasso escolhido no mapa da música, banda (liga/desliga + volume), "Pode falhar".
- **Faixa do jogador** (Claude): o som do jogador sai da faixa dele (entrada MIDI + instrumento + ouvir, como qualquer faixa). O jogo lê as notas que chegam ao slot dessa faixa (com a posição na música calculada na thread de áudio) para julgar. Pads: as notas GM do canal 10 da faixa (ou o mapa de pads do jogo) viram as 8 pistas.
- **Banda** (Claude): as partes que o jogador não toca (e as notas cortadas pela dificuldade) tocam por instrumentos embutidos próprios do Praticar (Sons Backbeat por parte com o som da parte, Bateria Backbeat no kit escolhido) num barramento com volume. **Começa desligada** (respeita "nada soa sem configurar"); o usuário liga no detalhe.
- **Julgamento e placar** exatos do Rubato: janelas ±40/80/130 ms (Perfeito 100 / Ótimo 70 / Bom 40), escaladas pela velocidade; multiplicador min(4, 1 + combo÷10), ×2 no Rubato; notas longas (≥1,4 tempos e ≥0,6 s) dão 60 pontos/s segurando; frases douradas (frase de 4 compassos, índice % 3 == 1 com ≥4 notas) enchem o medidor Rubato (+0,25), que ativa com ≥0,5 (Espaço, CC64 ou CC1>100): 2× pontos, janelas 1,4×, dura 16 tempos; energia (começa 0,5; Perfeito +0,03, outros +0,02, erro −0,07, nota errada −0,03 no Difícil/Mestre); Mestre exige força ≥90 nas acentuadas (≥105). Precisão = (100P+70O+40B)/(total×100); estrelas = quantos limiares 40/55/70/85/95% atingidos; falhou = 0.
- **Dificuldade** exatamente como o `buildChart` do Rubato (acordes máx. 1/2/6/10, intervalo mínimo, pistas de pads por nível e trocas, notas fantasma, mão esquerda no Difícil/Mestre das músicas embutidas quando o teclado tem ≥36 semitons). Notas cortadas vão para a banda.
- **Treino**: velocidade, esperar nota (o relógio congela na próxima nota até o acorde completar; nota errada ignorada), repetir trecho com 1 compasso de contagem, começar de qualquer compasso. Treino não grava recorde nem dá Rubato.
- **Calibração**: 16 cliques a 600 ms (4 de entrada), 12 batidas contadas, mediana dos desvios (≥6 batidas), aplicar = ajuste (−150..250 ms). Somado à latência de saída do dispositivo ao julgar.
- **Extensão do teclado**: assistente (aperte a nota mais grave e a mais aguda), padrão Dó3–Dó5 (48–72); `fitShift`/`fold` do Rubato para caber.
- **Desenho**: pista de notas caindo alinhada ao teclado na tela (modo Teclado) e pistas em perspectiva com o bumbo como barra (modo Pads), cores do Rubato, linha de acerto, faíscas e textos de julgamento, HUD (placar, multiplicador, combo, medidor Rubato, energia, precisão, progresso), pausa (Esc, perder o foco) com 3-2-1, resultado com histograma adiantado/atrasado e dica de calibrar se |média| > 18 ms.
- Persistência: ajustes em `pratica.*` nas configurações; recordes em `%APPDATA%\Backbeat\pratica\recordes.json` (chave `musica[#parte]|modo|dificuldade`).
- Atalhos na tela Praticar: Enter = jogar/de novo, Esc = pausar/voltar, Espaço = Rubato, ↑/↓ = escolher música, 1–8 = pads (teclado do PC), A..Ç = notas (como no Tocar), Z/X oitava.

## Não-metas

- Editor de músicas, partituras/tablaturas, gravação do jogo na timeline, modos online/placar compartilhado.

## Anti-metas

- O jogo ou a banda soar com a banda desligada e sem faixa do jogador configurada.
- Julgamento pelo relógio de parede (tem de ser a posição da música na thread de áudio).
- Alocar/travar na thread de áudio (lista de eventos da banda publicada pronta; vozes da banda preparadas antes de tocar).

## Fica com o builder

- Formato do JSON das músicas (espelhar o objeto do Rubato: id, título, artista, compasso, tempo [{b,bpm}], partes [{nome, som, bateria?, auto?, notas [{b,d,n,v}]}], jogador, tamanho, tipo).
- Desenho fino (componentes JUCE, 60 fps com `VBlankAttachment` ou timer).
- Como as partes da banda mapeiam para os sons do Sons Backbeat (o Rubato usa os mesmos ids do Overtone).
